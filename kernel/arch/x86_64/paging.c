#include "paging.h"
#include "../../core/memory.h"
#include "../../../include/string.h"
#include "../../../include/print.h"
#include "../../drivers/gpu/drm.h"

#define PML4_ADDR   0x1000
#define PDPT_ADDR   0x2000
#define PD_ADDR     0x3000
#define PAGE_TABLE_POOL_SIZE 1024
#define PAGE_TABLE_POOL_ADDR 0x1800000
#define USER_LOW_LIMIT 0x40000000

static u64* pml4 = (u64*)PML4_ADDR;
static u64 next_free_table = PAGE_TABLE_POOL_ADDR;
static u64 pool_end = PAGE_TABLE_POOL_ADDR + PAGE_TABLE_POOL_SIZE * 4096;
int g_nxe_enabled = 0;
static inline u64 nx_bit(void) { return g_nxe_enabled ? PAGE_NX : 0; }

/* Physical frames are dereferenced as VA==phys throughout the kernel
 * (page-table walks, copy memcpy, zram decompress targets). That identity
 * only holds under the kernel CR3 (0x1000): user address spaces split the
 * identity huge entries (ld.so at VA 0x20000000, main image, heap), so a
 * phys-as-VA access under a user CR3 silently hits a different frame.
 * Run all phys-touching walks/copies under the kernel CR3. Nested-safe:
 * saves and restores the actual CR3. */
static u64 kcr3_saved_flags = 0;
static int kcr3_depth = 0;
static u64 kcr3_saved_cr3 = 0;
u64 kcr3_enter(void) {
    /* cli for the whole wrapped region: a preemption mid-region would
     * resume us under the process CR3 (sched_do_switch loads next->cr3),
     * silently re-breaking the phys==VA assumption. Flags/CR3 are saved
     * in statics (single CPU) so pushfq never unbalances the stack. */
    u64 flags;
    __asm__ volatile("pushfq; pop %0" : "=r"(flags));
    __asm__ volatile("cli");
    if (kcr3_depth <= 0) { kcr3_depth = 0;
        kcr3_saved_flags = flags;
        __asm__ volatile("mov %%cr3, %0" : "=r"(kcr3_saved_cr3));
        if (kcr3_saved_cr3 != (u64)PML4_ADDR) {
            __asm__ volatile("mov %0, %%cr3" : : "r"((u64)PML4_ADDR) : "memory");
        }
    }
    kcr3_depth++;
    return kcr3_saved_cr3;
}
void kcr3_reset(void) {
    /* Self-heal leaked depth: a task that died inside a wrapped region
     * (fault/OOM) never ran kcr3_exit. sched_do_switch calls this on
     * every switch; CR3 itself is loaded from next->cr3 there. */
    kcr3_depth = 0;
}
void kcr3_exit(u64 old_cr3) {
    (void)old_cr3;
    if (--kcr3_depth <= 0) { kcr3_depth = 0;
        __asm__ volatile("mov %0, %%cr3" : : "r"(kcr3_saved_cr3) : "memory");
        __asm__ volatile("push %0; popfq" :: "r"(kcr3_saved_flags) : "memory");
    }
}


extern u64 drm_fb_phys(void);
extern u64 drm_fb_size(void);
extern int zram_enabled(void);
extern u64 zram_compress_page(u64 phys, u64* out_slot);
extern int zram_decompress_page(u64 slot, u64 phys);
extern void zram_free_slot(u64 slot);
extern void* pmm_alloc_page(void);
extern void pmm_free_page(void* ptr);
extern void pmm_reserve_range(u64 base, u64 size);

static u64 table_free_list[1024];
static int table_free_count = 0;
static void* alloc_page_table(void) {
    void* addr = NULL;
    if (table_free_count > 0) {
        addr = (void*)table_free_list[--table_free_count];
    } else if (next_free_table < pool_end) {
        addr = (void*)next_free_table;
        next_free_table += 4096;
    } else {
        addr = pmm_alloc_page();
    }
    if (!addr) return NULL;
    memset(addr, 0, 4096);
    return addr;
}
static void table_free(void* addr) {
    u64 a = (u64)addr;
    if (a >= PAGE_TABLE_POOL_ADDR && a < pool_end) {
        if (table_free_count < 1024) table_free_list[table_free_count++] = a;
        return;
    }
    pmm_free_page(addr);
}

static inline void paging_enable_nxe(void) {
    u32 eax, ebx, ecx, edx;
    /* Check extended CPUID leaf for NX support */
    __asm__ volatile("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x80000000));
    if (eax < 0x80000001) return;
    __asm__ volatile("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x80000001));
    if (!(edx & (1u << 20))) return; /* NX not supported */
    u32 lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080));
    u64 efer = ((u64)hi << 32) | lo;
    if (!(efer & (1ULL << 11))) {
        efer |= (1ULL << 11);
        lo = (u32)efer;
        hi = (u32)(efer >> 32);
        __asm__ volatile("wrmsr" : : "c"(0xC0000080), "a"(lo), "d"(hi));
    }
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080));
    efer = ((u64)hi << 32) | lo;
    if (efer & (1ULL << 11)) g_nxe_enabled = 1;
}

