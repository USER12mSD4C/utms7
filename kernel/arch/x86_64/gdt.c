// kernel/gdt.c
#include "gdt.h"
#include "../../../include/string.h"
#include "../../../include/io.h"

struct tss {
    u32 reserved0;
    u64 rsp0;
    u64 rsp1;
    u64 rsp2;
    u64 reserved1;
    u64 ist[7];
    u64 reserved2;
    u16 reserved3;
    u16 iomap_base;
} __attribute__((packed));

#define GDT_SIZE 8
static u64 gdt[GDT_SIZE] __attribute__((aligned(16)));
static struct tss kernel_tss;
static u8 double_fault_stack[8192] __attribute__((aligned(16)));

u64 kernel_stack_temp = 0;
u64 user_stack_temp = 0;

extern void gdt_flush(u64 gdt_ptr, u64 gdt_size);

void tss_set_rsp0(u64 rsp) {
    kernel_tss.rsp0 = rsp;
    kernel_stack_temp = rsp;
}

int gdt_init(void) {
    memset(gdt, 0, sizeof(gdt));
    memset(&kernel_tss, 0, sizeof(kernel_tss));
    kernel_tss.iomap_base = sizeof(kernel_tss);
    kernel_tss.ist[0] = (u64)double_fault_stack + sizeof(double_fault_stack);

    gdt[0] = 0;

    gdt[1] = 0x00af9a000000ffffULL;

    gdt[2] = 0x00cf92000000ffffULL;

    gdt[3] = 0;

    gdt[4] = 0x00aff2000000ffffULL;

    gdt[5] = 0x00affa000000ffffULL;

    u64 base = (u64)&kernel_tss;
    u64 limit = sizeof(kernel_tss) - 1;
    gdt[6] = (limit & 0xFFFF)
           | ((base & 0xFFFF) << 16)
           | (((base >> 16) & 0xFF) << 32)
           | (0x89ULL << 40)
           | (((limit >> 16) & 0x0FULL) << 48)
           | (((base >> 24) & 0xFFULL) << 56);
    gdt[7] = (base >> 32);

    gdt_flush((u64)gdt, sizeof(gdt));

    u64 cr0, cr4;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~(1ULL << 2);
    cr0 |= (1ULL << 1);
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0));

    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1ULL << 9);
    cr4 |= (1ULL << 10);
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4));

    /* Enable XSAVE (and AVX when the CPU has it) so userspace may use
     * VEX-encoded instructions.  XCR0 is limited to x87|SSE|AVX so the
     * XSAVE area stays small enough for the fixed context buffers. */
    {
        u32 eax = 1, ebx, ecx, edx;
        __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
        if (ecx & (1u << 26)) { /* XSAVE */
            u64 c4;
            __asm__ volatile("mov %%cr4, %0" : "=r"(c4));
            c4 |= (1ULL << 18); /* OSXSAVE */
            __asm__ volatile("mov %0, %%cr4" : : "r"(c4));
            u32 lo = 0x3;
            if (ecx & (1u << 28)) lo |= 0x4; /* AVX */
            u32 hi = 0;
            __asm__ volatile("xsetbv" : : "c"(0), "a"(lo), "d"(hi));
        }
    }

    return 0;
}

void tss_init(void) {
    __asm__ volatile ("mov $0x30, %%ax; ltr %%ax" : : : "ax");
}
