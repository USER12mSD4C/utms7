// kernel/sched.c
// Scheduling logic lives in sched_core.w and sched_policy.w.  This file is
// the hardware/resource shim: process_t storage, paging, FPU, IRQ setup and
// the context-switch assembly.  No queue or policy decisions remain here.
#include "sched.h"
#include "unix.h" /* unix_socket_t refs accounting in fork/exit below */
#include "sched_core.h"
#include "sched_policy.h"
#include "memory.h"
#include "kchan.h"
#include "../arch/x86_64/idt.h"
#include "../arch/x86_64/paging.h"
#include "../../include/string.h"
#include "../../include/io.h"
#include "../drivers/gpu/drm.h"
#include "../arch/x86_64/gdt.h"
#include "syscall.h"
#include "elf.h"
extern void kpipe_fd_ref(fd_entry_t* e);

#define TIME_SLICE_MS       10
#define MAX_PROCESSES       64
#define PIT_BASE_FREQ       1193182
#define PIT_DIVIDER         1193
#define PIT_TARGET_HZ       1000
#define PIT_COMMAND_PORT    0x43
#define PIT_CHANNEL0_PORT   0x40
#define PIT_IRQ             0
#define SCHED_DEFAULT_PRIO  20
#define SCHED_IDLE_PRIO     63

typedef u64 sched_irqflags_t;

static inline sched_irqflags_t sched_irq_save(void) {
    sched_irqflags_t flags;
    __asm__ volatile("pushfq; pop %0" : "=r"(flags));
    __asm__ volatile("cli");
    return flags;
}

static inline void sched_irq_restore(sched_irqflags_t flags) {
    __asm__ volatile("push %0; popfq" : : "r"(flags) : "memory");
}

/* Exported IRQ save/restore for syscall paths that need an atomic
 * check-and-block sequence (e.g. futex). */
sched_irqflags_t_pub sched_irq_save_any(void) {
    return (sched_irqflags_t_pub)sched_irq_save();
}
void sched_irq_restore_any(sched_irqflags_t_pub flags) {
    sched_irq_restore((sched_irqflags_t)flags);
}

extern int ufs_ismounted(void);
extern int ufs_read(const char* path, u8** buf, u32* size);
extern int shell_start_thread(void);
extern u64* create_address_space(void);
extern u64* copy_address_space(u64* src_pml4);
extern void free_address_space(u64* pml4);
extern u64 elf_load(u8 *data, u32 size, u64* pml4, u64* out_max_vaddr, void* out_tls);
extern u64 binfmt_load(u8 *data, u32 size, u64* pml4, u64* out_max_vaddr, void* out_tls);
extern int paging_map_for_process(u64* pml4, u64 phys_addr, u64 virt_addr, u64 flags);

static process_t processes[MAX_PROCESSES] __attribute__((aligned(16)));

/* Kernel stacks live in PMM pages (8 usable + 1 guard below, stacks
 * grow down into the guard), NOT in the kmalloc heap: heap kstack
 * blocks were the recurring victims of adjacent-block header
 * stomps. Stack pages stay below 1 GiB because rsp is dereferenced
 * on user CR3s (identity ends at 1 GiB there). Falls back to heap
 * allocation if no contiguous PMM run exists. */
#define KSTACK_GUARD_MAGIC 0x47554152445F4B53ULL /* GUARD_KS */
static u64 sched_kstack_alloc(void) {
    void* p = pmm_alloc_pages_under(0x40000000ULL, 9);
    if (p) {
        volatile u64* g = (volatile u64*)p;
        g[0] = KSTACK_GUARD_MAGIC;
        g[511] = KSTACK_GUARD_MAGIC;
        return (u64)p + 4096;
    }
    return sched_kstack_alloc();
}
static void sched_kstack_free(u64 ks) {
    if (!ks) return;
    volatile u64* g = (volatile u64*)(ks - 4096);
    if (g[0] == KSTACK_GUARD_MAGIC || g[511] == KSTACK_GUARD_MAGIC) {
        if (g[0] != KSTACK_GUARD_MAGIC || g[511] != KSTACK_GUARD_MAGIC) {
            print("[kstack guard BAD ks="); printhex(ks);
            print(" lo="); printhex(g[0]); print(" hi="); printhex(g[511]); print("]\n");
        }
        pmm_free_pages((void*)(ks - 4096), 9);
    } else {
        kfree((void*)ks);
    }
}
process_t *current = NULL;

/* C-owned state block interpreted exclusively by sched_core.w. */
static u64 sched_state[WS_WORDS_C] __attribute__((aligned(16)));
static u64 policy_keys[MAX_PROCESSES];
static u64 policy_tmp_keys[MAX_PROCESSES];
static u32 policy_slots[MAX_PROCESSES];
static u32 policy_tmp_slots[MAX_PROCESSES];
/* ps must not share scratch with the IRQ-time switch path. */
static u32 ps_slots[MAX_PROCESSES];

volatile int sched_need_resched = 0;
/* SIGINT/SIGTSTP posted from keyboard IRQ; consumed in sched_do_switch
 * (process context) because ws_signal_fg does full slot sync. */
volatile int fg_sig_deferred = 0;
static volatile int sched_locked = 0;
static volatile int sched_initialized = 0;

static volatile u32 pit_ticks = 0;
static volatile u64 tsc_offset = 0;
static volatile u64 tsc_freq_hz = 0;
static volatile int tsc_calibrated = 0;

static u8 clean_fpu_state[FPU_STATE_SIZE] __attribute__((aligned(64)));

static inline int fpu_use_xsave(void) {
    u64 cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    return (cr4 & (1ULL << 18)) != 0;
}

static inline void save_fpu(void* buffer) {
    if (fpu_use_xsave()) {
        u32 lo, hi;
        __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
        __asm__ volatile("xsave %0" : "=m"(*(char*)buffer) : "a"(lo), "d"(hi) : "memory");
    } else {
        __asm__ volatile("fxsave %0" : "=m"(*(char*)buffer) : : "memory");
    }
}

static inline void restore_fpu(void* buffer) {
    if (fpu_use_xsave()) {
        u32 lo, hi;
        __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
        __asm__ volatile("xrstor %0" : : "m"(*(char*)buffer), "a"(lo), "d"(hi) : "memory");
    } else {
        __asm__ volatile("fxrstor %0" : : "m"(*(char*)buffer) : "memory");
    }
}

/* --- process_t <-> Wand state bridge ------------------------------------ */
/* process_t stays the public ABI (syscall.c, unix.c, procfs.c use it).  The
 * Wand state block is authoritative for queues, states and accounting.  These
 * two functions are the only place the layouts meet. */
static inline u64 sf(u32 slot, u32 field) {
    return sched_state[slot * WS_STRIDE_C + field];
}
static inline void sf_put(u32 slot, u32 field, u64 value) {
    sched_state[slot * WS_STRIDE_C + field] = value;
}
static inline u64 hf(u32 field) {
    return sched_state[WS_HDR_C + field];
}
static inline void hf_put(u32 field, u64 value) {
    sched_state[WS_HDR_C + field] = value;
}
static inline u32 cur_slot(void) {
    return (u32)hf(WS_H_CURRENT_C);
}

static void sync_to(u32 slot) {
    process_t* p = &processes[slot];
    sf_put(slot, WS_STATE_C, p->state);
    sf_put(slot, WS_PID_C, p->pid);
    sf_put(slot, WS_PPID_C, p->ppid);
    sf_put(slot, WS_KSTACK_C, p->kstack);
    sf_put(slot, WS_KSTACK_TOP_C, p->kstack_top);
    sf_put(slot, WS_CR3_C, p->cr3);
    sf_put(slot, WS_TICKS_LEFT_C, p->ticks_left);
    sf_put(slot, WS_SLEEP_UNTIL_C, p->sleep_until);
    sf_put(slot, WS_VRUNTIME_C, p->vruntime);
    sf_put(slot, WS_WAIT_TICKS_C, p->wait_ticks);
    sf_put(slot, WS_PRIO_C, p->static_prio);
    sf_put(slot, WS_EXIT_CODE_C, (u32)p->exit_code);
    sf_put(slot, WS_WAITING_FOR_C, (u64)(u64*)p->waiting_for);
    sf_put(slot, WS_HEAP_START_C, p->heap_start);
    sf_put(slot, WS_HEAP_END_C, p->heap_end);
    sf_put(slot, WS_USER_RIP_C, p->user_rip);
    sf_put(slot, WS_USER_RSP_C, p->user_rsp);
    sf_put(slot, WS_IRQ_MASK_C, p->irq_mask);
    sf_put(slot, WS_IRQ_PENDING_C, p->irq_pending);
    sf_put(slot, WS_PGID_C, p->pgid);
    sf_put(slot, WS_TERMINAL_PGID_C, p->terminal_pgid);
    sf_put(slot, WS_CLEAR_TID_C, (u64)(u64*)p->clear_child_tid);
    sf_put(slot, WS_FS_BASE_C, p->fs_base);
    sf_put(slot, WS_GS_BASE_C, p->gs_base);
    sf_put(slot, WS_PENDING_SIGNAL_C, (u32)p->pending_signal);
    sf_put(slot, WS_UID_C, p->uid);
    sf_put(slot, WS_EUID_C, p->euid);
    sf_put(slot, WS_GID_C, p->gid);
    sf_put(slot, WS_EGID_C, p->egid);
}