/* Extend the kernel-CR3 identity map with 2 MiB huge pages up to
 * `limit` (<= 512 GiB, the PML4[0] PDPT span) so PMM frames above 1 GiB are reachable
 * phys-as-VA under kcr3_enter. User spaces rebuild PML4[0] privately
 * (create_address_space) and never see PDPT[1..], so their <1 GiB VA
 * design is unchanged. Must run on the kernel CR3 (early boot). */
void paging_identity_extend(u64 limit) {
    u64* pdpt = (u64*)PDPT_ADDR;
    /* Ceil to whole GiB blocks: phys_top is typically RAM-epsilon
     * (e.g. 0x7FEF0000 on a 2 GiB guest), and floor() left the top
     * partial GiB unmapped in kernel CR3. PMM frames allocated there
     * (guard pages, page tables) then faulted on phys-as-VA access
     * (memset dest 0x40001000, cr3=kernel) - deterministic on
     * >=2 GiB machines, invisible at 768 MiB. */
    u64 gb_count = (limit + ((1ULL << 30) - 1)) >> 30;
    if (gb_count > 512) gb_count = 512;
    print("[paging] identity extend limit="); printhex(limit);
    print(" gb="); printnum(gb_count); print("\n");
    for (u64 gb = 1; gb < gb_count; gb++) {
        if (pdpt[gb] & PAGE_PRESENT) continue;
        u64* npd = (u64*)alloc_page_table();
        if (!npd) break;
        for (int i = 0; i < 512; i++) {
            u64 phys = (gb << 30) + ((u64)i << 21);
            npd[i] = phys | PAGE_PRESENT | PAGE_WRITABLE | PAGE_HUGE | nx_bit();
        }
        pdpt[gb] = (u64)npd | PAGE_PRESENT | PAGE_WRITABLE;
    }
}

int paging_init(void) {
    paging_enable_nxe();
    if (g_nxe_enabled) print("[paging] NX enabled\n");
    if ((pml4[0] & PAGE_PRESENT) == 0) return -1;
    extern u64 __text_start;
    extern u64 __text_end;
    u64* pd = (u64*)PD_ADDR;
    u64* pt = (u64*)alloc_page_table();
    if (!pt) return -1;
    for (int i = 0; i < 512; i++) {
        u64 phys = (u64)i * 4096;
        u64 flags = PAGE_PRESENT | PAGE_WRITABLE | nx_bit();
        if (phys >= (u64)&__text_start && phys < (u64)&__text_end) {
            flags = PAGE_PRESENT;
        }
        pt[i] = phys | flags;
    }
    pd[0] = (u64)pt | PAGE_PRESENT | PAGE_WRITABLE;
    __asm__ volatile ("mov %0, %%cr3" : : "r"(pml4));
    /* NOTE: CR0.WP stays clear: several kernel paths write read-only user
     * mappings via VA (sys_mmap prefill) and rely on supervisor override.
     * The phys-as-VA hazard is fixed by running phys accesses under the
     * kernel CR3 (kcr3_enter) instead. */
    return 0;
}

static int paging_map_locked(u64 phys_addr, u64 virt_addr, u64 flags) {
    u64 pml4_idx = (virt_addr >> 39) & 0x1FF;
    u64 pdpt_idx = (virt_addr >> 30) & 0x1FF;
    u64 pd_idx    = (virt_addr >> 21) & 0x1FF;
    u64 pt_idx    = (virt_addr >> 12) & 0x1FF;
    if ((pml4[pml4_idx] & PAGE_PRESENT) == 0) {
        u64* new_pdpt = (u64*)alloc_page_table();
        if (!new_pdpt) return -1;
        pml4[pml4_idx] = (u64)new_pdpt | PAGE_PRESENT | PAGE_WRITABLE;
    }
    u64* pdpt = (u64*)(pml4[pml4_idx] & ~0xFFFULL);
    if ((pdpt[pdpt_idx] & PAGE_PRESENT) == 0) {
        u64* new_pd = (u64*)alloc_page_table();
        if (!new_pd) return -1;
        pdpt[pdpt_idx] = (u64)new_pd | PAGE_PRESENT | PAGE_WRITABLE;
    }
    u64* pd = (u64*)(pdpt[pdpt_idx] & ~0xFFFULL);
    if (flags & PAGE_HUGE) {
        pd[pd_idx] = (phys_addr & ~0x1FFFFFULL) | flags;
        __asm__ volatile ("invlpg (%0)" : : "r"(virt_addr) : "memory");
        return 0;
    }
    if ((pd[pd_idx] & PAGE_PRESENT) && (pd[pd_idx] & PAGE_HUGE)) {
        /* Boot mappings use 2 MiB pages.  A present huge entry is NOT a
         * page-table pointer: treating it as one would write our PTEs into
         * physical memory (frequently the framebuffer itself), leaving the
         * requested virtual address unmapped.  Split it into 4 KiB entries
         * first, exactly as paging_map_for_process() does for user spaces. */
        u64 huge_phys = pd[pd_idx] & PTE_ADDR_MASK & ~0x1FFFFFULL;
        u64 huge_flags = (pd[pd_idx] & 0xFFFULL) & ~((u64)PAGE_HUGE);
        u64* new_pt = (u64*)alloc_page_table();
        if (!new_pt) return -1;
        for (int i = 0; i < 512; i++) {
            new_pt[i] = (huge_phys + (u64)i * 4096) | huge_flags;
        }
        pd[pd_idx] = (u64)new_pt | PAGE_PRESENT | PAGE_WRITABLE;
    }
    if ((pd[pd_idx] & PAGE_PRESENT) == 0) {
        u64* new_pt = (u64*)alloc_page_table();
        if (!new_pt) return -1;
        pd[pd_idx] = (u64)new_pt | PAGE_PRESENT | PAGE_WRITABLE;
    }
    u64* pt = (u64*)(pd[pd_idx] & ~0xFFFULL);
    pt[pt_idx] = (phys_addr & ~0xFFFULL) | flags;
    __asm__ volatile ("invlpg (%0)" : : "r"(virt_addr) : "memory");
    return 0;
}

