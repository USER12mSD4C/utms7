#ifndef SCHED_H
#define SCHED_H

#include "../include/types.h"
#include "vfs.h"

#define PROC_UNUSED     0
/* XSAVE area for x87|SSE|AVX is 832 bytes; round up and keep 64-byte
 * alignment required by XSAVE/XRSTOR. */
#define FPU_STATE_SIZE  1024

#define PROC_READY      1
#define PROC_RUNNING    2
#define PROC_SLEEPING   3
#define PROC_BLOCKED    4
#define PROC_ZOMBIE     5

#define FD_TYPE_FILE  0
#define FD_TYPE_DRM   1
#define FD_TYPE_TCP   2
#define FD_TYPE_UNIX  3
#define FD_TYPE_KCHAN 4
#define FD_TYPE_PTYM  12
#define FD_TYPE_PTYS  13
#define FD_TYPE_INOTIFY 14
#define FD_TYPE_DMABUF 15

#define TIME_SLICE_MS   10
#define MAX_PROCESSES       64
/* Must cover the deepest kernel call chain: zram reclaim calls
 * zram_compress_page (4 KB temp) -> lz4_compress (16 KB hash table).
 * 16 KB overflowed and silently corrupted the heap. */
#define KERNEL_STACK_SIZE   32768
/* Per-process file descriptor table size. Real Linux programs (Xorg's
 * dynamic loader alone keeps one fd per library open) need far more than
 * the 29 usable slots a 32-entry table provides. */
#define MAX_FDS             256
/* Base of the per-process mmap region. brk/heap lives in the low region
 * (starting at the loaded image end); mmap allocations grow up from here
 * so the two allocators can never hand out the same address range. */
#define MMAP_BASE           0x100000000ULL

typedef struct {
    int used;
    int type;
    union {
        vfs_node_t* vnode;
        void* unix_sock;
    } data;
    u64 pos;
    int flags;
} fd_entry_t;

typedef struct process {
    u32 pid;
    u32 ppid;
    char name[32];
    u8 state;
    u64 kstack;
    u64 kstack_top;
    u64 cr3;
    u32 ticks_left;
    u32 sleep_until;
    /* Wand scheduler policy inputs (C-owned; never passed to Wand as a struct). */
    u64 vruntime;
    u32 wait_ticks;
    u32 static_prio;
    int exit_code;
    struct process* waiting_for;
    struct process* next;
    u64 heap_start;
    u64 heap_end;
    u64 mmap_end;
    fd_entry_t fds[MAX_FDS];
    u64 user_rip;
    u64 user_rsp;
    u32 irq_mask;
    u32 irq_pending;
    u32 pgid;
    u8 sig_disp[32];
    int pending_signal;
    u32 terminal_pgid;
    char chroot_path[256];
    u8 fpu_context[FPU_STATE_SIZE] __attribute__((aligned(64)));
    u64 fs_base;
    u64 gs_base;
    int* clear_child_tid;
    /* Linux compatibility state for glibc */
    u64 robust_list;          /* set_robust_list pointer */
    u64 sig_handlers[64];     /* rt_sigaction handlers (0 = default) */
    u64 sig_mask;             /* rt_sigprocmask current mask */
    u64 sig_restorer;         /* sa_restorer from rt_sigaction */
    u64 sig_frame;            /* saved trap frame while a handler runs */
    u64 sig_oldmask;          /* mask to restore in rt_sigreturn */
    u64 sigaltstack_sp;
    u64 sigaltstack_size;
    u32 sigaltstack_flags;
    u64 sig_flags[64];   /* rt_sigaction sa_flags per signal (SA_RESTART et al) */
    u64 futex_deadline_ms; /* nonzero while blocked in FUTEX_WAIT with timeout */
    /* Credential/limit model: real stored values, single-privilege
     * enforcement (any id accepted; see sys_setuid_gid). 0 = unset
     * for rlim_nofile_cur (treated as 1048576). Not synced to Wand
     * slots - C-side only, copied explicitly at fork/clone. */
    u32 uid; u32 gid; u32 euid; u32 egid;
    u32 no_new_privs;
    u64 rlim_nofile_cur;
    u32 suid; u32 sgid;
    /* Full exec path for /proc/<pid>/exe (CPython getpath needs a
     * real resolvable path). C-side only, like the creds above. */
    char exe_path[256];
} process_t;

struct interrupt_frame {
    u64 rax;
    u64 rbx;
    u64 rcx;
    u64 rdx;
    u64 rsi;
    u64 rdi;
    u64 rbp;
    u64 r8;
    u64 r9;
    u64 r10;
    u64 r11;
    u64 r12;
    u64 r13;
    u64 r14;
    u64 r15;
    u64 vector;
    u64 error_code;
    u64 rip;
    u64 cs;
    u64 rflags;
    u64 rsp;
    u64 ss;
};

void sched_set_fg_pgid(u32 pgid);
u32 sched_get_fg_pgid(void);
int sched_signal_fg(int sig);
int sched_init(void);
int sched_create_kthread(const char* name, void (*entry)(void*), void* arg);
int sched_create_process(const char* name, u8* elf_data, u32 elf_size);
int spawn_userspace_init(void);
int sched_start(void);
void sched_yield(void);
void sched_sleep(u32 ms);
u64 sched_uptime_ms(void);
u64 sched_realtime_ms(void);
void sched_exit(int code);
int sched_waitpid(int pid, int* status, int options);
int sched_kill(int pid);
int sched_kill_signal(int pid, int sig);
u32 sched_get_pid(void);
u32 sched_get_ppid(void);
process_t* sched_current(void);
int sched_get_processes(process_t** buf, int max);
void sched_tick(void);
u32 get_ticks(void);
u64 get_microseconds(void);
u32 get_seconds(void);
int sched_clone(u64 user_rip, u64 user_rsp);
extern volatile int sched_need_resched;
u64 sched_do_switch(struct interrupt_frame* frame);
void sched_block_on(void* channel);
u32 sched_wakeup(void* channel);
void sched_wakeup_irq(void* channel);
typedef unsigned long sched_irqflags_t_pub;
sched_irqflags_t_pub sched_irq_save_any(void);
void sched_irq_restore_any(sched_irqflags_t_pub flags);
int sched_fork(void* frame);
void sched_wake_irq(int irq);
int sched_clone(u64 user_rip, u64 user_rsp);
int sched_create_thread(u64 flags, u64 child_stack, u64 parent_tidptr, u64 child_tidptr, u64 tls, u64 parent_rip, void* parent_frame);
extern volatile int sched_need_resched;
u64 sched_do_switch(struct interrupt_frame* frame);
void sched_block_on(void* channel);
u32 sched_wakeup(void* channel);
u32 sched_wake_one(void* channel);
u32 sched_wake_n(void* channel, u32 n);
int sched_fork(void* frame);
int sched_signal_current(int sig);
void sched_set_terminal_pgid(u32 pgid);
u32 sched_get_terminal_pgid(void);
void sched_set_process_pgid(int pid, u32 pgid);
int sched_set_priority(int pid, u32 prio);
void sched_irq_register(int irq);
int sched_irq_pending(int irq);
void sched_irq_ack(int irq);
process_t* sched_find_by_pid(u32 pid);
u64 sched_current_cr3(void);
int sched_cr3_release(u64 cr3);
void sched_cr3_hold(u64 cr3);
void sched_cr3_drop(u64 cr3);
void sched_vfork_done(u64 old_cr3);
#endif