static void sync_from(u32 slot) {
    process_t* p = &processes[slot];
    p->state = (u8)sf(slot, WS_STATE_C);
    p->pid = (u32)sf(slot, WS_PID_C);
    p->ppid = (u32)sf(slot, WS_PPID_C);
    p->kstack = sf(slot, WS_KSTACK_C);
    p->kstack_top = sf(slot, WS_KSTACK_TOP_C);
    p->cr3 = sf(slot, WS_CR3_C);
    p->ticks_left = (u32)sf(slot, WS_TICKS_LEFT_C);
    p->sleep_until = (u32)sf(slot, WS_SLEEP_UNTIL_C);
    p->vruntime = sf(slot, WS_VRUNTIME_C);
    p->wait_ticks = (u32)sf(slot, WS_WAIT_TICKS_C);
    p->static_prio = (u32)sf(slot, WS_PRIO_C);
    p->exit_code = (int)sf(slot, WS_EXIT_CODE_C);
    p->waiting_for = (struct process*)(u64*)sf(slot, WS_WAITING_FOR_C);
    p->heap_start = sf(slot, WS_HEAP_START_C);
    p->heap_end = sf(slot, WS_HEAP_END_C);
    p->user_rip = sf(slot, WS_USER_RIP_C);
    p->user_rsp = sf(slot, WS_USER_RSP_C);
    p->irq_mask = (u32)sf(slot, WS_IRQ_MASK_C);
    p->irq_pending = (u32)sf(slot, WS_IRQ_PENDING_C);
    p->pgid = (u32)sf(slot, WS_PGID_C);
    p->terminal_pgid = (u32)sf(slot, WS_TERMINAL_PGID_C);
    p->clear_child_tid = (int*)(u64*)sf(slot, WS_CLEAR_TID_C);
    p->fs_base = sf(slot, WS_FS_BASE_C);
    p->gs_base = sf(slot, WS_GS_BASE_C);
    p->pending_signal = (int)sf(slot, WS_PENDING_SIGNAL_C);
    p->uid = (u32)sf(slot, WS_UID_C);
    p->euid = (u32)sf(slot, WS_EUID_C);
    p->gid = (u32)sf(slot, WS_GID_C);
    p->egid = (u32)sf(slot, WS_EGID_C);
    p->next = NULL; /* Wand owns queue order; the linked list is retired. */
}

static void sync_all_to(void) {
    for (u32 i = 0; i < MAX_PROCESSES; i++) {
        if (sf(i, WS_STATE_C) != PROC_UNUSED) sync_to(i);
    }
}

static void sync_all_from(void) {
    for (u32 i = 0; i < MAX_PROCESSES; i++) {
        if (sf(i, WS_STATE_C) != PROC_UNUSED) sync_from(i);
    }
}

u64 get_ticks_internal(void) {
    return pit_ticks;
}

u64 sched_uptime_ms(void) {
    return (u64)pit_ticks * 1000 / PIT_TARGET_HZ;
}

/* CMOS RTC wall clock: read once, cache epoch-ms base against the
 * PIT uptime timescale. CLOCK_REALTIME = base + uptime; MONOTONIC
 * stays pure uptime. Falls back to uptime if RTC reads garbage. */
static u8 rtc_read_reg(u8 reg) {
    __asm__ volatile ("outb %0, $0x70" :: "a"((u8)(reg | 0x80)));
    u8 v;
    __asm__ volatile ("inb $0x71, %0" : "=a"(v));
    return v;
}
static u64 rtc_epoch_seconds(void) {
    while (rtc_read_reg(0x0A) & 0x80) { }
    u8 rb = rtc_read_reg(0x0B);
    int binary = (rb & 0x04) != 0;
    int hour24 = (rb & 0x02) != 0;
    u8 sec = rtc_read_reg(0x00), min = rtc_read_reg(0x02), hour = rtc_read_reg(0x04);
    u8 day = rtc_read_reg(0x07), mon = rtc_read_reg(0x08), year = rtc_read_reg(0x09);
    u8 century = rtc_read_reg(0x32);
    if (!binary) {
        sec = (sec & 0x0F) + (sec >> 4) * 10;
        min = (min & 0x0F) + (min >> 4) * 10;
        hour = (hour & 0x0F) + ((hour >> 4) & 0x07) * 10;
        day = (day & 0x0F) + (day >> 4) * 10;
        mon = (mon & 0x0F) + (mon >> 4) * 10;
        year = (year & 0x0F) + (year >> 4) * 10;
        century = (century & 0x0F) + (century >> 4) * 10;
    }
    u32 full_year;
    if (century >= 19 && century <= 21) full_year = century * 100 + year;
    else full_year = (year >= 70) ? 1900 + year : 2000 + year;
    if (!hour24 && (hour & 0x80)) hour = (hour & 0x0F) + 12;
    if (!hour24) hour &= 0x7F;
    if (full_year < 1970 || mon < 1 || mon > 12 || day < 1 || day > 31 || hour > 23 || min > 59 || sec > 60) return 0;
    /* days since civil 1970-01-01 (Howard Hinnant algorithm) */
    int y = (int)full_year - (mon <= 2 ? 1 : 0);
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned mp = (mon + 9) % 12;
    unsigned doy = (153 * mp + 2) / 5 + day - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    i64 days = (i64)era * 146097 + (i64)doe - 719468;
    return (u64)days * 86400 + (u64)hour * 3600 + (u64)min * 60 + sec;
}
static u64 rtc_base_ms = 0;
static int rtc_base_ok = 0;
u64 sched_realtime_ms(void) {
    u64 up = sched_uptime_ms();
    if (!rtc_base_ok) {
        rtc_base_ok = 1;
        u64 sec = rtc_epoch_seconds();
        if (sec > 0) rtc_base_ms = sec * 1000 - up;
    }
    return rtc_base_ms + up;
}

u32 get_ticks(void) {
    /* TSC interpolation removed: it added (now - calibration_tsc) to the
     * ever-growing pit_ticks, double-counting elapsed time so
     * clock_gettime drifted ever faster than sched_uptime_ms (breaking
     * timerfd abstime and every absolute-time userspace computation).
     * 1ms PIT resolution is consistent everywhere (deadlines computed in
     * uptime_ms and in get_ticks now share one timescale). */
    return pit_ticks;
}

u64 get_microseconds(void) {
    return (get_ticks() * 1000);
}

u32 get_seconds(void) {
    return get_ticks() / PIT_TARGET_HZ;
}

u64 sched_do_switch(struct interrupt_frame *frame) {
    if (!sched_initialized) return (u64)frame;
    if (!current) return (u64)frame;

    if (fg_sig_deferred != 0) {
        int dsig = fg_sig_deferred;
        fg_sig_deferred = 0;
        sched_signal_fg(dsig);
    }

    u32 prev_slot = cur_slot();
    current->kstack_top = (u64)frame;
    sync_to(prev_slot);
    { extern void kcr3_reset(void); kcr3_reset(); }
    { extern volatile int fault_printing; fault_printing = 0; }

    u32 next_slot = ws_prepare_switch(sched_state, get_ticks_internal(),
                                      policy_keys, policy_slots,
                                      policy_tmp_keys, policy_tmp_slots);
    sync_from(prev_slot);
    sync_from(next_slot);

    if (next_slot == prev_slot) {
        sf_put(next_slot, WS_STATE_C, PROC_RUNNING);
        sf_put(next_slot, WS_WAIT_TICKS_C, 0);
        sync_from(next_slot);
        sched_need_resched = 0;
        hf_put(WS_H_NEED_RESCHED_C, 0);
        return (u64)frame;
    }

    process_t* prev = current;
    process_t* next = &processes[next_slot];
    next->state = PROC_RUNNING;
    next->wait_ticks = 0;
    next->ticks_left = TIME_SLICE_MS / (1000 / PIT_TARGET_HZ);
    sync_to(next_slot);

    if (prev->state != PROC_UNUSED && prev->state != PROC_ZOMBIE) {
        save_fpu(prev->fpu_context);
    }
    restore_fpu(next->fpu_context);

    if (prev->fs_base != next->fs_base || prev->cr3 != next->cr3) {
        u32 low = (u32)next->fs_base;
        u32 high = (u32)(next->fs_base >> 32);
        __asm__ volatile("wrmsr" : : "c"(0xC0000100), "a"(low), "d"(high));
    }

    tss_set_rsp0(next->kstack + KERNEL_STACK_SIZE);

    extern u64 kernel_stack_temp;
    kernel_stack_temp = next->kstack + KERNEL_STACK_SIZE;

    if (prev->cr3 != next->cr3) {
        __asm__ volatile ("mov %0, %%cr3" : : "r"(next->cr3) : "memory");
    }

    hf_put(WS_H_CURRENT_C, next_slot);
    hf_put(WS_H_NEED_RESCHED_C, 0);
    sched_need_resched = 0;
    current = next;

    return next->kstack_top;
}

void sched_do_switch_yield(void) {
    if (!sched_initialized) return;
    if (sched_locked) return;

    __asm__ volatile ("int $0x80");
}

void sched_thread_entry(void (*entry)(void*), void* arg) {
    __asm__ volatile ("sti");
    entry(arg);
    sched_exit(0);
}

static u32 alloc_pid(void) {
    return (u32)ws_pid_alloc(sched_state);
}

static void idle_loop(void) {
    while (1) {
        __asm__ volatile ("sti; hlt");
        if (sched_need_resched) {
            sched_need_resched = 0;
            __asm__ volatile ("int $0x80");
        }
    }
}

static void (*sched_deferred_irq_cb)(void);

void sched_set_deferred_irq_cb(void (*cb)(void)) {
    sched_deferred_irq_cb = cb;
}

static void pit_handler(void) {
    pit_ticks++;
    if (!sched_initialized) {
        return;
    }
    sched_tick();
    extern void drm_flush_if_dirty(void);
    if ((pit_ticks % 16) == 0) drm_flush_if_dirty();
    /* usb_poll used to run here every 8 ticks; in IRQ context a fault
     * inside it is misattributed to the interrupted process. It now
     * runs from the idle hook (see usb_core.c usb_init). */
    if (sched_deferred_irq_cb) sched_deferred_irq_cb();
}

static void pit_init(void) {
    u16 divisor = PIT_DIVIDER;
    outb(PIT_COMMAND_PORT, 0x36);
    io_wait();
    outb(PIT_CHANNEL0_PORT, (u8)(divisor & 0xFF));
    io_wait();
    outb(PIT_CHANNEL0_PORT, (u8)((divisor >> 8) & 0xFF));

    idt_register_irq(PIT_IRQ, pit_handler);
    irq_unmask(PIT_IRQ);
}