int paging_map(u64 phys_addr, u64 virt_addr, u64 flags) {
    u64 old = kcr3_enter();
    int r = paging_map_locked(phys_addr, virt_addr, flags);
    kcr3_exit(old);
    return r;
}

/* If this AS's PT for (pml4_idx,pdpt_idx,pd_idx) is the kernel identity
 *map's PT (shared via the deep-copied low PD), copy it to a private page
 * first. Returns 0 ok, -1 on allocation failure. Caller holds kcr3. */
static int pt_privatize_if_shared(u64* pml4_ptr, u64 pml4_idx, u64 pdpt_idx, u64* pd, u64 pd_idx) {
    if (pml4_ptr == (u64*)PML4_ADDR) return 0;
    u64 k_e = ((u64*)PML4_ADDR)[pml4_idx];
    if (!(k_e & PAGE_PRESENT)) return 0;
    u64* k_pdpt = (u64*)(k_e & ~0xFFFULL);
    u64 k_pd_e = k_pdpt[pdpt_idx];
    if (!(k_pd_e & PAGE_PRESENT) || (k_pd_e & PAGE_HUGE)) return 0;
    u64* k_pd = (u64*)(k_pd_e & ~0xFFFULL);
    u64 k_pt_e = k_pd[pd_idx];
    u64 cur_pt = pd[pd_idx] & ~0xFFFULL;
    if (!(k_pt_e & PAGE_PRESENT) || (k_pt_e & PAGE_HUGE) || (k_pt_e & ~0xFFFULL) != cur_pt) return 0;
    u64* npt = (u64*)pmm_alloc_page();
    if (!npt) return -1;
    memcpy(npt, (void*)cur_pt, 4096);
    pd[pd_idx] = (u64)npt | PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER;
    return 0;
}

static int paging_map_for_process_locked(u64* pml4_ptr, u64 phys, u64 virt, u64 flags) {
    if (!g_nxe_enabled) flags &= ~PAGE_NX;
    u64 pml4_idx = (virt >> 39) & 0x1FF;
    u64 pdpt_idx = (virt >> 30) & 0x1FF;
    u64 pd_idx    = (virt >> 21) & 0x1FF;
    u64 pt_idx    = (virt >> 12) & 0x1FF;

    if ((pml4_ptr[pml4_idx] & PAGE_PRESENT) == 0) {
        u64* new_pdpt = (u64*)pmm_alloc_page();
        if (!new_pdpt) return -1;
        memset(new_pdpt, 0, 4096);
        pml4_ptr[pml4_idx] = (u64)new_pdpt | PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER;
    }
    u64* pdpt = (u64*)(pml4_ptr[pml4_idx] & ~0xFFFULL);

    if ((pdpt[pdpt_idx] & PAGE_PRESENT) == 0) {
        u64* new_pd = (u64*)pmm_alloc_page();
        if (!new_pd) return -1;
        memset(new_pd, 0, 4096);
        pdpt[pdpt_idx] = (u64)new_pd | PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER;
    }
    u64* pd = (u64*)(pdpt[pdpt_idx] & ~0xFFFULL);

    if (flags & PAGE_HUGE) {
        if ((pd[pd_idx] & PAGE_PRESENT) && !(pd[pd_idx] & PAGE_HUGE)) return -1;
        pd[pd_idx] = (phys & ~0x1FFFFFULL) | flags;
        __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
        return 0;
    }

    if ((pd[pd_idx] & PAGE_PRESENT) && (pd[pd_idx] & PAGE_HUGE)) {
        u64 huge_phys = pd[pd_idx] & PTE_ADDR_MASK & ~0x1FFFFFULL;
        u64 huge_flags = (pd[pd_idx] & 0xFFFULL) & ~((u64)PAGE_HUGE);
        u64* new_pt = (u64*)pmm_alloc_page();
        if (!new_pt) return -1;
        for (int i = 0; i < 512; i++) {
            new_pt[i] = (huge_phys + (u64)i * 4096) | huge_flags;
        }
        pd[pd_idx] = (u64)new_pt | PAGE_PRESENT | PAGE_WRITABLE |
                     (huge_flags & PAGE_USER) | (flags & PAGE_USER);
    }

    if ((pd[pd_idx] & PAGE_PRESENT) == 0) {
        u64* new_pt = (u64*)pmm_alloc_page();
        if (!new_pt) return -1;
        memset(new_pt, 0, 4096);
        pd[pd_idx] = (u64)new_pt | PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER;
    }
    /* Privatize a page table shared with the kernel identity map before
     * writing a user PTE into it (see pt_privatize_if_shared). */
    if ((flags & PAGE_USER) && pt_privatize_if_shared(pml4_ptr, pml4_idx, pdpt_idx, pd, pd_idx) != 0) return -1;
    if (flags & PAGE_USER) {
        pml4_ptr[pml4_idx] |= PAGE_USER;
        pdpt[pdpt_idx] |= PAGE_USER;
        pd[pd_idx] |= PAGE_USER;
    }
    u64* pt = (u64*)(pd[pd_idx] & ~0xFFFULL);
    pt[pt_idx] = (phys & ~0xFFFULL) | flags;
    __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
    return 0;
}

