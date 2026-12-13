#include "../kernel/drivers/gpu/drm.h"
#include "../kernel/core/memory.h"
#include "../kernel/drivers/storage/disk.h"
#include "../kernel/arch/x86_64/gdt.h"
#include "../kernel/arch/x86_64/idt.h"
#include "../kernel/core/syscall.h"
#include "../include/multiboot2.h"
#include "../include/string.h"
#include "../kernel/arch/x86_64/paging.h"
#include "../kernel/core/sched.h"
#include "../kernel/core/kmod.h"
#include "../kernel/drivers/pci/pci.h"
#include "../kernel/drivers/input/keyboard.h"
#include "../include/udisk.h"
#include "../kernel/drivers/usb/usb.h"
#include "../kernel/drivers/sound/sound.h"
#include "../kernel/drivers/input/mouse.h"
#include "../kernel/core/vfs.h"

extern u64 __bss_end;

extern int shell_init(void);
extern int shell_run(void);
extern int kinit_run_all(void);
extern int sched_start(void);
extern int sched_create_kthread(const char*, void(*)(void*), void*);

static const char* version = "0.2";

static void print_num(u32 n) {
    char buf[16];
    int i = 0;
    if (n == 0) { print_char('0'); return; }
    while (n > 0) { buf[i++] = '0' + (n % 10); n /= 10; }
    while (i-- > 0) print_char(buf[i]);
}

static void print_int(int n) {
    if (n < 0) {
        print_char('-');
        print_num((u32)(-n));
    } else {
        print_num((u32)n);
    }
}

static int mem_found = 0;
static int pmm_done = 0;
u64 g_mod_lo = 0, g_mod_hi = 0;

static void add_avail_region(u64 s, u64 e) {
    if (e <= s) return;
    /* Keep paging.c static page-table pool out of heap/PMM. */
    const u64 pt_lo = 0x1800000ULL;
    const u64 pt_hi = 0x1C00000ULL;
    if (s < pt_hi && e > pt_lo) {
        if (s < pt_lo) add_avail_region(s, pt_lo < e ? pt_lo : e);
        if (e > pt_hi) add_avail_region(pt_hi > s ? pt_hi : s, e);
        return;
    }

    if (!pmm_done && (e - s) >= 16 * 1024 * 1024) {
        u64 base = (s + 4095) & ~4095ULL;

        if (base < e) {
            u64 avail = e - base;
            /* The PMM serves all user pages, page tables and kernel
             * per-page allocations; the heap only serves block
             * allocations.  Give the PMM the majority of RAM so normal
             * workloads do not live in constant reclaim. */
            u64 psz = (avail / 4) * 3;

            /* Keep at least 256 MiB of the sub-1GiB range for the heap
             * (heap pointers are dereferenced on user CR3s whose
             * identity map ends at 1 GiB); PMM may extend to 4 GiB. */
            {
                const u64 heap_floor = 0x40000000ULL;
                const u64 heap_keep = 256 * 1024 * 1024ULL;
                u64 below1g = (e < heap_floor ? e : heap_floor);
                if (below1g > base + heap_keep) {
                    u64 maxpsz = (below1g - heap_keep) - base;
                    if (psz > maxpsz) psz = maxpsz;
                }
            }

            psz &= ~4095ULL;

            if (psz >= 4 * 1024 * 1024) {
                pmm_init_region(base, psz);
                pmm_done = 1;
                if (g_mod_hi > g_mod_lo) pmm_reserve_range(g_mod_lo, g_mod_hi - g_mod_lo);
                print("[mem] reserved modules "); printhex(g_mod_lo); print("-"); printhex(g_mod_hi); print("\n");

                print("[mem] PMM "); printhex(psz); print(" bytes at "); printhex(base); print("\n");
                s = base + psz;

                if (s >= e) return;
            }
        }
    }

    {
        const u64 heap_limit = 0x40000000ULL;
        u64 he = e < heap_limit ? e : heap_limit;
        if (he <= s) return;
        if (!mem_found) {
            memory_init(s, he - s);
            mem_found = 1;
        } else {
            memory_add_region(s, he - s);
        }
    }
}