static void calibrate_tsc(void) {
    u32 start_ticks = pit_ticks;
    outb(0x43, 0x00);
    u8 lo = inb(0x40);
    u8 hi = inb(0x40);
    u16 prev = lo | (hi << 8);

    while (pit_ticks == start_ticks) {
        outb(0x43, 0x00);
        lo = inb(0x40);
        hi = inb(0x40);
        u16 cur = lo | (hi << 8);
        if (cur > prev) pit_ticks++;
        prev = cur;
    }

    u64 tsc_start;
    u32 tsc_low, tsc_high;
    __asm__ volatile ("rdtsc" : "=a"(tsc_low), "=d"(tsc_high));
    tsc_start = ((u64)tsc_high << 32) | tsc_low;

    u32 cal_start = pit_ticks;
    u32 target = cal_start + 100;

    while (pit_ticks < target) {
        outb(0x43, 0x00);
        lo = inb(0x40);
        hi = inb(0x40);
        u16 cur = lo | (hi << 8);
        if (cur > prev) pit_ticks++;
        prev = cur;
    }

    __asm__ volatile ("rdtsc" : "=a"(tsc_low), "=d"(tsc_high));
    u64 tsc_end = ((u64)tsc_high << 32) | tsc_low;
    u32 delta = pit_ticks - cal_start;

    if (delta > 0 && (tsc_end - tsc_start) > 0) {
        tsc_freq_hz = (tsc_end - tsc_start) * PIT_TARGET_HZ / delta;
        if (tsc_freq_hz > 0) {
            tsc_offset = tsc_start;
            tsc_calibrated = 1;
        }
    }
}

int sched_init(void) {
    __asm__ volatile ("cli");

    memset(processes, 0, sizeof(processes));
    ws_init(sched_state, MAX_PROCESSES);
    current = NULL;
    pit_ticks = 0;
    sched_locked = 0;
    sched_initialized = 0;

    __asm__ volatile("fninit");
    save_fpu(clean_fpu_state);

    process_t *idle = &processes[0];
    idle->pid = 0;
    strcpy(idle->name, "idle");
    strcpy(idle->chroot_path, "/");
    idle->state = PROC_READY;
    idle->static_prio = SCHED_IDLE_PRIO;
    idle->ticks_left = TIME_SLICE_MS / (1000 / PIT_TARGET_HZ) + 1000;
    idle->cr3 = (u64)0x1000;

    idle->kstack = sched_kstack_alloc();
    if (!idle->kstack) {
        return -1;
    }

    u64 stack_top = idle->kstack + KERNEL_STACK_SIZE;
    idle->kstack_top = stack_top - sizeof(struct interrupt_frame);

    struct interrupt_frame *frame = (struct interrupt_frame *)idle->kstack_top;
    memset(frame, 0, sizeof(*frame));

    frame->rax = 0;
    frame->rbx = 0;
    frame->rcx = 0;
    frame->rdx = 0;
    frame->rsi = 0;
    frame->rdi = 0;
    frame->rbp = 0;
    frame->r8 = 0;
    frame->r9 = 0;
    frame->r10 = 0;
    frame->r11 = 0;
    frame->r12 = 0;
    frame->r13 = 0;
    frame->r14 = 0;
    frame->r15 = 0;
    frame->error_code = 0;
    frame->vector = 128;
    frame->rip = (u64)idle_loop;
    frame->cs = 0x08;
    frame->rflags = 0x202;
    frame->rsp = stack_top;
    frame->ss = 0x10;

    memcpy(idle->fpu_context, clean_fpu_state, FPU_STATE_SIZE);

    tss_set_rsp0(stack_top);

    sync_to(0);
    ws_enqueue_ready(sched_state, 0);
    hf_put(WS_H_CURRENT_C, 0);
    hf_put(WS_H_PROC_COUNT_C, 1);
    current = idle;
    current->state = PROC_RUNNING;
    sync_to(0);

    pit_init();
    sched_initialized = 1;

    calibrate_tsc();
    current->ticks_left = TIME_SLICE_MS / (1000 / PIT_TARGET_HZ);
    sched_need_resched = 0;
    __asm__ volatile ("sti");
    return 0;
}

static void cr3_ref_inc(u64 cr3);

int sched_create_kthread(const char* name, void (*entry)(void*), void* arg) {
    if (!sched_initialized) return -1;

    __asm__ volatile ("cli");

    u32 slot = ws_slot_alloc(sched_state);
    if (slot == WS_NONE_C) {
        __asm__ volatile ("sti");
        return -1;
    }
    process_t* p = &processes[slot];
    memset(p, 0, sizeof(process_t));

    p->pending_signal = 0;
    p->pid = alloc_pid();
    p->ppid = current ? current->pid : 0;
    strncpy(p->name, name, 31);
    p->name[31] = '\0';
    strcpy(p->chroot_path, "/");
    p->state = PROC_READY;
    p->static_prio = SCHED_DEFAULT_PRIO;
    p->vruntime = current ? current->vruntime : 0;
    p->ticks_left = TIME_SLICE_MS / (1000 / PIT_TARGET_HZ);
    p->cr3 = current ? current->cr3 : (u64)0x1000;
    cr3_ref_inc(p->cr3); /* kernel thread shares the creator's address space */

    p->kstack = sched_kstack_alloc();
    if (!p->kstack) {
        sched_cr3_drop(p->cr3);
        p->state = PROC_UNUSED;
        sync_to(slot);
        __asm__ volatile ("sti");
        return -1;
    }

    u64 stack_top = p->kstack + KERNEL_STACK_SIZE;
    p->kstack_top = stack_top - sizeof(struct interrupt_frame);

    struct interrupt_frame *frame = (struct interrupt_frame *)p->kstack_top;
    memset(frame, 0, sizeof(*frame));

    frame->rax = 0;
    frame->rbx = 0;
    frame->rcx = 0;
    frame->rdx = 0;
    frame->rsi = (u64)arg;
    frame->rdi = (u64)entry;
    frame->rbp = 0;
    frame->r8 = 0;
    frame->r9 = 0;
    frame->r10 = 0;
    frame->r11 = 0;
    frame->r12 = 0;
    frame->r13 = 0;
    frame->r14 = 0;
    frame->r15 = 0;
    frame->error_code = 0;
    frame->vector = 128;
    frame->rip = (u64)sched_thread_entry;
    frame->cs = 0x08;
    frame->rflags = 0x202;
    frame->rsp = stack_top - 8;
    frame->ss = 0x10;

    memcpy(p->fpu_context, clean_fpu_state, FPU_STATE_SIZE);

    for (int i = 0; i < MAX_FDS; i++) {
        p->fds[i].used = 0;
    }

    p->heap_start = 0x40000000;
    p->heap_end = 0x40000000;
    p->mmap_end = MMAP_BASE;

    sync_to(slot);
    ws_enqueue_ready(sched_state, slot);
    hf_put(WS_H_PROC_COUNT_C, hf(WS_H_PROC_COUNT_C) + 1);

    __asm__ volatile ("sti");
    return p->pid;
}

void sched_yield(void) {
    if (!sched_initialized) return;

    sched_need_resched = 1;
    __asm__ volatile ("int $0x80");
}

/* IRQ wait state lives in the Wand block.  Syscalls must not mutate it
 * directly through process_t or sched_wake_irq() would never see the mask. */
void sched_irq_register(int irq) {
    if (!sched_initialized || irq < 0 || irq > 31) return;
    u32 slot = cur_slot();
    sync_to(slot);
    u64 mask = sf(slot, WS_IRQ_MASK_C) | (1ULL << irq);
    sf_put(slot, WS_IRQ_MASK_C, mask);
    if (current) current->irq_mask = (u32)mask;
}

int sched_irq_pending(int irq) {
    if (!sched_initialized || irq < 0 || irq > 31) return 0;
    return (int)((sf(cur_slot(), WS_IRQ_PENDING_C) >> irq) & 1ULL);
}

void sched_irq_ack(int irq) {
    if (!sched_initialized || irq < 0 || irq > 31) return;
    u32 slot = cur_slot();
    u64 pending = sf(slot, WS_IRQ_PENDING_C) & ~(1ULL << irq);
    sf_put(slot, WS_IRQ_PENDING_C, pending);
    if (current) current->irq_pending = (u32)pending;
}

process_t* sched_find_by_pid(u32 pid){
    for(int i=0;i<MAX_PROCESSES;i++) if(processes[i].state!=PROC_UNUSED && processes[i].pid==pid) return &processes[i];
    return 0;
}

void sched_sleep(u32 ms) {
    if (!current || !sched_initialized) return;

    u32 ticks = (ms * PIT_TARGET_HZ) / 1000;
    if (ticks == 0) ticks = 1;

    u32 slot = cur_slot();
    /* The state change and the sleep-list insert must be atomic with
     * respect to the timer: an IRQ rescheduling us in between would
     * leave us SLEEPING but absent from the list, never to be woken. */
    __asm__ volatile ("cli");
    current->state = PROC_SLEEPING;
    current->sleep_until = get_ticks_internal() + ticks;
    sync_to(slot);
    ws_sleep_insert(sched_state, slot);

    sched_do_switch_yield();
    __asm__ volatile ("sti");
}