#define MMIO_MAX_REGIONS 16

static u64 mmio_base[MMIO_MAX_REGIONS];
static u64 mmio_len[MMIO_MAX_REGIONS];
static int mmio_count;

void mmio_register(u64 base, u64 len) {
    if (mmio_count >= MMIO_MAX_REGIONS) return;
    mmio_base[mmio_count] = base & ~0xFFFULL;
    mmio_len[mmio_count] = (len + 0xFFFULL) & ~0xFFFULL;
    mmio_count++;
}

static u64* create_address_space_locked(void) {
    u64* new_pml4 = (u64*)pmm_alloc_page();
    if (!new_pml4) return NULL;
    u64* kernel_pml4 = (u64*)PML4_ADDR;
    for (int i = 256; i < 512; i++) {
        new_pml4[i] = kernel_pml4[i];
    }
    u64* pdpt = (u64*)pmm_alloc_page();
    if (!pdpt) {
        pmm_free_page(new_pml4);
        return NULL;
    }
    new_pml4[0] = (u64)pdpt | PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER;
    /* Deep-copy the kernel's low-memory PD into a private page.  Sharing the
     * kernel PD meant every process's framebuffer/ELF/stack mappings were
     * written into the same page table, so a second create_address_space()
     * would silently replace the first process's ELF code mappings. */
    u64* kernel_pdpt = (u64*)(kernel_pml4[0] & ~0xFFFULL);
    u64* kernel_pd = (u64*)(kernel_pdpt[0] & ~0xFFFULL);
    u64* low_pd = (u64*)pmm_alloc_page();
    if (!low_pd) {
        pmm_free_page(pdpt);
        pmm_free_page(new_pml4);
        return NULL;
    }
    memcpy(low_pd, kernel_pd, 4096);
    /* Deep-copy leaf page tables too.  Copying only the PD leaves every
     * process sharing the kernel's PT pages: the next paging_map() (used by
     * elf_load_at to identity-map a freshly allocated code page) overwrites
     * PTEs in that shared PT, silently remapping another process's ELF code
     * to unrelated frames. */
    for (int k = 0; k < 512; k++) {
        if (!(low_pd[k] & PAGE_PRESENT) || (low_pd[k] & PAGE_HUGE)) continue;
        u64* src_pt = (u64*)(low_pd[k] & ~0xFFFULL);
        u64* dst_pt = (u64*)pmm_alloc_page();
        if (!dst_pt) {
            pmm_free_page(pdpt);
            pmm_free_page(new_pml4);
            return NULL;
        }
        memcpy(dst_pt, src_pt, 4096);
        low_pd[k] = (u64)dst_pt | (low_pd[k] & 0xFFFULL);
    }
    /* VGA text window must be present in every AS: console_emit
     * writes it from syscall context under the current process CR3,
     * and a missing PTE faults inside the fault handler's print
     * path (the '{KKK...' recursive-fault spew). */
    if ((low_pd[0] & PAGE_PRESENT) && !(low_pd[0] & PAGE_HUGE)) {
        u64* vga_pt = (u64*)(low_pd[0] & ~0xFFFULL);
        for (int pg = 0; pg < 8; pg++) vga_pt[0xB8 + pg] = (0xB8000ULL + (u64)pg * 4096ULL) | PAGE_PRESENT | PAGE_WRITABLE;
    }
    pdpt[0] = (u64)low_pd | (kernel_pdpt[0] & 0xFFFULL) | PAGE_USER;
    u64 fb_phys = drm_fb_phys();
    u64 fb_size = drm_fb_size();

    /* The console framebuffer is mapped in PML4[256] (see DRM_FB_VBASE in
     * drm.c).  Remove low identity alias mappings that overlap the framebuffer,
     * otherwise console rendering corrupts user ELF/stack pages at the same
     * physical addresses. */
    if (fb_phys && fb_size) {
        u64 fb_start = fb_phys & ~0xFFFULL;
        u64 fb_end = (fb_phys + fb_size + 0xFFFULL) & ~0xFFFULL;
        for (u64 pa = fb_start; pa < fb_end; pa += 0x1000) {
            if (pa >= USER_LOW_LIMIT) break;
            u64 pd_idx = (pa >> 21) & 0x1FF;
            u64 pt_idx = (pa >> 12) & 0x1FF;
            u64 pde = low_pd[pd_idx];
            if (!(pde & PAGE_PRESENT)) continue;
            if (pde & PAGE_HUGE) {
                /* split 2MB huge page to clear only FB PTEs */
                u64* new_pt = (u64*)pmm_alloc_page();
                if (!new_pt) continue;
                u64 base = pde & PTE_ADDR_MASK & ~0x1FFFFFULL;
                u64 base_flags = pde & 0xFFFULL;
                base_flags &= ~(u64)PAGE_HUGE;
                for (int j = 0; j < 512; j++) new_pt[j] = (base + ((u64)j * 4096)) | base_flags;
                low_pd[pd_idx] = (u64)new_pt | PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER;
                pde = low_pd[pd_idx];
            }
            u64* pt = (u64*)(pde & ~0xFFFULL);
            if (pt[pt_idx] & PAGE_PRESENT) pt[pt_idx] = 0;
        }
    }

    for (int r = 0; r < mmio_count; r++) {
        for (u64 off = 0; off < mmio_len[r]; off += 4096) {
            if (paging_map_for_process(new_pml4, mmio_base[r] + off,
                mmio_base[r] + off, PAGE_PRESENT | PAGE_WRITABLE) != 0) {
                break;
            }
        }
    }

    return new_pml4;
}

