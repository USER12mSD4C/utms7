//kernel/idt.c
#include "idt.h"
#include "../../../include/io.h"
#include "../../../include/string.h"
#include "../../core/panic.h"
#include "gdt.h"
#include "../../core/sched.h"
#include "../../drivers/gpu/drm.h"
#include "../../core/memory.h"
#include "paging.h"
extern process_t* sched_current(void);

#define IDT_ENTRIES 256
#define IDT_INTERRUPT_GATE 0x8E
#define IDT_TRAP_GATE 0x8F

struct idt_entry {
    u16 offset_low;
    u16 selector;
    u8  ist;
    u8  flags;
    u16 offset_mid;
    u32 offset_high;
    u32 reserved;
} __attribute__((packed));

struct idt_ptr {
    u16 limit;
    u64 base;
} __attribute__((packed));

static struct idt_entry idt[IDT_ENTRIES] __attribute__((aligned(16)));
static struct idt_ptr idtp;
irq_handler_t irq_handlers[16];

extern void isr_wrapper0(void);   extern void isr_wrapper1(void);
extern void isr_wrapper2(void);   extern void isr_wrapper3(void);
extern void isr_wrapper4(void);   extern void isr_wrapper5(void);
extern void isr_wrapper6(void);   extern void isr_wrapper7(void);
extern void isr_wrapper8(void);   extern void isr_wrapper9(void);
extern void isr_wrapper10(void);  extern void isr_wrapper11(void);
extern void isr_wrapper12(void);  extern void isr_wrapper13(void);
extern void isr_wrapper14(void);  extern void isr_wrapper15(void);
extern void isr_wrapper16(void);  extern void isr_wrapper17(void);
extern void isr_wrapper18(void);  extern void isr_wrapper19(void);
extern void isr_wrapper20(void);  extern void isr_wrapper21(void);
extern void isr_wrapper22(void);  extern void isr_wrapper23(void);
extern void isr_wrapper24(void);  extern void isr_wrapper25(void);
extern void isr_wrapper26(void);  extern void isr_wrapper27(void);
extern void isr_wrapper28(void);  extern void isr_wrapper29(void);
extern void isr_wrapper30(void);  extern void isr_wrapper31(void);

extern void irq0(void);   extern void irq1(void);
extern void irq2(void);   extern void irq3(void);
extern void irq4(void);   extern void irq5(void);
extern void irq6(void);   extern void irq7(void);
extern void irq8(void);   extern void irq9(void);
extern void irq10(void);  extern void irq11(void);
extern void irq12(void);  extern void irq13(void);
extern void irq14(void);  extern void irq15(void);

// Добавляем обработчик переключения контекста
extern void isr_wrapper_128(void);

void idt_set_gate(u8 num, u64 base, u16 selector, u8 flags) {
    if (num >= IDT_ENTRIES) return;
    idt[num].offset_low  = base & 0xFFFF;
    idt[num].offset_mid  = (base >> 16) & 0xFFFF;
    idt[num].offset_high = (base >> 32) & 0xFFFFFFFF;
    idt[num].selector    = selector;
    idt[num].ist         = 0;
    idt[num].flags       = flags;
    idt[num].reserved    = 0;
}

static int idt_verify(void) {
    struct idt_ptr verify;
    __asm__ volatile ("sidt %0" : "=m"(verify));
    return (verify.limit == idtp.limit && verify.base == idtp.base) ? 0 : -1;
}

void idt_register_irq(int irq, irq_handler_t handler) {
    if (irq >= 0 && irq < 16) irq_handlers[irq] = handler;
}

void irq_remap(void) {
    outb(0x20, 0x11); outb(0xA0, 0x11);
    outb(0x21, 0x20); outb(0xA1, 0x28);
    outb(0x21, 0x04); outb(0xA1, 0x02);
    outb(0x21, 0x01); outb(0xA1, 0x01);
}

void irq_unmask(int irq) {
    u16 port = (irq < 8) ? 0x21 : 0xA1;
    u8  value = inb(port) & ~(1 << (irq & 7));
    outb(port, value);
    if (irq >= 8) {
        outb(0x21, inb(0x21) & ~0x04);
    }
}