void sched_exit(int code) {
    if (!current || !sched_initialized) return;
    u32 slot = cur_slot();

    /* Close fds on exit. Minimal cleanup: kchan endpoints need wakeups;
     * VFS nodes need refcount drop. Other fd types are best-effort. */
    for (int i = 0; i < MAX_FDS; i++) {
        if (!current->fds[i].used) continue;
        if (current->fds[i].type == 6 || current->fds[i].type == 7) {
            extern void kpipe_release_fd(fd_entry_t*);
            kpipe_release_fd(&current->fds[i]);
            current->fds[i].used = 0;
        } else if (current->fds[i].type == FD_TYPE_KCHAN) {
            kchan_close_fd(current, i);
        } else if ((current->fds[i].type == FD_TYPE_FILE || current->fds[i].type == FD_TYPE_DRM) &&
                   current->fds[i].data.vnode) {
            extern int vfs_close(vfs_node_t* node);
            vfs_close(current->fds[i].data.vnode);
            current->fds[i].used = 0;
            current->fds[i].data.vnode = NULL;
        } else if (current->fds[i].type == 8 && current->fds[i].data.vnode) {
            /* Epoll instances are refcounted shared objects: dropping this
             * process/thread's reference is safe (frees only at zero). */
            extern void epoll_close_ref(vfs_node_t* obj);
            epoll_close_ref(current->fds[i].data.vnode);
            current->fds[i].used = 0;
            current->fds[i].data.vnode = NULL;
        } else if (current->fds[i].type == 9 && current->fds[i].data.vnode) {
            extern void eventfd_close_ref(vfs_node_t* obj);
            eventfd_close_ref(current->fds[i].data.vnode);
            current->fds[i].used = 0;
            current->fds[i].data.vnode = NULL;
        } else if (current->fds[i].type == 10 && current->fds[i].data.vnode) {
            extern void timerfd_close_ref(vfs_node_t* obj);
            timerfd_close_ref(current->fds[i].data.vnode);
            current->fds[i].used = 0;
            current->fds[i].data.vnode = NULL;
        } else if (current->fds[i].type == FD_TYPE_PTYM || current->fds[i].type == FD_TYPE_PTYS) {
            extern void pty_ref_dec(fd_entry_t* e);
            pty_ref_dec(&current->fds[i]);
            current->fds[i].used = 0;
            current->fds[i].data.vnode = NULL;
        } else if (current->fds[i].type == FD_TYPE_UNIX && current->fds[i].data.unix_sock) {
            /* Deliberately NOT unix_close(): threads have their own
             * process_t with a copied fd table, so a thread exit/fault
             * here would tear down the whole process's sockets (Xorg's
             * listeners vanished when a thread faulted). Refs leak on
             * process exit instead -- the parent's sockets stay alive,
             * which is the safe direction. */
            current->fds[i].used = 0;
            current->fds[i].data.unix_sock = NULL;
        } else {
            current->fds[i].used = 0;
            current->fds[i].data.vnode = NULL;
        }
    }

    if (current->clear_child_tid) {
        u64 addr = (u64)current->clear_child_tid;
        if (addr >= 0x10000 && addr < 0x0000004000000000ULL) {
            u64 phys = paging_virt_to_phys_for((u64*)current->cr3, addr);
            if (phys) {
                u64 old = kcr3_enter();
                *(volatile int*)phys = 0;
                kcr3_exit(old);
                sched_wakeup((void*)addr);
            }
        }
        current->clear_child_tid = NULL;
    }

    __asm__ volatile ("cli");
    sync_to(slot);
    ws_exit(sched_state, slot, (u32)code);
    sync_from(slot);
    __asm__ volatile ("sti");

    /* A CLONE_VFORK parent may be blocked waiting for this child. */
    sched_wakeup((void*)current->cr3);

    sched_do_switch_yield();

    while (1) __asm__ volatile ("hlt");
}


void sched_tick(void) {
    if (!current || !sched_initialized) return;

    u32 slot = cur_slot();
    hf_put(WS_H_TICKS_C, pit_ticks);
    sync_to(slot);
    ws_tick(sched_state, TIME_SLICE_MS / (1000 / PIT_TARGET_HZ));
    sync_from(slot);
    sched_need_resched = (int)hf(WS_H_NEED_RESCHED_C);
    /* Futex timed waits: wake channels whose deadline has passed so the
     * waiter returns ETIMEDOUT (channel-blocked procs have no other
     * timeout wakeup). ws_wake_channel only touches BLOCKED procs, so a
     * stale deadline on a runnable proc is a harmless no-op. */
    for (u32 i = 0; i < MAX_PROCESSES; i++) {
        process_t *p = &processes[i];
        if (p->futex_deadline_ms != 0 && (u64)pit_ticks >= p->futex_deadline_ms && p->waiting_for) {
            sched_wakeup_irq((void *)p->waiting_for);
        }
    }
}


/* Address-space reference counting.  clone_vm threads share their
 * parent's cr3, so the space may only be freed when the last task
 * using it exits.  Spaces without an entry are unshared. */
#define CR3_REF_MAX 256
static struct { u64 cr3; int refs; } cr3_ref_tab[CR3_REF_MAX];

static u64 cr3_ref_overflow = 0;
static void cr3_ref_inc(u64 cr3) {
    if (!cr3 || cr3 == 0x1000) return;
    for (int i = 0; i < CR3_REF_MAX; i++) {
        if (cr3_ref_tab[i].refs > 0 && cr3_ref_tab[i].cr3 == cr3) { cr3_ref_tab[i].refs++; return; }
    }
    for (int i = 0; i < CR3_REF_MAX; i++) {
        if (cr3_ref_tab[i].refs == 0) { cr3_ref_tab[i].cr3 = cr3; cr3_ref_tab[i].refs = 1; return; }
    }
    cr3_ref_overflow++;
}

/* Returns 0 when the caller should free the address space. */
int sched_cr3_release(u64 cr3) {
    if (!cr3 || cr3 == 0x1000) return 1;
    for (int i = 0; i < CR3_REF_MAX; i++) {
        if (cr3_ref_tab[i].refs > 0 && cr3_ref_tab[i].cr3 == cr3) {
            cr3_ref_tab[i].refs--;
            if (cr3_ref_tab[i].refs == 0) { cr3_ref_tab[i].cr3 = 0; return 0; }
            return 1;
        }
    }
    /* No entry: never inc'd (or already released). Do NOT free: returning
     * "free it" here frees live address spaces whose inc overflowed or
     * was skipped by a direct-free error path. Leak is the safe direction. */
    return 1;
}

void sched_cr3_hold(u64 cr3) { cr3_ref_inc(cr3); }

/* Release one holder; frees the address space when none remain. */
void sched_cr3_drop(u64 cr3) {
    if (!cr3 || cr3 == 0x1000) return;
    if (sched_cr3_release(cr3) == 0) {
        free_address_space((u64*)cr3);
        { extern void vma_clear_cr3(u64); vma_clear_cr3(cr3); }
    }
}

int sched_waitpid(int pid, int *status, int options) {
    if (!sched_initialized) return -1;

    while (1) {
        __asm__ volatile ("cli");
        sync_all_to();
        /* Selector semantics + own-children only, decided in Wand
         * (ws_find_child_zombie/ws_has_child).  pid is a signed waitpid
         * selector here: >0 exact child, 0 caller's pgid, <-1 pgid -pid,
         * -1 any child.  Returns the ACTUAL reaped pid (the old code
         * returned the argument, so waitpid(-1) reaped nothing and
         * reported pid -1 even when it did). */
        u32 slot = ws_find_child_zombie(sched_state, (i64)pid);
        if (slot != WS_NONE_C) {
            u64 kstack = 0;
            u64 cr3 = 0;
            int child_pid = (int)sf(slot, WS_PID_C);
            if (status) *status = (int)sf(slot, WS_EXIT_CODE_C);
            ws_reap(sched_state, slot, &kstack, &cr3);
            sync_from(slot);
            __asm__ volatile ("sti");

            if (kstack) sched_kstack_free(kstack);
            sched_cr3_drop(cr3);
            return child_pid;
        }
        u32 has = ws_has_child(sched_state, (i64)pid);
        __asm__ volatile ("sti");
        if (!has) return -10; /* ECHILD: no matching child exists */
        if (options & 1) return 0; /* WNOHANG */
        sched_yield();
    }
}


u32 sched_get_pid(void) { return current ? current->pid : 0; }
u32 sched_current_uid(void) { return current ? current->uid : 0; }
u32 sched_current_gid(void) { return current ? current->gid : 0; }
u32 sched_current_euid(void) { return current ? current->euid : 0; }
u32 sched_current_egid(void) { return current ? current->egid : 0; }
u32 sched_get_ppid(void) { return current ? current->ppid : 0; }
process_t* sched_current(void) { return current; }

int sched_get_processes(process_t** buf, int max) {
    if (max < 0) return 0;
    u32 n = ws_get_processes(sched_state, ps_slots, (u32)max);
    for (u32 i = 0; i < n; i++) {
        buf[i] = &processes[ps_slots[i]];
    }
    return (int)n;
}


int sched_kill_signal(int pid, int sig) {
    if (!sched_initialized) return -1;
    if (sig < 0 || sig > 64) return -1;
    __asm__ volatile ("cli");
    sync_all_to();
    u64 sent = ws_kill_target(sched_state, (i64)pid, (u64)sig);
    if (sent > 0) {
        sync_all_from();
        sched_need_resched = (int)hf(WS_H_NEED_RESCHED_C);
    }
    __asm__ volatile ("sti");
    return sent > 0 ? 0 : -1;
}

int sched_kill(int pid) {
    if (!sched_initialized) return -1;
    __asm__ volatile ("cli");
    sync_all_to();
    u32 result = ws_kill(sched_state, (u32)pid);
    if (result == 0) {
        sync_all_from();
        sched_need_resched = (int)hf(WS_H_NEED_RESCHED_C);
    }
    __asm__ volatile ("sti");
    return result == 0 ? 0 : -1;
}

/* Last-resort reclaim: kill the process with the largest address space.
 * Called by the physical allocator when it runs out of pages; returns 1 if
 * memory was reclaimed.  Never kills pid 0/1 or the caller. */
static u64 oom_scores[MAX_PROCESSES];
int sched_oom_kill(void) {
    if (!sched_initialized || !current) return 0;
    /* Save/restore IF instead of cli/sti: callers may already be inside a
     * cli region (kcr3 phys-access wrapper in pmm_alloc_page); an
     * unconditional sti there re-opens a preemption window mid-wrapper. */
    u64 oom_flags;
    __asm__ volatile("pushfq; pop %0" : "=r"(oom_flags));
    __asm__ volatile ("cli");
    u32 cur = cur_slot();
    for (u32 i = 0; i < MAX_PROCESSES; i++) {
        u64 cr3 = sf(i, WS_CR3_C);
        if (i == cur || sf(i, WS_STATE_C) == PROC_UNUSED ||
            sf(i, WS_PID_C) <= 1 || cr3 < 0x2000) {
            oom_scores[i] = 0;
            continue;
        }
        oom_scores[i] = paging_count_user_pages((u64*)cr3);
    }
    u32 slot = ws_oom_pick(sched_state, oom_scores, cur);
    int reclaimed = 0;
    if (slot != WS_NONE_C) {
        char victim[32];
        strncpy(victim, processes[slot].name, 31);
        victim[31] = '\0';
        u32 vpid = (u32)sf(slot, WS_PID_C);
        u64 kstack = 0, cr3 = 0;
        ws_oom_reap(sched_state, slot, &kstack, &cr3);
        sync_from(slot);
        if (kstack) sched_kstack_free(kstack);
        if (cr3) sched_cr3_drop(cr3);
        print("OOM: killed pid "); printnum(vpid); print(" ("); print(victim);
        print(") pages="); printnum(oom_scores[slot]); print("\n");
        reclaimed = 1;
    }
    __asm__ volatile("push %0; popfq" :: "r"(oom_flags) : "memory");
    return reclaimed;
}