static u64* copy_address_space_locked(u64* src_pml4) {
    u64* dst_pml4 = create_address_space();
    if (!dst_pml4) return NULL;
    for (int i = 0; i < 256; i++) {
        if (!(src_pml4[i] & PAGE_PRESENT)) continue;
        u64* pdpt = (u64*)(src_pml4[i] & ~0xFFFULL);
        for (int j = 0; j < 512; j++) {
            if (!(pdpt[j] & PAGE_PRESENT)) continue;
            u64* pd = (u64*)(pdpt[j] & ~0xFFFULL);
            for (int k = 0; k < 512; k++) {
                if (!(pd[k] & PAGE_PRESENT)) continue;
                if (pd[k] & PAGE_HUGE) continue;
                u64* pt = (u64*)(pd[k] & ~0xFFFULL);
                for (int l = 0; l < 512; l++) {
                    /* pmm_alloc_page() may reclaim parent pages (compress to
                     * zram) and hand back the very physical page we are
                     * about to copy from -- memset to zero first. Without
                     * revalidation the child silently receives a zero page
                     * (the nondeterministic fork-child #GP corruption).
                     * Re-read the PTE after allocating; on any change free
                     * the new page and retry this slot. */
                    u64 virt = ((u64)i << 39) | ((u64)j << 30) | ((u64)k << 21) | ((u64)l << 12);
                    int tries = 0;
                    for (;;) {
                        u64 spte = pt[l];
                        if ((spte & PAGE_ZRAM) && (spte & PAGE_USER)) {
                            u64 new_phys = (u64)pmm_alloc_page();
                            if (!new_phys) { free_address_space(dst_pml4); return NULL; }
                            if (pt[l] != spte) { pmm_free_page((void*)new_phys); if (++tries > 10000) { free_address_space(dst_pml4); return NULL; } continue; }
                            if (zram_decompress_page(ZRAM_PTE_SLOT(spte), new_phys) != 0) { pmm_free_page((void*)new_phys); continue; }
                            u64 flags = PAGE_PRESENT | PAGE_USER | PAGE_ZRAMABLE | (spte & PAGE_NX);
                            if (spte & PAGE_WRITABLE) flags |= PAGE_WRITABLE;
                            if (paging_map_for_process(dst_pml4, new_phys, virt, flags) != 0) { pmm_free_page((void*)new_phys); free_address_space(dst_pml4); return NULL; }
                            break;
                        }
                        if (!(spte & PAGE_PRESENT)) break;
                        u64 old_phys = spte & PTE_ADDR_MASK;
                        u64 flags = (spte & 0xFFFULL) | (spte & PAGE_ZRAMABLE) | (g_nxe_enabled ? (spte & PAGE_NX) : 0);
                        if (!(flags & PAGE_USER)) break;
                        u64 new_phys = (u64)pmm_alloc_page();
                        if (!new_phys) {
                            free_address_space(dst_pml4);
                            return NULL;
                        }
                        if (pt[l] != spte) { pmm_free_page((void*)new_phys); if (++tries > 10000) { free_address_space(dst_pml4); return NULL; } continue; }
                        memcpy((void*)new_phys, (void*)old_phys, 4096);
                        if (paging_map_for_process(dst_pml4, new_phys, virt, flags) != 0) {
                            pmm_free_page((void*)new_phys);
                            free_address_space(dst_pml4);
                            return NULL;
                        }
                        break;
                    }
                }
            }
        }
    }
    return dst_pml4;
}