void irq_mask(int irq) {
    u16 port = (irq < 8) ? 0x21 : 0xA1;
    u8  value = inb(port) | (1 << (irq & 7));
    outb(port, value);
}

static char last_fault_buf[1024];
static int last_fault_len = 0;
int last_fault_get(char *out, int max) {
    if (!out || max <= 0) return 0;
    int n = last_fault_len;
    if (n >= max) n = max - 1;
    for (int i = 0; i < n; i++) out[i] = last_fault_buf[i];
    out[n] = 0;
    return n;
}
u64* g_fault_regs = 0;
static void last_fault_append(const char *s) {
    while (*s && last_fault_len < (int)sizeof(last_fault_buf) - 1) last_fault_buf[last_fault_len++] = *s++;
    last_fault_buf[last_fault_len] = 0;
}
static void last_fault_hex(u64 v) {
    char tmp[20]; int n = 0;
    for (int i = 15; i >= 0; i--) { u8 d = (v >> (i*4)) & 0xF; tmp[n++] = d < 10 ? '0'+d : 'a'+d-10; }
    tmp[n] = 0; last_fault_append("0x"); last_fault_append(tmp);
}
static void last_fault_num(long v) {
    char tmp[24]; int i=0; int neg=v<0; unsigned long uv=neg?(unsigned long)-v:(unsigned long)v;
    if (uv==0) tmp[i++]='0'; else while(uv){ tmp[i++]= '0'+(uv%10); uv/=10; }
    if (neg) tmp[i++]='-';
    for(int j=i-1;j>=0;j--){ char c[2]={tmp[j],0}; last_fault_append(c); }
}

volatile int fault_printing = 0;
extern void serial_putc_raw(char c);
static void fprint(const char* s) { while (*s) serial_putc_raw(*s++); }
static void fprintnum(long v) {
    char tmp[24]; int i = 0; int neg = v < 0; unsigned long uv = neg ? (unsigned long)-v : (unsigned long)v;
    if (uv == 0) tmp[i++] = '0'; else while (uv) { tmp[i++] = '0' + uv % 10; uv /= 10; }
    if (neg) tmp[i++] = '-';
    while (i--) serial_putc_raw(tmp[i]);
}
static void fprinthex(u64 v) {
    serial_putc_raw('0'); serial_putc_raw('x');
    for (int i = 15; i >= 0; i--) { u8 d = (u8)((v >> (i * 4)) & 0xF); serial_putc_raw(d < 10 ? (char)('0' + d) : (char)('a' + d - 10)); }
}