int sched_set_priority(int pid, u32 prio) {
    if (!sched_initialized) return -1;
    __asm__ volatile ("cli");
    sync_all_to();
    u32 result = ws_set_priority(sched_state, (u32)pid, prio);
    if (result == 0) {
        sync_all_from();
        sched_need_resched = (int)hf(WS_H_NEED_RESCHED_C);
    }
    __asm__ volatile ("sti");
    return result == 0 ? 0 : -1;
}


int sched_start(void) {
    if (!current || !sched_initialized) {
        print("SCHED: not initialized\n");
        return -1;
    }
    { extern void drm_late_summary(void); drm_late_summary(); }
    while (1) {
        __asm__ volatile("sti; hlt");
        if (sched_need_resched) {
            sched_need_resched = 0;
            __asm__ volatile("int $0x80");
        }
    }
    return 0;
}

int sched_clone(u64 user_rip, u64 user_rsp) {
    if (!sched_initialized) return -1;
    if ((user_rsp & 0xFULL) != 0) return -1;

    __asm__ volatile ("cli");

    process_t *parent = current;
    if (!parent) {
        __asm__ volatile ("sti");
        return -1;
    }

    u32 slot = ws_slot_alloc(sched_state);
    if (slot == WS_NONE_C) {
        __asm__ volatile ("sti");
        return -1;
    }
    process_t* child = &processes[slot];
    memset(child, 0, sizeof(process_t));

    child->pid = alloc_pid();
    child->ppid = parent->pid;
    strncpy(child->name, parent->name, 27);
    child->name[27] = '\0';
    strcpy(child->chroot_path, parent->chroot_path);
    child->state = PROC_READY;
    child->static_prio = parent->static_prio;
    child->vruntime = parent->vruntime;
    child->ticks_left = TIME_SLICE_MS / (1000 / PIT_TARGET_HZ);

    if (parent->cr3 == (u64)0x1000) {
        child->cr3 = parent->cr3;
    } else {
        u64* cas = copy_address_space((u64*)parent->cr3);
        if (!cas) {
            child->state = PROC_UNUSED;
            sync_to(slot);
            __asm__ volatile ("sti");
            return -1;
        }
        child->cr3 = (u64)cas;
    }
    cr3_ref_inc(child->cr3);

    child->heap_start = parent->heap_start;
    child->heap_end = parent->heap_end;
    child->mmap_end = parent->mmap_end;
    child->user_rip = user_rip;
    child->user_rsp = user_rsp;

    for (int i = 0; i < MAX_FDS; i++) {
        child->fds[i] = parent->fds[i];
        if (!child->fds[i].used) continue;
        if ((child->fds[i].type == FD_TYPE_FILE || child->fds[i].type == FD_TYPE_DRM) &&
            child->fds[i].data.vnode) {
            child->fds[i].data.vnode->refcount++;
        } else if (child->fds[i].type == FD_TYPE_KCHAN && child->fds[i].data.vnode) {
            typedef struct { int refcount; } kchan_ref_t;
            ((kchan_ref_t *)child->fds[i].data.vnode)->refcount++;
        } else if (child->fds[i].type == 6 || child->fds[i].type == 7) {
            kpipe_fd_ref(&child->fds[i]);
        } else if (child->fds[i].type == 9 && child->fds[i].data.vnode) {
            extern void eventfd_fork_ref(vfs_node_t* obj);
            eventfd_fork_ref(child->fds[i].data.vnode);
        } else if (child->fds[i].type == 10 && child->fds[i].data.vnode) {
            extern void timerfd_fork_ref(vfs_node_t* obj);
            timerfd_fork_ref(child->fds[i].data.vnode);
        } else if (child->fds[i].type == FD_TYPE_UNIX && child->fds[i].data.unix_sock) {
            /* Without this, a fork+exec child's CLOEXEC close (sys_close ->
             * unix_close refs--) drops the PARENT's socket refcount to 0
             * and recycles its slot: Xorg's xkbcomp subprocess inheriting
             * the CLOEXEC X listeners made both listener slots vanish
             * (clients then got found=0 on connect). */
            ((unix_socket_t *)child->fds[i].data.unix_sock)->refs++;
        } else if (child->fds[i].type == 8 && child->fds[i].data.vnode) {
            extern void epoll_fork_ref(vfs_node_t* obj);
            epoll_fork_ref(child->fds[i].data.vnode);
        } else if (child->fds[i].type == FD_TYPE_PTYM || child->fds[i].type == FD_TYPE_PTYS) {
            extern void pty_ref_inc(fd_entry_t* e);
            pty_ref_inc(&child->fds[i]);
        }
    }

    memcpy(child->fpu_context, parent->fpu_context, FPU_STATE_SIZE);
    child->fs_base = parent->fs_base;
    child->uid = parent->uid; child->gid = parent->gid;
    child->euid = parent->euid; child->egid = parent->egid; strncpy(child->exe_path, parent->exe_path, 255); child->exe_path[255] = 0;
    child->suid = parent->suid; child->sgid = parent->sgid;
    child->no_new_privs = parent->no_new_privs;
    child->rlim_nofile_cur = parent->rlim_nofile_cur;
    child->gs_base = parent->gs_base;
    child->sig_mask = parent->sig_mask;
    child->robust_list = parent->robust_list;
    child->sigaltstack_sp = parent->sigaltstack_sp;
    child->sigaltstack_size = parent->sigaltstack_size;
    child->sigaltstack_flags = parent->sigaltstack_flags;
    memcpy(child->sig_handlers, parent->sig_handlers, sizeof(parent->sig_handlers));
    memcpy(child->sig_disp, parent->sig_disp, sizeof(parent->sig_disp));
    memcpy(child->sig_flags, parent->sig_flags, sizeof(parent->sig_flags));
    child->sig_restorer = parent->sig_restorer;

    child->fs_base = parent->fs_base;
    child->uid = parent->uid; child->gid = parent->gid;
    child->euid = parent->euid; child->egid = parent->egid; strncpy(child->exe_path, parent->exe_path, 255); child->exe_path[255] = 0;
    child->suid = parent->suid; child->sgid = parent->sgid;
    child->no_new_privs = parent->no_new_privs;
    child->rlim_nofile_cur = parent->rlim_nofile_cur;

    child->kstack = sched_kstack_alloc();
    if (!child->kstack) {
        sched_cr3_drop(child->cr3);
        child->state = PROC_UNUSED;
        sync_to(slot);
        __asm__ volatile ("sti");
        return -1;
    }

    u64 stack_top = child->kstack + KERNEL_STACK_SIZE;
    child->kstack_top = stack_top - sizeof(struct interrupt_frame);

    struct interrupt_frame *frame = (struct interrupt_frame *)child->kstack_top;
    memset(frame, 0, sizeof(*frame));

    frame->rax = 0;
    frame->rbx = 0;
    frame->rcx = 0;
    frame->rdx = 0;
    frame->rsi = 0;
    frame->rdi = 0;
    frame->rbp = 0;
    frame->r8  = 0;
    frame->r9  = 0;
    frame->r10 = 0;
    frame->r11 = 0;
    frame->r12 = 0;
    frame->r13 = 0;
    frame->r14 = 0;
    frame->r15 = 0;

    frame->error_code = 0;
    frame->vector = 128;
    frame->rip = user_rip;
    frame->cs = 0x2B;
    frame->rflags = 0x202;
    frame->rsp = user_rsp;
    frame->ss = 0x23;

    u64 guard_phys = (u64)pmm_alloc_page();
    if (guard_phys) {
        { extern u64 kcr3_enter(void); extern void kcr3_exit(u64); u64 o = kcr3_enter(); memset((void*)guard_phys, 0, 4096); kcr3_exit(o); }
        paging_map_for_process((u64*)child->cr3, guard_phys, 0x0000004000000000ULL, PAGE_PRESENT | PAGE_USER | PAGE_NX);
    }

    sync_to(slot);
    ws_enqueue_ready(sched_state, slot);
    hf_put(WS_H_PROC_COUNT_C, hf(WS_H_PROC_COUNT_C) + 1);

    __asm__ volatile ("sti");
    return child->pid;
}