static void init_memory_from_multiboot(u64 mb_info_addr) {
    multiboot2_info_header_t* header = (multiboot2_info_header_t*)mb_info_addr;
    multiboot2_tag_t* tag = (multiboot2_tag_t*)(header + 1);
    u64 kend = (u64)&__bss_end;
    u64 mod_lo = 0;
    u64 mod_hi = 0;
    while (tag->type != MULTIBOOT2_TAG_END) {
        if (tag->type == 3) {
            u64 ms = *(u32*)((u8*)tag + 8);
            u64 me = *(u32*)((u8*)tag + 12);
            if (mod_lo == 0 || ms < mod_lo) mod_lo = ms;
            if (me > mod_hi) mod_hi = me;
        }
        tag = (multiboot2_tag_t*)((u8*)tag + ((tag->size + 7) & ~7));
    }

    /* RAM up to 4 GiB is usable by the PMM (kernel identity map is
     * extended to 4 GiB in paging_init); the heap still adds only
     * sub-1GiB ranges (see add_avail_region). Above-4GiB regions are
     * handled in a later pass. */
    const u64 low_limit = 0x100000000ULL;
    mem_found = 0;
    pmm_done = 0;
    g_mod_lo = mod_lo; g_mod_hi = mod_hi;

    tag = (multiboot2_tag_t*)(header + 1);
    while (tag->type != MULTIBOOT2_TAG_END) {
        if (tag->type == MULTIBOOT2_TAG_MMAP) {
            multiboot2_tag_mmap_t* mmap_tag = (multiboot2_tag_mmap_t*)tag;
            multiboot2_mmap_entry_t* entry = (multiboot2_mmap_entry_t*)(mmap_tag + 1);
            u32 entry_count = (mmap_tag->size - sizeof(multiboot2_tag_mmap_t)) / mmap_tag->entry_size;
            for (u32 i = 0; i < entry_count; i++) {
                if (entry->type == MULTIBOOT2_MEMORY_AVAILABLE) {
                    u64 s = entry->base_addr;
                    u64 e = entry->base_addr + entry->length;
                    if (e > low_limit) e = low_limit;
                    if (s < kend) s = kend;
                    if (e > s && mod_hi > mod_lo) {
                        u64 p1e = (e < mod_lo) ? e : mod_lo;
                        if (p1e > s) add_avail_region(s, p1e);
                        u64 p2s = (s > mod_hi) ? s : mod_hi;
                        if (e > p2s) add_avail_region(p2s, e);
                    } else if (e > s) {
                        add_avail_region(s, e);
                    }
                }
                entry = (multiboot2_mmap_entry_t*)((u8*)entry + mmap_tag->entry_size);
            }
        }
        tag = (multiboot2_tag_t*)((u8*)tag + ((tag->size + 7) & ~7));
    }
    if (!mem_found) {
        print("[memory:FAIL] no available memory\n");
        while(1) __asm__ volatile("hlt");
    }
    g_mod_lo = mod_lo; g_mod_hi = mod_hi;
    if (mod_hi > mod_lo) pmm_reserve_range(mod_lo, mod_hi - mod_lo);
}

static int automount_first_ufs(void) {
    extern int udisk_scan(void);
    extern disk_info_t* udisk_get_info(int disk_num);

    udisk_scan();

    for (int i = 0; i < 4; i++) {
        disk_info_t* d = udisk_get_info(i);
        if (!d || !d->present) continue;

        for (int j = 0; j < d->partition_count; j++) {
            partition_t* p = &d->partitions[j];
            if (!p->present || p->type != PARTITION_UFS) continue;

            char dev[32];
            snprintf(dev, sizeof(dev), "/dev/sd%c%d", 'a' + i, p->partition_num);

            vfs_mkdir("/mnt",0755);
            if (vfs_mount_fs("ufs", dev, "/mnt") == 0) {
                print_setcolor(0x0A, 0);
                print("[UFS] mounted ");
                print(dev);
                print(" on /mnt\n");
                print_setcolor(0x07, 0);
                return 0;
            }
        }
    }

    print_setcolor(0x0E, 0);
    print("[UFS] no UFS partition found, using RAM only\n");
    print_setcolor(0x07, 0);
    return -1;
}