/* Count user pages mapped in an address space.  Used by the OOM killer to
 * pick the largest victim; the walk is read-only and allocates nothing. */
u64 paging_count_user_pages(u64* pml4_ptr) {
    if (!pml4_ptr || pml4_ptr == (u64*)PML4_ADDR) return 0;
    /* Phys-as-VA walk: same kcr3 rule as the other public walks. */
    u64 old = kcr3_enter();
    u64 count = 0;
    for (int i = 0; i < 256; i++) {
        if (!(pml4_ptr[i] & PAGE_PRESENT)) continue;
        u64* pdpt = (u64*)(pml4_ptr[i] & ~0xFFFULL);
        for (int j = 0; j < 512; j++) {
            if (!(pdpt[j] & PAGE_PRESENT)) continue;
            u64* pd = (u64*)(pdpt[j] & ~0xFFFULL);
            for (int k = 0; k < 512; k++) {
                if (!(pd[k] & PAGE_PRESENT)) continue;
                if (pd[k] & PAGE_HUGE) {
                    if (pd[k] & PAGE_USER) count += 512;
                    continue;
                }
                u64* pt = (u64*)(pd[k] & ~0xFFFULL);
                for (int l = 0; l < 512; l++) {
                    u64 pte = pt[l];
                    if ((pte & PAGE_USER) && ((pte & PAGE_PRESENT) || (pte & PAGE_ZRAM))) count++;
                }
            }
        }
    }
    kcr3_exit(old);
    return count;
}

static void free_address_space_locked(u64* pml4_ptr) {
    if (!pml4_ptr || pml4_ptr == (u64*)PML4_ADDR) return;
    for (int i = 0; i < 256; i++) {
        if (!(pml4_ptr[i] & PAGE_PRESENT)) continue;
        u64* pdpt = (u64*)(pml4_ptr[i] & ~0xFFFULL);
        for (int j = 0; j < 512; j++) {
            if (!(pdpt[j] & PAGE_PRESENT)) continue;
            u64* pd = (u64*)(pdpt[j] & ~0xFFFULL);
            for (int k = 0; k < 512; k++) {
                if (!(pd[k] & PAGE_PRESENT)) continue;
                if (!(pd[k] & PAGE_HUGE)) {
                    u64* pt = (u64*)(pd[k] & ~0xFFFULL);
                    for (int l = 0; l < 512; l++) {
                                                if (pt[l] & PAGE_PRESENT) {
                            if (pt[l] & PAGE_USER) {
                                u64 phys = pt[l] & PTE_ADDR_MASK;
                                pmm_free_page((void*)phys);
                            }
                        } else if ((pt[l] & PAGE_ZRAM) && (pt[l] & PAGE_USER)) {
                            zram_free_slot(ZRAM_PTE_SLOT(pt[l]));
                            pt[l] = 0;
                        }
                    }
                    table_free(pt);
                }
            }
            table_free(pd);
        }
        table_free(pdpt);
    }
    pmm_free_page(pml4_ptr);
}



static inline int zram_pt_can_reclaim(u64 pte) {
    if (!(pte & PAGE_PRESENT)) return 0;
    if (!(pte & PAGE_USER)) return 0;
    if (!(pte & PAGE_ZRAMABLE)) return 0;
    if (pte & PAGE_HUGE) return 0;
    return 1;
}

extern void zram_stat_inc_fault(void);
extern void zram_stat_inc_reclaim(void);

static int paging_zram_fault_locked(u64* pml4_ptr, u64 fault_addr) {
    if (!pml4_ptr || !zram_enabled()) return -1;
    u64 virt = fault_addr & ~0xFFFULL;
    u64 pml4_idx = (virt >> 39) & 0x1FF;
    u64 pdpt_idx = (virt >> 30) & 0x1FF;
    u64 pd_idx   = (virt >> 21) & 0x1FF;
    u64 pt_idx   = (virt >> 12) & 0x1FF;
    if (!(pml4_ptr[pml4_idx] & PAGE_PRESENT)) return -1;
    u64* pdpt = (u64*)(pml4_ptr[pml4_idx] & ~0xFFFULL);
    if (!(pdpt[pdpt_idx] & PAGE_PRESENT)) return -1;
    u64* pd = (u64*)(pdpt[pdpt_idx] & ~0xFFFULL);
    if (!(pd[pd_idx] & PAGE_PRESENT) || (pd[pd_idx] & PAGE_HUGE)) return -1;
    u64* pt = (u64*)(pd[pd_idx] & ~0xFFFULL);
    u64 pte = pt[pt_idx];
    if ((pte & PAGE_PRESENT) || !(pte & PAGE_ZRAM)) return -1;
    u64 slot = ZRAM_PTE_SLOT(pte);
    u64 flags = PAGE_PRESENT | PAGE_USER | PAGE_ZRAMABLE | (pte & PAGE_NX);
    if (pte & PAGE_WRITABLE) flags |= PAGE_WRITABLE;
    void* page = pmm_alloc_page();
    if (!page) return -1;
    if (zram_decompress_page(slot, (u64)page) != 0) {
        pmm_free_page(page);
        return -1;
    }
    u64 cur = pt[pt_idx];
    if ((cur & PAGE_PRESENT) || !(cur & PAGE_ZRAM) || ZRAM_PTE_SLOT(cur) != slot) {
        /* Another CPU/fault path resolved this PTE; keep current mapping. */
        pmm_free_page(page);
        return 0;
    }
    pt[pt_idx] = ((u64)page & ~0xFFFULL) | flags;
    zram_free_slot(slot);
    zram_stat_inc_fault();
    __asm__ volatile("invlpg (%0)"::"r"(virt):"memory");
    return 0;
}