int sched_create_process(const char* name, u8* elf_data, u32 elf_size) {
    if (!sched_initialized) return -1;

    __asm__ volatile ("cli");

    u32 slot = ws_slot_alloc(sched_state);
    if (slot == WS_NONE_C) {
        __asm__ volatile ("sti");
        return -1;
    }
    process_t* p = &processes[slot];
    memset(p, 0, sizeof(process_t));

    p->pending_signal = 0;
    p->pid = alloc_pid();
    p->ppid = current ? current->pid : 0;
    strncpy(p->name, name, 31);
    p->name[31] = '\0';
    strcpy(p->chroot_path, "/");
    p->state = PROC_READY;
    p->static_prio = SCHED_DEFAULT_PRIO;
    p->vruntime = current ? current->vruntime : 0;
    p->ticks_left = TIME_SLICE_MS / (1000 / PIT_TARGET_HZ);

    u64* pml4 = create_address_space();
    if (!pml4) {
        p->state = PROC_UNUSED;
        sync_to(slot);
        __asm__ volatile ("sti");
        return -1;
    }
    p->cr3 = (u64)pml4;
    cr3_ref_inc(p->cr3);

    u64 max_vaddr = 0;
    u64 entry = binfmt_load(elf_data, elf_size, pml4, &max_vaddr, (void*)0);
    if (entry == 0) {
        sched_cr3_drop((u64)pml4);
        p->state = PROC_UNUSED;
        sync_to(slot);
        __asm__ volatile ("sti");
        return -1;
    }
    u64 interp_base = 0, interp_entry = 0; int has_interp = 0;
    char interp_path[256]; interp_path[0]=0;
    extern int elf_get_interp(u8 *data, u32 size, char *out, u32 outsz);
    typedef struct { u64 vaddr,filesz,memsz,align; int present; } _elf_tls_info_t;
    extern u64 elf_load_at(u8 *data, u32 size, u64* pml4, u64* out_max_vaddr, u64 load_bias, void* out_tls);
    int gi = elf_get_interp(elf_data, elf_size, interp_path, sizeof(interp_path));
    if (gi == 0) {
        has_interp = 1;
        u8* interp_data=NULL; u32 interp_size=0;
        extern int vfs_read_entire(const char* path, u8** out_data, u32* out_size);
        extern int get_module_data(const char* name, u8** buf, u32* size);
        if (vfs_read_entire(interp_path,&interp_data,&interp_size)!=0) {
            const char* iname=strrchr(interp_path,'/'); iname=iname?iname+1:interp_path;
            int ok=get_module_data(iname,&interp_data,&interp_size);
            if (ok!=0 && strcmp(iname,"ld-linux-x86-64.so.2")==0) ok=get_module_data("ld-linux.so.2",&interp_data,&interp_size);
            if (ok!=0) { char mp[256]; strcpy(mp,"/modules/"); strcat(mp,iname); ok=vfs_read_entire(mp,&interp_data,&interp_size); }
            if (ok!=0) { print("[init] interp missing\n"); sched_cr3_drop((u64)pml4); p->state=PROC_UNUSED; sync_to(slot); __asm__ volatile("sti"); return -1; }
        }
        u64 imax=0; u64 ibias=0x20000000ULL;
        interp_entry = elf_load_at(interp_data, interp_size, pml4, &imax, ibias, (void*)0);
        if (interp_entry==0) { kfree(interp_data); sched_cr3_drop((u64)pml4); p->state=PROC_UNUSED; sync_to(slot); __asm__ volatile("sti"); return -1; }
        elf64_hdr_t* ih=(elf64_hdr_t*)interp_data; u64 imin=~0ULL;
        for(int ii=0;ii<ih->phnum;ii++){ elf64_phdr_t* iph=(elf64_phdr_t*)(interp_data+ih->phoff+ii*ih->phentsize); if(iph->type==PT_LOAD && iph->vaddr<imin) imin=iph->vaddr; }
        if(imin==~0ULL) imin=0;
        interp_base = (ih->type==ET_EXEC)?0:(ibias-(imin&~0xFFFULL));
        if (imax>max_vaddr) max_vaddr=imax;
        kfree(interp_data);
    }
    p->user_rip = has_interp ? interp_entry : entry;
    p->heap_start = (max_vaddr + 4095) & ~4095ULL;
    p->heap_end = p->heap_start;
    p->mmap_end = MMAP_BASE;

    u64 user_stack_top = 0x0000004000000000ULL;
    u64 stack_pages = 64;
    for (u64 i = 0; i < stack_pages; i++) {
        u64 phys = (u64)pmm_alloc_page();
        if (!phys) {
            sched_cr3_drop((u64)pml4);
            p->state = PROC_UNUSED;
            sync_to(slot);
            __asm__ volatile ("sti");
            return -1;
        }
        u64 virt = user_stack_top - (stack_pages - i) * 4096;
        if (paging_map_for_process(pml4, phys, virt, PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER | PAGE_NX) != 0) {
            pmm_free_page((void*)phys);
            sched_cr3_drop((u64)pml4);
            p->state = PROC_UNUSED;
            sync_to(slot);
            __asm__ volatile ("sti");
            return -1;
        }
    }

    u64 guard_phys = (u64)pmm_alloc_page();
    if (guard_phys) {
        { extern u64 kcr3_enter(void); extern void kcr3_exit(u64); u64 o = kcr3_enter(); memset((void*)guard_phys, 0, 4096); kcr3_exit(o); }
        paging_map_for_process(pml4, guard_phys, user_stack_top, PAGE_PRESENT | PAGE_USER | PAGE_NX);
    }
    print("  [create] stack mapped\n");

    u64 old_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
    __asm__ volatile("mov %0, %%cr3" : : "r"(pml4) : "memory");

    u64 rsp = user_stack_top;
    rsp &= ~0xFULL;

    u64 name_len = strlen(name) + 1;
    rsp -= name_len;
    memcpy((void*)rsp, name, name_len);
    u64 prog_name_ptr = rsp;

    u8 random_bytes[16] = {0};
    rsp -= 16;
    memcpy((void*)rsp, random_bytes, 16);
    u64 at_random_ptr = rsp;

    /* Stack layout: argc, argv[], NULL, envp[], NULL, auxv[] */
    u64 stack_words = 4 + 24;  /* argc/argv/envp + 12 auxv pairs */
    rsp -= stack_words * 8;
    rsp &= ~0xFULL;

    /* Derive real program-header info so static glibc can parse its own ELF
     * image (AT_PHDR/AT_PHENT/AT_PHNUM were bogus before, causing a NULL deref
     * during startup). */
    elf64_hdr_t* eh = (elf64_hdr_t*)elf_data;
    u64 phdr_addr = 0, phnum = 0, phentsize = 0, load_bias = 0;
    if (elf_size >= sizeof(elf64_hdr_t) && eh->phnum &&
        eh->phoff + eh->phnum * eh->phentsize <= elf_size) {
        phnum = eh->phnum;
        phentsize = eh->phentsize;
        u64 min_vaddr = 0xFFFFFFFFFFFFFFFFULL;
        for (int i = 0; i < eh->phnum; i++) {
            elf64_phdr_t* ph = (elf64_phdr_t*)(elf_data + eh->phoff + i * eh->phentsize);
            if (ph->type == PT_LOAD && ph->vaddr < min_vaddr) min_vaddr = ph->vaddr;
        }
        if (min_vaddr == 0xFFFFFFFFFFFFFFFFULL) min_vaddr = 0;
        load_bias = (eh->type == ET_EXEC) ? 0 : (0x40000000ULL - min_vaddr);
        for (int i = 0; i < eh->phnum; i++) {
            elf64_phdr_t* ph = (elf64_phdr_t*)(elf_data + eh->phoff + i * eh->phentsize);
            if (ph->type == PT_LOAD && eh->phoff >= ph->offset &&
                eh->phoff < ph->offset + ph->filesz) {
                phdr_addr = ph->vaddr + load_bias + (eh->phoff - ph->offset);
                break;
            }
        }
    }

    *(u64*)rsp = 1;                    /* argc */
    *(u64*)(rsp + 8) = prog_name_ptr;  /* argv[0] */
    *(u64*)(rsp + 16) = 0;             /* argv terminator */
    *(u64*)(rsp + 24) = 0;             /* envp terminator */

    u64* auxv = (u64*)(rsp + 32);
    u64 at_entry = entry;
    auxv[0] = 3;  auxv[1] = phdr_addr;         /* AT_PHDR */
    auxv[2] = 4;  auxv[3] = phentsize;         /* AT_PHENT */
    auxv[4] = 5;  auxv[5] = phnum;             /* AT_PHNUM */
    auxv[6] = 6;  auxv[7] = 4096;              /* AT_PAGESZ */
    auxv[8] = 9;  auxv[9] = at_entry;          /* AT_ENTRY */
    auxv[10] = 7;  auxv[11] = interp_base;     /* AT_BASE */
    auxv[12] = 23; auxv[13] = 0;               /* AT_SECURE */
    auxv[14] = 25; auxv[15] = at_random_ptr;   /* AT_RANDOM */
    auxv[16] = 11; auxv[17] = 0;               /* AT_UID */
    auxv[18] = 12; auxv[19] = 0;               /* AT_EUID */
    auxv[20] = 17; auxv[21] = 100;             /* AT_CLKTCK */
    auxv[22] = 0;  auxv[23] = 0;               /* AT_NULL */

    __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");

    p->user_rsp = rsp;

    p->kstack = sched_kstack_alloc();
    print("  [create] kstack="); printhex(p->kstack); print("\n");
    if (!p->kstack) {
        sched_cr3_drop((u64)pml4);
        p->state = PROC_UNUSED;
        sync_to(slot);
        __asm__ volatile ("sti");
        return -1;
    }

    u64 stack_top = p->kstack + KERNEL_STACK_SIZE;
    p->kstack_top = stack_top - sizeof(struct interrupt_frame);

    struct interrupt_frame *frame = (struct interrupt_frame *)p->kstack_top;
    memset(frame, 0, sizeof(*frame));

    frame->rax = 0;
    frame->rbx = 0;
    frame->rcx = 0;
    frame->rdx = 0;
    frame->rsi = rsp + 8;
    frame->rdi = 1;
    frame->rbp = 0;
    frame->r8  = 0;
    frame->r9  = 0;
    frame->r10 = 0;
    frame->r11 = 0;
    frame->r12 = 0;
    frame->r13 = 0;
    frame->r14 = 0;
    frame->r15 = 0;

    frame->error_code = 0;
    frame->vector = 128;
    frame->rip = has_interp ? interp_entry : entry;
    frame->cs = 0x2B;
    frame->rflags = 0x202;
    frame->rsp = rsp;
    frame->ss = 0x23;

    memcpy(p->fpu_context, clean_fpu_state, FPU_STATE_SIZE);

    for (int i = 0; i < MAX_FDS; i++) {
        p->fds[i].used = 0;
        p->fds[i].type = 0;
        p->fds[i].data.vnode = NULL;
        p->fds[i].pos = 0;
        p->fds[i].flags = 0;
    }

    p->fds[0].used = 1;
    p->fds[1].used = 1;
    p->fds[2].used = 1;

    sync_to(slot);
    ws_enqueue_ready(sched_state, slot);
    hf_put(WS_H_PROC_COUNT_C, hf(WS_H_PROC_COUNT_C) + 1);

    __asm__ volatile ("sti");
    return p->pid;
}

void sched_block_on(void *channel) {
    if (!current || !sched_initialized) return;
    __asm__ volatile ("cli");
    u32 slot = cur_slot();
    current->state = PROC_BLOCKED;
    current->waiting_for = (struct process *)channel;
    sync_to(slot);
    __asm__ volatile ("sti");
    sched_do_switch_yield();
}


static u32 sched_wakeup_locked_lim(void *channel, u32 limit) {
    if (!sched_initialized) return 0;
    sync_all_to();
    u32 woke = ws_wake_channel(sched_state, (u64)channel, limit);
    if (woke != 0) {
        sync_all_from();
        sched_need_resched = 1;
    }
    return woke;
}
static void sched_wakeup_locked(void *channel) {
    (void)sched_wakeup_locked_lim(channel, 0);
}


u32 sched_wakeup(void *channel) {
    if (!sched_initialized) return 0;
    __asm__ volatile ("cli");
    u32 woke = sched_wakeup_locked_lim(channel, 0);
    __asm__ volatile ("sti");
    return woke;
}
u32 sched_wake_n(void *channel, u32 n) {
    if (!sched_initialized) return 0;
    __asm__ volatile ("cli");
    u32 woke = sched_wakeup_locked_lim(channel, n);
    __asm__ volatile ("sti");
    return woke;
}