void ski(u64 mb_info_addr) {
    print("ski version ");
    print(version);
    print("\n\n");
    __asm__ volatile ("cli");
    print_setcolor(0x0E, 0x00);
    print("[GDT]... ");
    print_setcolor(0x07, 0x00);
    if (gdt_init() != 0) {
        print_setcolor(0x04, 0x00);
        print("FAIL\n");
        print_setcolor(0x07, 0x00);
        while(1) __asm__ volatile("hlt");
    }
    print_setcolor(0x0A, 0x00);
    print("OK\n");
    print_setcolor(0x07, 0x00);

    print_setcolor(0x0E, 0x00);
    print("[IDT]... ");
    print_setcolor(0x07, 0x00);
    if (idt_init() != 0) {
        print_setcolor(0x04, 0x00);
        print("FAIL\n");
        print_setcolor(0x07, 0x00);
        while(1) __asm__ volatile("hlt");
    }
    print_setcolor(0x0A, 0x00);
    print("OK\n");
    print_setcolor(0x07, 0x00);

    tss_init();
    print_setcolor(0x0E, 0x00);
    print("[TSS]... ");
    print_setcolor(0x0A, 0x00);
    print("OK\n");
    print_setcolor(0x07, 0x00);

    __asm__ volatile ("sti");
    print_setcolor(0x0E, 0x00);
    print("[memory]... ");
    print_setcolor(0x07, 0x00);
    init_memory_from_multiboot(mb_info_addr);
    print_setcolor(0x0A, 0x00);
    print("OK\n");
    print("\n");
    print_setcolor(0x07, 0x00);

    print("\nDisks found: ");
    printnum(disk_get_disk_count());
    print("\n");

    extern int vgpu_init(void);
    if (vgpu_init() == 0) {
        print_setcolor(0x0A, 0x00);
        print("[vgpu] virtio-gpu KMS active\n");
        print_setcolor(0x07, 0x00);
    }

    int total = 0;
    #define X(name, func, crit, ...) total++;
    #include "../include/config.h"
#include "../kernel/drivers/input/evdev.h"
#include "../kernel/core/init_table.h"
    #undef X
    int current = 0;
    #define X(name, func, crit, ...) \
        do { \
            current++; \
            print_setcolor(0x0B, 0x00); \
            print("["); \
            print_num(current); \
            print("/"); \
            print_num(total); \
            print("] "); \
            print_setcolor(0x07, 0x00); \
            print(name); \
            int pad = 24 - (int)(sizeof(name) - 1); \
            for (int _i = 0; _i < pad; _i++) print_char(' '); \
            int res = func(__VA_ARGS__); \
            if (res != 0) { \
                if (crit) { \
                    print_setcolor(0x0C, 0x00); \
                    print("CRITICAL FAIL (code="); \
                } else { \
                    print_setcolor(0x0E, 0x00); \
                    print("SKIP (code="); \
                } \
                print_int(res); \
                print(")\n"); \
                if (crit) { \
                    print_setcolor(0x0C, 0x00); \
                    print("CRITICAL FAILURE, HALTING\n"); \
                    while(1) __asm__ volatile("hlt"); \
                } \
            } else { \
                print_setcolor(0x0A, 0x00); \
                print("OK\n"); \
            } \
            print_setcolor(0x07, 0x00); \
        } while(0);
    #include "../include/config.h"
#include "../kernel/drivers/input/evdev.h"
#include "../kernel/core/init_table.h"
    #undef X

    print("\nUTMS Kernel loaded\\\\\nUTMS Innovative Technologies [UIT], under UOPL_1.6.4\n\n");
}