static int paging_zram_reclaim_process_locked(u64* pml4_ptr, u64 max_pages) {
    if (!pml4_ptr || !zram_enabled() || max_pages == 0) return 0;
    u64 reclaimed = 0;
    if (!(pml4_ptr[0] & PAGE_PRESENT)) return 0;
    u64* pdpt = (u64*)(pml4_ptr[0] & ~0xFFFULL);
    for (u64 pdpti = 0; pdpti < 512 && reclaimed < max_pages; pdpti++) {
        if (!(pdpt[pdpti] & PAGE_PRESENT)) continue;
        if (pdpt[pdpti] & PAGE_HUGE) continue; /* 1 GB mapping, not a table */
        u64* pd = (u64*)(pdpt[pdpti] & ~0xFFFULL);
        for (u64 pdi = 0; pdi < 512 && reclaimed < max_pages; pdi++) {
            u64 pde = pd[pdi];
            if (!(pde & PAGE_PRESENT) || (pde & PAGE_HUGE)) continue;
            u64* pt = (u64*)(pde & ~0xFFFULL);
            for (u64 pti = 0; pti < 512 && reclaimed < max_pages; pti++) {
                u64 pte = pt[pti];
                if (!zram_pt_can_reclaim(pte)) continue;
                u64 phys = pte & PTE_ADDR_MASK;
                if (phys < 0x200000) continue;
                extern int pmm_page_valid(u64 addr);
                /* Device, framebuffer or heap-backed mappings are not
                 * PMM memory: not reclaimable here. */
                if (!pmm_page_valid(phys)) continue;
                u64 slot = 0;
                if (zram_compress_page(phys, &slot) == 0) continue;
                u64 cur = pt[pti];
                if (cur != pte) {
                    /* PTE changed while compressing; drop slot and skip. */
                    zram_free_slot(slot);
                    continue;
                }
                u64 flags = (pte & PAGE_WRITABLE) | (pte & PAGE_NX) | PAGE_USER | PAGE_ZRAM;
                pt[pti] = (slot << 12) | flags;
                u64 va = (pdpti << 30) | (pdi << 21) | (pti << 12);
                __asm__ volatile("invlpg (%0)"::"r"(va):"memory");
                pmm_free_page((void*)phys);
                zram_stat_inc_reclaim();
                reclaimed++;
            }
        }
    }
    return (int)reclaimed;
}

static void paging_release_pte(u64 pte) {
    if ((pte & PAGE_PRESENT) && !(pte & PAGE_HUGE)) {
        u64 phys = pte & PTE_ADDR_MASK;
        if (phys >= 0x200000) pmm_free_page((void*)phys);
    } else if (pte & PAGE_ZRAM) {
        zram_free_slot(ZRAM_PTE_SLOT(pte));
    }
}

static u64 paging_virt_to_phys_for_locked(u64* pml4_ptr, u64 virt_addr) {
    u64 pml4_idx = (virt_addr >> 39) & 0x1FF;
    u64 pdpt_idx = (virt_addr >> 30) & 0x1FF;
    u64 pd_idx   = (virt_addr >> 21) & 0x1FF;
    u64 pt_idx   = (virt_addr >> 12) & 0x1FF;
    if (!pml4_ptr || !(pml4_ptr[pml4_idx] & PAGE_PRESENT)) return 0;
    u64* pdpt = (u64*)(pml4_ptr[pml4_idx] & ~0xFFFULL);
    if (!(pdpt[pdpt_idx] & PAGE_PRESENT)) return 0;
    u64* pd = (u64*)(pdpt[pdpt_idx] & ~0xFFFULL);
    if (!(pd[pd_idx] & PAGE_PRESENT)) return 0;
    if (pd[pd_idx] & PAGE_HUGE) return (pd[pd_idx] & PTE_ADDR_MASK & ~0x1FFFFFULL) | (virt_addr & 0x1FFFFFULL);
    u64* pt = (u64*)(pd[pd_idx] & ~0xFFFULL);
    if (!(pt[pt_idx] & PAGE_PRESENT)) return 0;
    return (pt[pt_idx] & PTE_ADDR_MASK) | (virt_addr & 0xFFFULL);
}