/*
 * IRQ handlers already run with IF=0 and send EOI themselves. Calling
 * sched_wakeup() from one used to execute `sti` inside the interrupt handler,
 * which can lose/reorder the next IRQ. Use this from interrupt context.
 */
void sched_wakeup_irq(void *channel) {
    sched_wakeup_locked(channel);
}

int spawn_userspace_init(void) {
    u8 *init_data = NULL;
    u32 init_size = 0;

    const char* init_paths[] = {"/sbin/init", "/bin/init", "/init", 0};
    for (int i = 0; init_paths[i]; i++) {
        if (vfs_read_entire(init_paths[i], &init_data, &init_size) != 0) continue;
        int pid = sched_create_process("init", init_data, init_size);
        kfree(init_data);
        if (pid >= 0) return 0;
    }

    extern int get_module_data(const char* name, u8** buf, u32* size);
    if (get_module_data("init", &init_data, &init_size) == 0) {
        print("[init] loaded from Multiboot2\n");
        int pid = sched_create_process("init", init_data, init_size);
        kfree(init_data);
        if (pid >= 0) return 0;
    }

    print("[init] not found\n");
    return 0;
}

int sched_fork(void *frame_ptr) {
    if (!sched_initialized || !frame_ptr) return -1;

    sched_irqflags_t irq_flags = sched_irq_save();

    process_t *parent = current;
    if (!parent) {
        sched_irq_restore(irq_flags);
        return -1;
    }

    trap_frame_t *parent_frame = (trap_frame_t *)frame_ptr;

    u32 slot = ws_slot_alloc(sched_state);
    if (slot == WS_NONE_C) {
        sched_irq_restore(irq_flags);
        return -12; /* no slot */
    }
    process_t* child = &processes[slot];
    memset(child, 0, sizeof(process_t));

    child->pid = alloc_pid();
    child->ppid = parent->pid;
    strncpy(child->name, parent->name, 31);
    child->name[31] = '\0';
    strcpy(child->chroot_path, parent->chroot_path);
    child->state = PROC_READY;
    child->static_prio = parent->static_prio;
    child->vruntime = parent->vruntime;
    child->ticks_left = TIME_SLICE_MS / (1000 / PIT_TARGET_HZ);

    if (parent->cr3 == (u64)0x1000) {
        child->cr3 = parent->cr3;
    } else {
        u64* cas = copy_address_space((u64*)parent->cr3);
        if (!cas) {
            extern u64 memory_free(void), memory_used(void);
            extern void print(const char*); extern void printhex(u64);
            print("[fork] cas fail free="); printhex(memory_free()); print(" used="); printhex(memory_used()); print("\n");
            child->state = PROC_UNUSED;
            sync_to(slot);
            sched_irq_restore(irq_flags);
            return -13; /* copy_address_space failed */
        }
        child->cr3 = (u64)cas;
    }
    cr3_ref_inc(child->cr3);

    child->heap_start = parent->heap_start;
    child->heap_end = parent->heap_end;
    child->mmap_end = parent->mmap_end;

    for (int i = 0; i < MAX_FDS; i++) {
        child->fds[i] = parent->fds[i];
        if (!child->fds[i].used) continue;
        if ((child->fds[i].type == FD_TYPE_FILE || child->fds[i].type == FD_TYPE_DRM) &&
            child->fds[i].data.vnode) {
            child->fds[i].data.vnode->refcount++;
        } else if (child->fds[i].type == FD_TYPE_KCHAN && child->fds[i].data.vnode) {
            typedef struct { int refcount; } kchan_ref_t;
            ((kchan_ref_t *)child->fds[i].data.vnode)->refcount++;
        } else if (child->fds[i].type == 6 || child->fds[i].type == 7) {
            kpipe_fd_ref(&child->fds[i]);
        } else if (child->fds[i].type == 9 && child->fds[i].data.vnode) {
            extern void eventfd_fork_ref(vfs_node_t* obj);
            eventfd_fork_ref(child->fds[i].data.vnode);
        } else if (child->fds[i].type == 10 && child->fds[i].data.vnode) {
            extern void timerfd_fork_ref(vfs_node_t* obj);
            timerfd_fork_ref(child->fds[i].data.vnode);
        } else if (child->fds[i].type == FD_TYPE_UNIX && child->fds[i].data.unix_sock) {
            /* Same fix as sched_clone's copy loop: without refs++ here a
             * fork+exec child's CLOEXEC close recycles the PARENT's unix
             * sockets (this is the loop sys_fork/sys_clone actually use;
             * Xorg's xkbcomp child was killing its inherited listeners). */
            ((unix_socket_t *)child->fds[i].data.unix_sock)->refs++;
        } else if (child->fds[i].type == 8 && child->fds[i].data.vnode) {
            extern void epoll_fork_ref(vfs_node_t* obj);
            epoll_fork_ref(child->fds[i].data.vnode);
        } else if (child->fds[i].type == FD_TYPE_PTYM || child->fds[i].type == FD_TYPE_PTYS) {
            extern void pty_ref_inc(fd_entry_t* e);
            pty_ref_inc(&child->fds[i]);
        }
    }

    memcpy(child->fpu_context, parent->fpu_context, FPU_STATE_SIZE);
    child->fs_base = parent->fs_base;
    child->uid = parent->uid; child->gid = parent->gid;
    child->euid = parent->euid; child->egid = parent->egid; strncpy(child->exe_path, parent->exe_path, 255); child->exe_path[255] = 0;
    child->suid = parent->suid; child->sgid = parent->sgid;
    child->no_new_privs = parent->no_new_privs;
    child->rlim_nofile_cur = parent->rlim_nofile_cur;
    child->gs_base = parent->gs_base;
    child->sig_mask = parent->sig_mask;
    child->robust_list = parent->robust_list;
    child->sigaltstack_sp = parent->sigaltstack_sp;
    child->sigaltstack_size = parent->sigaltstack_size;
    child->sigaltstack_flags = parent->sigaltstack_flags;
    memcpy(child->sig_handlers, parent->sig_handlers, sizeof(parent->sig_handlers));
    memcpy(child->sig_disp, parent->sig_disp, sizeof(parent->sig_disp));
    memcpy(child->sig_flags, parent->sig_flags, sizeof(parent->sig_flags));
    child->sig_restorer = parent->sig_restorer;

    child->kstack = sched_kstack_alloc();
    if (!child->kstack) {
        extern u64 memory_free(void), memory_used(void), memory_total(void);
        extern void print(const char*); extern void printhex(u64);
        print("[fork] kstack alloc fail free="); printhex(memory_free()); print(" used="); printhex(memory_used()); print(" total="); printhex(memory_total()); print("\n");
        sched_cr3_drop(child->cr3);
        child->state = PROC_UNUSED;
        sync_to(slot);
        sched_irq_restore(irq_flags);
        return -14; /* kstack alloc failed */
    }

    u64 stack_top = child->kstack + KERNEL_STACK_SIZE;
    u64 child_frame_addr = (stack_top - sizeof(struct interrupt_frame)) & ~0xFULL;
    child->kstack_top = child_frame_addr;

    struct interrupt_frame *child_frame = (struct interrupt_frame *)child_frame_addr;
    memset(child_frame, 0, sizeof(struct interrupt_frame));

    child_frame->rax = 0;
    child_frame->rbx = parent_frame->rbx;
    child_frame->rcx = 0;
    child_frame->rdx = parent_frame->rdx;
    child_frame->rsi = parent_frame->rsi;
    child_frame->rdi = parent_frame->rdi;
    child_frame->rbp = parent_frame->rbp;
    child_frame->r8  = parent_frame->r8;
    child_frame->r9  = parent_frame->r9;
    child_frame->r10 = parent_frame->r10;
    child_frame->r11 = 0;
    child_frame->r12 = parent_frame->r12;
    child_frame->r13 = parent_frame->r13;
    child_frame->r14 = parent_frame->r14;
    child_frame->r15 = parent_frame->r15;

    child_frame->error_code = 0;
    child_frame->vector = 128;
    child_frame->rip = parent_frame->rcx;
    child_frame->cs = 0x2B;
    child_frame->rflags = ((parent_frame->r11 & 0x3FFFFULL) & ~0x100ULL) | 0x202ULL;
    child_frame->rsp = parent_frame->user_rsp;
    child_frame->ss = 0x23;

    child->user_rip = child_frame->rip;
    child->user_rsp = parent->user_rsp;

    if (child->cr3 != (u64)0x1000) {
        u64 guard_phys = (u64)pmm_alloc_page();
        if (guard_phys) {
            { extern u64 kcr3_enter(void); extern void kcr3_exit(u64); u64 o = kcr3_enter(); memset((void*)guard_phys, 0, 4096); kcr3_exit(o); }
            paging_map_for_process((u64*)child->cr3, guard_phys, 0x0000004000000000ULL, PAGE_PRESENT | PAGE_USER | PAGE_NX);
        }
    }

    sync_to(slot);
    ws_enqueue_ready(sched_state, slot);
    hf_put(WS_H_PROC_COUNT_C, hf(WS_H_PROC_COUNT_C) + 1);

    sched_irq_restore(irq_flags);
    return child->pid;
}

u32 sched_wake_one(void *channel) {
    if (!sched_initialized) return 0;
    __asm__ volatile ("cli");
    sync_all_to();
    u32 woke = ws_wake_channel(sched_state, (u64)channel, 1);
    if (woke != 0) {
        sync_all_from();
        sched_need_resched = 1;
    }
    __asm__ volatile ("sti");
    return woke;
}