void exception_handler_c(int error_code, int num, u64 cr2, u64 rip, u64 cs, u64 rsp) {
    __asm__ volatile ("cli");

    if (num == 14 && (cs & 3) == 3) {
        extern int paging_zram_fault(u64* pml4, u64 fault_addr);
        process_t* cp = sched_current();
        if (cp && cp->cr3) {
            if (paging_zram_fault((u64*)cp->cr3, cr2) == 0) return;
            extern int mmap_demand_fault(u64* pml4, u64 fault_addr, int error_code);
            if (mmap_demand_fault((u64*)cp->cr3, cr2, error_code) == 0) return;
        }
    }

    /* Re-entry guard: a fault inside fault printing must never
     * recurse through the console again (that was the infinite
     * 'K' flood: fault -> handler print -> VGA write fault -> ...).
     * Halt instead; sched_do_switch clears the flag on every switch. */
    if (fault_printing) { for (;;) { __asm__ volatile("hlt"); } }
    fault_printing = 1;
    last_fault_len = 0; last_fault_buf[0] = 0;
    process_t* _cp = sched_current();
    last_fault_append("FAULT pid="); last_fault_num(_cp?_cp->pid:-1);
    last_fault_append(" name="); last_fault_append((_cp&&_cp->name[0])?_cp->name:"?");
    last_fault_append(" vec="); last_fault_num(num);
    last_fault_append(" err="); last_fault_hex((u64)error_code);
    last_fault_append(" cr2="); last_fault_hex(cr2);
    last_fault_append(" rip="); last_fault_hex(rip);
    last_fault_append(" rsp="); last_fault_hex(rsp);
    last_fault_append(" cs="); last_fault_hex(cs);
    if (_cp) { last_fault_append(" fs="); last_fault_hex(_cp->fs_base); last_fault_append(" gs="); last_fault_hex(_cp->gs_base); }
    last_fault_append("\n");

    if ((cs & 3) == 0 || sched_get_pid() <= 1) {
        process_t* kcp=sched_current();
        if (kcp && kcp->user_rsp && (cs & 3) == 0 && (num == 6 || num == 13 || num == 14)) {
            u64 cr2v = cr2;
            int user_cr2 = (num == 14) ? (cr2v < 0x0000800000000000ULL) : 1;
            if (!(num == 14 && !user_cr2)) {
            fprint("KUSER FAULT pid="); fprintnum(kcp->pid); fprint(" name="); fprint(kcp->name);
            fprint(" v="); fprintnum(num); fprint(" err="); fprinthex((u64)error_code);
            fprint(" cr2="); fprinthex(cr2); fprint(" rip="); fprinthex(rip); fprint(" rsp="); fprinthex(rsp);
            fprint(" cr3="); u64 _cr3; __asm__ volatile("mov %%cr3,%0":"=r"(_cr3)); fprinthex(_cr3);
            fprint("\n");
            last_fault_append("KUSER\n");
            sched_exit(128 + (num==14?11: (num==13?11:4)));
            return;
            }
        }
        fprint("FAULT v="); fprintnum(num);
        fprint(" err="); fprinthex((u64)error_code);
        fprint(" cr2="); fprinthex(cr2);
        fprint(" rip="); fprinthex(rip);
        fprint(" rsp="); fprinthex(rsp);
        fprint(" cs="); fprinthex(cs);
        fprint("\n");
        panic_exception(num, (u64)error_code, cr2, rip, cs, rsp);
        return;
    }

    print_setcolor(0x4F, 0);

    print("USER FAULT: pid=");
    printnum(sched_get_pid());
    if(_cp){ print(" name="); print(_cp->name); }
    print(" vector=");
    printnum(num);
    print(" err=");
    printhex((u64)error_code);
    print(" cr2=");
    printhex(cr2);
    print(" rip=");
    printhex(rip);
    print(" rsp=");
    printhex(rsp);
    print("\n");
    /* dump saved regs from stack: isr pushes error,num, then pushes r15..rax, then calls handler(error,num,cr2,rip,cs,rsp) */


    static u32 last_fault_pid = 0; static u64 last_fault_rip = 0; static int last_fault_count = 0;
    if ((cs&3)==3) {
        process_t* cp=sched_current();
        u32 fpid = cp ? cp->pid : 0;
        if (fpid == last_fault_pid && rip == last_fault_rip) {
            last_fault_count++;
            if (last_fault_count > 1) { sched_exit(-1); while(1) __asm__ volatile("cli;hlt"); }
        } else { last_fault_pid = fpid; last_fault_rip = rip; last_fault_count = 1; }
        u64 cr3; __asm__ volatile("mov %%cr3,%0":"=r"(cr3));
        print(" cr3="); printhex(cr3);
        if (cp) { print(" pcr3="); printhex(cp->cr3); print(" fs="); printhex(cp->fs_base); print(" gs="); printhex(cp->gs_base); }
        print("\n");
        if (g_fault_regs && ((cs&3)==3)) {
            static const char* const rn[15] = {"rax","rbx","rcx","rdx","rsi","rdi","rbp","r8","r9","r10","r11","r12","r13","r14","r15"};
            print(" regs:");
            for (int ri=0; ri<15; ri++) { print(" "); print(rn[ri]); print("="); printhex(g_fault_regs[ri]); }
            print("\n");
        }
        if (cp && cp->fs_base >= 0x1000 && cp->fs_base < 0x0000800000000000ULL) {
            u32 mlo, mhi; __asm__ volatile("rdmsr" : "=a"(mlo), "=d"(mhi) : "c"(0xC0000100));
            u64 msr_fs = ((u64)mhi << 32) | mlo;
            u64* tls=(u64*)(cp->fs_base - 16);
            print(" fs_msr="); printhex(msr_fs); print("\n");
            print(" tls@fs-16:");
            for (int ti=0; ti<12; ti++) { print(" "); printhex(tls[ti]); }
            print("\n");
            print("\n");
        }
        u64 pcr3 = cp ? cp->cr3 : cr3;
        u64 old; __asm__ volatile("mov %%cr3,%0":"=r"(old));
        if (old != pcr3) __asm__ volatile("mov %0,%%cr3"::"r"(pcr3):"memory");
        /* Dump stack words around RSP and RIP for diagnosis */
        if (rsp >= 0x1000 && rsp < 0x0000800000000000ULL) {
            print(" stk@rsp-8:");
            u64* sm = (u64*)((rsp & ~7ULL) - 8*8);
            for (int si=0; si<8; si++) { print(" "); printhex(sm[si]); }
            print("\n stk@rsp:");
            u64* sp = (u64*)(rsp & ~7ULL);
            for (int si=0; si<32; si++) { print(" "); printhex(sp[si]); }
            print("\n");
        }
        if (rip >= 0x1000 && rip < 0x0000800000000000ULL && (rip < rsp-128 || rip > rsp+256)) {
            print(" stk@rip:");
            u64* rp = (u64*)(rip & ~7ULL);
            for (int si=-4; si<12; si++) { print(" "); printhex(rp[si]); }
            print("\n");
        }
        u64 va=rip; u64* pml4=(u64*)(pcr3&~0xFFFULL);
        u64 i4=(va>>39)&0x1FF,i3=(va>>30)&0x1FF,i2=(va>>21)&0x1FF,i1=(va>>12)&0x1FF;
        print(" pte=");
        if (pml4[i4]&1) {
            u64* pdpt=(u64*)(pml4[i4]&~0xFFFULL);
            if (pdpt[i3]&1) {
                u64* pd=(u64*)(pdpt[i3]&~0xFFFULL);
                if (pd[i2]&1 && !(pd[i2]&0x80)) { u64* pt=(u64*)(pd[i2]&~0xFFFULL); printhex(pt[i1]); }
                else printhex(pd[i2]);
            }
        }
        /* also dump PTEs for rsp and nearby */
        u64 vr=rsp, i4r=(vr>>39)&0x1FF,i3r=(vr>>30)&0x1FF,i2r=(vr>>21)&0x1FF,i1r=(vr>>12)&0x1FF;
        print(" pte_rsp=");
        if (pml4[i4r]&1){ u64* pdpt=(u64*)(pml4[i4r]&~0xFFFULL); if(pdpt[i3r]&1){ u64* pd=(u64*)(pdpt[i3r]&~0xFFFULL); if(pd[i2r]&1&&!(pd[i2r]&0x80)){u64* pt=(u64*)(pd[i2r]&~0xFFFULL); printhex(pt[i1r]);} else printhex(pd[i2r]); }}}
        print("\n ripb=");
        u8* rb=(u8*)rip; for(int i=0;i<16;i++){ printhex(rb[i]); print(" "); }
        print("\n");
        extern void syscall_dump_ring(void);
        syscall_dump_ring();
        /* cr3 restore omitted: exiting */
    }