static int paging_unmap_for_process_locked(u64* pml4_ptr, u64 virt_addr);
/* Public wrappers: run phys-touching walks under kernel CR3. */
int paging_map_for_process(u64* pml4_ptr, u64 phys, u64 virt, u64 flags) {
    u64 old = kcr3_enter();
    int r = paging_map_for_process_locked(pml4_ptr, phys, virt, flags);
    kcr3_exit(old);
    return r;
}
u64* create_address_space(void) {
    u64 old = kcr3_enter();
    u64* r = create_address_space_locked();
    kcr3_exit(old);
    return r;
}
u64* copy_address_space(u64* src_pml4) {
    u64 old = kcr3_enter();
    u64* r = copy_address_space_locked(src_pml4);
    kcr3_exit(old);
    return r;
}
void free_address_space(u64* pml4_ptr) {
    u64 old = kcr3_enter();
    free_address_space_locked(pml4_ptr);
    kcr3_exit(old);
}
int paging_zram_fault(u64* pml4_ptr, u64 fault_addr) {
    u64 old = kcr3_enter();
    int r = paging_zram_fault_locked(pml4_ptr, fault_addr);
    kcr3_exit(old);
    return r;
}
int paging_zram_reclaim_process(u64* pml4_ptr, u64 max_pages) {
    u64 old = kcr3_enter();
    int r = paging_zram_reclaim_process_locked(pml4_ptr, max_pages);
    kcr3_exit(old);
    return r;
}
u64 paging_virt_to_phys_for(u64* pml4_ptr, u64 virt_addr) {
    u64 old = kcr3_enter();
    u64 r = paging_virt_to_phys_for_locked(pml4_ptr, virt_addr);
    kcr3_exit(old);
    return r;
}
int paging_unmap_for_process(u64* pml4_ptr, u64 virt_addr) {
    u64 old = kcr3_enter();
    int r = paging_unmap_for_process_locked(pml4_ptr, virt_addr);
    kcr3_exit(old);
    return r;
}

static int paging_unmap_for_process_locked(u64* pml4_ptr, u64 virt_addr) {
    u64 pml4_idx = (virt_addr >> 39) & 0x1FF;
    u64 pdpt_idx = (virt_addr >> 30) & 0x1FF;
    u64 pd_idx    = (virt_addr >> 21) & 0x1FF;
    u64 pt_idx    = (virt_addr >> 12) & 0x1FF;

    if ((pml4_ptr[pml4_idx] & PAGE_PRESENT) == 0) return -1;
    u64* pdpt = (u64*)(pml4_ptr[pml4_idx] & ~0xFFFULL);
    if ((pdpt[pdpt_idx] & PAGE_PRESENT) == 0) return -1;
    u64* pd = (u64*)(pdpt[pdpt_idx] & ~0xFFFULL);
    if ((pd[pd_idx] & PAGE_PRESENT) == 0) return -1;
    if (pd[pd_idx] & PAGE_HUGE) {
        pd[pd_idx] = 0;
    } else {
        /* Never clear/release a PTE in a PT shared with the kernel
         * identity map: privatize first (see pt_privatize_if_shared). */
        if (pt_privatize_if_shared(pml4_ptr, pml4_idx, pdpt_idx, pd, pd_idx) != 0) return -1;
        u64* pt = (u64*)(pd[pd_idx] & ~0xFFFULL);
        paging_release_pte(pt[pt_idx]);
        pt[pt_idx] = 0;
    }
    __asm__ volatile ("invlpg (%0)" : : "r"(virt_addr) : "memory");
    return 0;
}

int paging_range_free(u64* pml4, u64 virt, u64 pages) {
    if (!pml4) return 0;
    /* Phys-as-VA walk: must run under kernel CR3 like every sibling
     * wrapper above. Unwrapped it faults when a table frame sits above
     * the user <1 GiB VA design (t283: Mesa mmap via sys_mmap). */
    u64 old = kcr3_enter();
    int result = 1;
    for (u64 i = 0; i < pages; i++) {
        u64 v = virt + i * 4096;
        u64 pml4_idx = (v >> 39) & 0x1FF;
        if (!(pml4[pml4_idx] & PAGE_PRESENT)) continue;
        u64* pdpt = (u64*)(pml4[pml4_idx] & ~0xFFFULL);
        u64 pdpt_idx = (v >> 30) & 0x1FF;
        if (!(pdpt[pdpt_idx] & PAGE_PRESENT)) continue;
        u64* pd = (u64*)(pdpt[pdpt_idx] & ~0xFFFULL);
        u64 pd_idx = (v >> 21) & 0x1FF;
        if (!(pd[pd_idx] & PAGE_PRESENT)) continue;
        if (pd[pd_idx] & PAGE_HUGE) { result = 0; break; }
        u64* pt = (u64*)(pd[pd_idx] & ~0xFFFULL);
        if (pt[(v >> 12) & 0x1FF] & PAGE_PRESENT) { result = 0; break; }
    }
    kcr3_exit(old);
    return result;
}

void paging_unmap_range(u64* pml4, u64 virt, u64 pages) {
    if (!pml4) return;
    u64 old = kcr3_enter();
    for (u64 i = 0; i < pages; i++) {
        paging_unmap_for_process_locked(pml4, virt + i * 4096);
    }
    kcr3_exit(old);
}

void paging_free_user_range(u64* pml4, u64 virt, u64 pages) {
    paging_unmap_range(pml4, virt, pages);
}