int sched_create_thread(u64 flags, u64 child_stack, u64 parent_tidptr, u64 child_tidptr, u64 tls, u64 parent_rip, void* parent_frame_ptr) {
    if (!sched_initialized) return -1;

    sched_irqflags_t irq_flags = sched_irq_save();

    process_t *parent = current;
    if (!parent) {
        sched_irq_restore(irq_flags);
        return -1;
    }

    u32 slot = ws_slot_alloc(sched_state);
    if (slot == WS_NONE_C) {
        sched_irq_restore(irq_flags);
        return -1;
    }
    process_t* child = &processes[slot];
    memset(child, 0, sizeof(process_t));

    child->pid = alloc_pid();
    child->ppid = parent->pid;
    strncpy(child->name, parent->name, 27);
    child->name[27] = '\0';
    strcpy(child->chroot_path, parent->chroot_path);
    child->state = PROC_READY;
    child->static_prio = parent->static_prio;
    child->vruntime = parent->vruntime;
    child->ticks_left = TIME_SLICE_MS / (1000 / PIT_TARGET_HZ);

    int clone_vm = (flags & 0x00000100);
    int clone_files = (flags & 0x00000400);
    int clone_settls = (flags & 0x00080000);
    int clone_child_cleartid = (flags & 0x00200000);
    int clone_parent_settid = (flags & 0x00100000);
    int clone_child_settid = (flags & 0x01000000);

    if (clone_vm) {
        child->cr3 = parent->cr3;
        cr3_ref_inc(child->cr3);
    } else {
        u64* cas = copy_address_space((u64*)parent->cr3);
        if (!cas) {
            child->state = PROC_UNUSED;
            sync_to(slot);
            sched_irq_restore(irq_flags);
            return -1;
        }
        child->cr3 = (u64)cas;
        cr3_ref_inc(child->cr3);
    }

    child->heap_start = parent->heap_start;
    child->heap_end = parent->heap_end;
    child->mmap_end = parent->mmap_end;
    child->user_rip = parent_rip;
    child->user_rsp = child_stack ? child_stack : parent->user_rsp;

    for (int i = 0; i < MAX_FDS; i++) {
        child->fds[i] = parent->fds[i];
        if (!child->fds[i].used) continue;
        if ((child->fds[i].type == FD_TYPE_FILE || child->fds[i].type == FD_TYPE_DRM) &&
            child->fds[i].data.vnode) {
            child->fds[i].data.vnode->refcount++;
        } else if (child->fds[i].type == FD_TYPE_KCHAN && child->fds[i].data.vnode) {
            typedef struct { int refcount; } kchan_ref_t;
            ((kchan_ref_t *)child->fds[i].data.vnode)->refcount++;
        } else if (child->fds[i].type == 6 || child->fds[i].type == 7) {
            kpipe_fd_ref(&child->fds[i]);
        } else if (child->fds[i].type == 9 && child->fds[i].data.vnode) {
            extern void eventfd_fork_ref(vfs_node_t* obj);
            eventfd_fork_ref(child->fds[i].data.vnode);
        } else if (child->fds[i].type == 10 && child->fds[i].data.vnode) {
            extern void timerfd_fork_ref(vfs_node_t* obj);
            timerfd_fork_ref(child->fds[i].data.vnode);
        } else if (child->fds[i].type == FD_TYPE_UNIX && child->fds[i].data.unix_sock) {
            ((unix_socket_t *)child->fds[i].data.unix_sock)->refs++;
        } else if (child->fds[i].type == 8 && child->fds[i].data.vnode) {
            extern void epoll_fork_ref(vfs_node_t* obj);
            epoll_fork_ref(child->fds[i].data.vnode);
        } else if (child->fds[i].type == FD_TYPE_PTYM || child->fds[i].type == FD_TYPE_PTYS) {
            extern void pty_ref_inc(fd_entry_t* e);
            pty_ref_inc(&child->fds[i]);
        }
    }
    (void)clone_files;

    memcpy(child->fpu_context, parent->fpu_context, FPU_STATE_SIZE);

    child->fs_base = parent->fs_base;
    child->uid = parent->uid; child->gid = parent->gid;
    child->euid = parent->euid; child->egid = parent->egid; strncpy(child->exe_path, parent->exe_path, 255); child->exe_path[255] = 0;
    child->suid = parent->suid; child->sgid = parent->sgid;
    child->no_new_privs = parent->no_new_privs;
    child->rlim_nofile_cur = parent->rlim_nofile_cur;
    if (clone_settls) {
        child->fs_base = tls;
    }

    if (clone_parent_settid && parent_tidptr) {
        u64 pa = paging_virt_to_phys_for((u64*)parent->cr3, parent_tidptr);
        if (pa) { u64 old = kcr3_enter(); *(int*)pa = (int)child->pid; kcr3_exit(old); }
    }
    if (clone_child_settid && child_tidptr) {
        u64 ca = paging_virt_to_phys_for((u64*)child->cr3, child_tidptr);
        if (ca) { u64 old = kcr3_enter(); *(int*)ca = (int)child->pid; kcr3_exit(old); }
    }
    if (clone_child_cleartid) {
        child->clear_child_tid = (int*)child_tidptr;
    }

    child->kstack = sched_kstack_alloc();
    if (!child->kstack) {
        if (child->cr3 != (u64)0x1000) sched_cr3_drop(child->cr3);
        child->state = PROC_UNUSED;
        sync_to(slot);
        sched_irq_restore(irq_flags);
        return -1;
    }

    u64 stack_top = child->kstack + KERNEL_STACK_SIZE;
    child->kstack_top = stack_top - sizeof(struct interrupt_frame);

    struct interrupt_frame *frame = (struct interrupt_frame *)child->kstack_top;
    memset(frame, 0, sizeof(*frame));
    if (parent_frame_ptr) {
        /* parent_frame_ptr is the syscall frame (sys_clone/sys_clone3).
         * Its register order differs from interrupt_frame, so copy field
         * by field instead of memcpy'ing the whole struct. */
        syscall_frame_t *sf = (syscall_frame_t *)parent_frame_ptr;
        frame->rbx = sf->rbx;
        frame->rdx = sf->rdx;
        frame->rsi = sf->rsi;
        frame->rdi = sf->rdi;
        frame->rbp = sf->rbp;
        frame->r8 = sf->r8;
        frame->r9 = sf->r9;
        frame->r10 = sf->r10;
        frame->r12 = sf->r12;
        frame->r13 = sf->r13;
        frame->r14 = sf->r14;
        frame->r15 = sf->r15;
        frame->rflags = ((sf->r11 & 0x3FFFFULL) & ~0x100ULL) | 0x202ULL;
    } else {
        frame->rflags = 0x202ULL;
    }
    frame->error_code = 0;
    frame->vector = 128;
    frame->rip = parent_rip;
    frame->cs = 0x2B;
    frame->rsp = child->user_rsp;
    frame->ss = 0x23;
    frame->rax = 0;
    frame->rcx = 0;
    frame->r11 = 0;

    sync_to(slot);
    ws_enqueue_ready(sched_state, slot);
    hf_put(WS_H_PROC_COUNT_C, hf(WS_H_PROC_COUNT_C) + 1);

    sched_irq_restore(irq_flags);

    /* CLONE_VFORK (posix_spawn): suspend the parent until the child execs
     * (its cr3 changes) or exits.  Without this the parent's cleanup -
     * e.g. munmap of the child's scratch stack - races the child's start.
     * The state check runs with interrupts off so an exec/exit between the
     * check and the block cannot be lost: the waker stores READY after the
     * block has set BLOCKED. */
    if (flags & 0x00004000) { /* CLONE_VFORK */
        u64 shared_cr3 = parent->cr3;
        __asm__ volatile ("cli");
        for (;;) {
            u8 st = (u8)sf(slot, WS_STATE_C);
            if (st == PROC_UNUSED || st == PROC_ZOMBIE) break;
            if (sf(slot, WS_CR3_C) != shared_cr3) break;
            sched_block_on((void*)shared_cr3);
            __asm__ volatile ("cli");
        }
        __asm__ volatile ("sti");
    }
    return child->pid;
}

/* Publish the current task's state so a CLONE_VFORK parent can observe an
 * exec immediately, and wake a parent blocked on the old address space. */
void sched_vfork_done(u64 old_cr3) {
    if (!sched_initialized || !current) return;
    sync_to(cur_slot());
    sched_wakeup((void*)old_cr3);
}

void sched_wake_irq(int irq) {
    if (!sched_initialized) return;
    if (irq < 0 || irq >= 16) return;
    sync_all_to();
    u32 woke = ws_wake_irq(sched_state, (u32)irq);
    if (woke != 0) {
        sync_all_from();
        sched_need_resched = 1;
    }
}


const char* sched_get_chroot(void) {
    if (!current) return "/";
    if (current->chroot_path[0] == '\0') return "/";
    return current->chroot_path;
}

int sched_signal_current(int sig) {
    /* IRQ context: only stash + request reschedule. The actual
     * ws_signal_fg slot sync must run in process context. */
    fg_sig_deferred = sig;
    sched_need_resched = 1;
    return 0;
}

void sched_set_fg_pgid(u32 pgid) { hf_put(WS_H_FG_PGID_C, pgid); }
u32 sched_get_fg_pgid(void) { return (u32)hf(WS_H_FG_PGID_C); }

int sched_signal_fg(int sig) {
    sync_all_to();
    u32 pgid = (u32)hf(WS_H_TERMINAL_PGID_C);
    u32 sent = ws_signal_fg(sched_state, pgid, (u32)sig);
    print("[sig] fg sig="); printnum((u64)(u32)sig);
    print(" pgid="); printnum(pgid);
    print(" sent="); printnum(sent); print("\n");
    if (sent != 0) {
        sync_all_from();
        sched_need_resched = (int)hf(WS_H_NEED_RESCHED_C);
        for (int i = 0; i < MAX_PROCESSES; i++) {
            if (processes[i].pgid == (int)pgid && processes[i].pid != 0) {
                print("[sig] post pid="); printnum(processes[i].pid);
                print(" pending="); printnum((u64)(u32)processes[i].pending_signal);
                print(" state="); printnum(processes[i].state);
                print(" disp2="); printnum(processes[i].sig_disp[2]);
                print(" mask="); printhex(processes[i].sig_mask); print("\n");
            }
        }
    }
    return 0;
}


void sched_set_terminal_pgid(u32 pgid) {
    hf_put(WS_H_TERMINAL_PGID_C, pgid);
}

u32 sched_get_terminal_pgid(void) {
    return (u32)hf(WS_H_TERMINAL_PGID_C);
}

void sched_set_process_pgid(int pid, u32 pgid) {
    __asm__ volatile ("cli");
    sync_all_to();
    u32 slot = ws_find_pid(sched_state, (u32)pid, 0);
    if (slot != WS_NONE_C) {
        sf_put(slot, WS_TERMINAL_PGID_C, pgid);
        sync_from(slot);
    }
    __asm__ volatile ("sti");
}


u64 sched_current_cr3(void){ process_t* p = sched_current(); return p ? p->cr3 : 0; }