static void irq0_handler_c(void) {}

static void irq1_handler_c(void) {}
static void irq2_handler_c(void) {}
static void irq3_handler_c(void) {}
static void irq4_handler_c(void) {}
static void irq5_handler_c(void) {}
static void irq6_handler_c(void) {}
static void irq7_handler_c(void) {}
static void irq8_handler_c(void) { inb(0x70); inb(0x71); }
static void irq9_handler_c(void) {}
static void irq10_handler_c(void) {}
static void irq11_handler_c(void) {}
static void irq12_handler_c(void) { inb(0x60); }
static void irq13_handler_c(void) {}
static void irq14_handler_c(void) {}
static void irq15_handler_c(void) {}

int idt_init(void) {
    idtp.limit = sizeof(idt) - 1;
    idtp.base  = (u64)idt;
    memset(idt, 0, sizeof(idt));
    memset(irq_handlers, 0, sizeof(irq_handlers));

    // Установка векторов исключений (0-31)
    idt_set_gate(0,  (u64)isr_wrapper0,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(1,  (u64)isr_wrapper1,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(2,  (u64)isr_wrapper2,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(3,  (u64)isr_wrapper3,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(4,  (u64)isr_wrapper4,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(5,  (u64)isr_wrapper5,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(6,  (u64)isr_wrapper6,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(7,  (u64)isr_wrapper7,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(8,  (u64)isr_wrapper8,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt[8].ist = 1;
    idt_set_gate(9,  (u64)isr_wrapper9,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(10, (u64)isr_wrapper10, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(11, (u64)isr_wrapper11, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(12, (u64)isr_wrapper12, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(13, (u64)isr_wrapper13, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(14, (u64)isr_wrapper14, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(15, (u64)isr_wrapper15, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(16, (u64)isr_wrapper16, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(17, (u64)isr_wrapper17, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(18, (u64)isr_wrapper18, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(19, (u64)isr_wrapper19, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(20, (u64)isr_wrapper20, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(21, (u64)isr_wrapper21, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(22, (u64)isr_wrapper22, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(23, (u64)isr_wrapper23, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(24, (u64)isr_wrapper24, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(25, (u64)isr_wrapper25, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(26, (u64)isr_wrapper26, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(27, (u64)isr_wrapper27, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(28, (u64)isr_wrapper28, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(29, (u64)isr_wrapper29, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(30, (u64)isr_wrapper30, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(31, (u64)isr_wrapper31, __KERNEL_CS, IDT_INTERRUPT_GATE);

    // Установка векторов IRQ (32-47)
    idt_set_gate(32, (u64)irq0,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(33, (u64)irq1,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(34, (u64)irq2,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(35, (u64)irq3,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(36, (u64)irq4,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(37, (u64)irq5,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(38, (u64)irq6,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(39, (u64)irq7,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(40, (u64)irq8,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(41, (u64)irq9,  __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(42, (u64)irq10, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(43, (u64)irq11, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(44, (u64)irq12, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(45, (u64)irq13, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(46, (u64)irq14, __KERNEL_CS, IDT_INTERRUPT_GATE);
    idt_set_gate(47, (u64)irq15, __KERNEL_CS, IDT_INTERRUPT_GATE);

    // Установка вектора для переключения контекста (0x80 = 128)
    idt_set_gate(0x80, (u64)isr_wrapper_128, __KERNEL_CS, IDT_INTERRUPT_GATE);

    __asm__ volatile ("lidt %0" : : "m"(idtp));
    if (idt_verify() != 0) return -1;

    irq_remap();
    for (int i = 0; i < 16; i++) irq_mask(i);

    idt_register_irq(0, irq0_handler_c);
    idt_register_irq(1, irq1_handler_c);
    idt_register_irq(2, irq2_handler_c);
    idt_register_irq(3, irq3_handler_c);
    idt_register_irq(4, irq4_handler_c);
    idt_register_irq(5, irq5_handler_c);
    idt_register_irq(6, irq6_handler_c);
    idt_register_irq(7, irq7_handler_c);
    idt_register_irq(8, irq8_handler_c);
    idt_register_irq(9, irq9_handler_c);
    idt_register_irq(10, irq10_handler_c);
    idt_register_irq(11, irq11_handler_c);
    idt_register_irq(12, irq12_handler_c);
    idt_register_irq(13, irq13_handler_c);
    idt_register_irq(14, irq14_handler_c);
    idt_register_irq(15, irq15_handler_c);

    irq_unmask(0); // таймер
    /*
     * IRQ1 is enabled by keyboard_init() once the real handler owns port 0x60.
     * Enabling it here lets early keystrokes and command ACKs be stolen.
     */

    return 0;
}

void idt_get_info(u16 *limit, u64 *base) {
    struct idt_ptr ptr;
    __asm__ volatile ("sidt %0" : "=m"(ptr));
    if (limit) *limit = ptr.limit;
    if (base)  *base  = ptr.base;
}
