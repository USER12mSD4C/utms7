#include "memory.h"
#include "bootinfo.h"
#include "../../include/string.h"
extern void print(const char* s);
extern void printhex(u64 h);


#define ALIGN_UP(x, align) (((x) + (align) - 1) & ~((align) - 1))

static inline u64 mem_lock(void) {
    u64 flags;
    __asm__ volatile("pushfq; pop %0; cli" : "=r"(flags) :: "memory");
    return flags;
}

static inline void mem_unlock(u64 flags) {
    __asm__ volatile("push %0; popfq" :: "r"(flags) : "memory");
}

static block_header_t* free_list = NULL;
static int initialized = 0;
static u64 total_memory = 0;
static u64 used_memory = 0;

static void registry_record_free(u64 ptr, u64 sz);
static void add_free_block(u64 base, u64 size) {
    if (size < sizeof(block_header_t) + 16) return;

    u64 aligned_base = ALIGN_UP(base, 8);
    u64 adjusted_size = size - (aligned_base - base);
    if (adjusted_size < sizeof(block_header_t) + 16) return;

    block_header_t* block = (block_header_t*)aligned_base;
    block->size = adjusted_size - sizeof(block_header_t);
    block->free = 1;
    block->next = free_list;
    block->magic = KMAGIC;
    free_list = block;
    /* recorded after registry statics are defined? add_free_block is
     * above them in this file - registry_record_free is declared
     * via the forward decl below instead. */
    registry_record_free((u64)block, block->size);
}

void memory_init(u64 mem_start, u64 mem_size) {
    if (initialized) return;

    free_list = NULL;
    total_memory = 0;
    used_memory = 0;

    if (mem_size > 0) {
        add_free_block(mem_start, mem_size);
        total_memory += mem_size;
    }

    block_header_t* curr = free_list;
    while (curr && curr->next) {
        u8* curr_end = (u8*)curr + sizeof(block_header_t) + curr->size;
        if (curr_end == (u8*)curr->next) {
            curr->size += sizeof(block_header_t) + curr->next->size;
            curr->next = curr->next->next;
        } else {
            curr = curr->next;
        }
    }
    initialized = 1;
}

void memory_add_region(u64 base, u64 size) {
    if (!initialized || size == 0) return;
    add_free_block(base, size);
    total_memory += size;
    block_header_t* curr = free_list;
    while (curr && curr->next) {
        u8* curr_end = (u8*)curr + sizeof(block_header_t) + curr->size;
        if (curr_end == (u8*)curr->next) {
            curr->size += sizeof(block_header_t) + curr->next->size;
            curr->next = curr->next->next;
        } else {
            curr = curr->next;
        }
    }
}

/* Allocation registry (ring): survives header stomps so kfree can
 * still attribute a corrupted block to its allocating call site. */
static u64 reg_ptr[1024];
static u64 reg_ra[1024];
static u64 reg_sz[1024];
static u32 reg_next = 0;
/* Owner of the block physically preceding `block` (its payload end
 * + canary reserve lands exactly on this header): the prime suspect
 * when a header is stomped by an overrun from the previous block. */
static u64 registry_prev_owner(u64 block) {
    for (int i = 0; i < 1024; i++) {
        u32 idx = (reg_next + 1023 - (u32)i) & 1023;
        if (reg_ptr[idx] && reg_ptr[idx] + sizeof(block_header_t) + reg_sz[idx] == block)
            return reg_ra[idx];
    }
    return 0;
}
/* Free-side registry: lets freelist recovery jump to the next known
 * free block when a stomped header severs the list (its size field
 * is gone, so forward scanning cannot skip its payload). */
static u64 regf_ptr[8192];
static u64 regf_sz[8192];
static u32 regf_next = 0;
static void registry_record_free(u64 ptr, u64 sz) {
    regf_ptr[regf_next & 8191] = ptr;
    regf_sz[regf_next & 8191] = sz;
    regf_next++;
}
static block_header_t* registry_next_free(u64 after) {
    block_header_t* best = NULL;
    for (int i = 0; i < 8192; i++) {
        u64 a = regf_ptr[i];
        if (!a || a <= after) continue;
        block_header_t* cand = (block_header_t*)a;
        if (cand->magic != KMAGIC || !cand->free) continue;
        if (!best || a < (u64)best) best = cand;
    }
    if (best) return best;
    /* Last resort (heap otherwise dead): resurrect the newest
     * registry free block whose header was zeroed, rewriting its
     * header from the registry. Only when it is not currently
     * recorded as allocated in the recent alloc ring. */
    for (int i = 0; i < 8192; i++) {
        u32 idx = (regf_next + 8191 - (u32)i) & 8191;
        u64 a = regf_ptr[idx];
        if (!a || regf_sz[idx] < 4096) continue;
        block_header_t* cand = (block_header_t*)a;
        if (cand->magic == 0 && cand->size == 0 && cand->next == 0) {
            cand->size = regf_sz[idx];
            cand->magic = KMAGIC;
            cand->free = 1;
            cand->next = NULL;
            print("[kmalloc] resurrected free block at "); printhex(a);
            print(" size="); printhex(regf_sz[idx]); print("\n");
            return cand;
        }
    }
    return NULL;
}

static u64 registry_lookup(u64 block) {
    for (int i = 0; i < 1024; i++) {
        u32 idx = (reg_next + 1023 - (u32)i) & 1023;
        if (reg_ptr[idx] == block) return reg_ra[idx];
    }
    return 0;
}

/* Rebuild the whole freelist from the free registry (addr-sorted,
 * next pointers rewritten): recovers from any severed/corrupted
 * link chain. Only blocks whose headers currently validate as free
 * are linked. Returns new head (NULL if none). */
static u64 rebuild_scratch[1024];
/* Heap-dead last resort: rewrite headers for every registry free
 * entry whose header was zeroed (newest first). Idempotent: after
 * rewriting, magic != 0 so later passes skip them. */
static void registry_resurrect_all(void) {
    for (int i = 0; i < 8192; i++) {
        u32 idx = (regf_next + 8191 - (u32)i) & 8191;
        u64 a = regf_ptr[idx];
        if (!a || regf_sz[idx] < 4096) continue;
        block_header_t* cand = (block_header_t*)a;
        if (cand->magic == 0 && cand->size == 0 && cand->next == 0) {
            cand->size = regf_sz[idx];
            cand->magic = KMAGIC;
            cand->free = 1;
            cand->next = NULL;
            print("[kmalloc] resurrected free block at "); printhex(a);
            print(" size="); printhex(regf_sz[idx]); print("\n");
        }
    }
}

static block_header_t* registry_rebuild_freelist(void) {
    int n = 0;
    for (int i = 0; i < 8192; i++) {
        u64 a = regf_ptr[i];
        if (!a) continue;
        block_header_t* cand = (block_header_t*)a;
        if (cand->magic != KMAGIC || !cand->free) continue;
        if (cand->size == 0 || cand->size > total_memory || (cand->size & 7)) continue;
        if (n < 1024) rebuild_scratch[n++] = a;
    }
    /* insertion sort ascending + dedupe */
    for (int i = 1; i < n; i++) {
        u64 v = rebuild_scratch[i];
        int j = i - 1;
        while (j >= 0 && rebuild_scratch[j] > v) { rebuild_scratch[j + 1] = rebuild_scratch[j]; j--; }
        rebuild_scratch[j + 1] = v;
    }
    block_header_t* head = NULL;
    block_header_t* tail = NULL;
    u64 last = 0;
    u64 covered_end = 0;
    for (int i = 0; i < n; i++) {
        u64 a = rebuild_scratch[i];
        if (a == last) continue;
        last = a;
        /* Drop stale registry entries that fall inside an already
         * accepted block (merged/coalesced payloads can still show
         * an old magic+free header): linking those would create
         * overlapping free blocks and double allocation. */
        if (a < covered_end) continue;
        block_header_t* cand = (block_header_t*)a;
        cand->next = NULL;
        covered_end = a + sizeof(block_header_t) + cand->size;
        if (!head) head = cand; else tail->next = cand;
        tail = cand;
    }
    return head;
}

void* kmalloc(u64 size) {
    if (!initialized || size == 0) return NULL;
    if (size > total_memory) return NULL;
    u64 flags = mem_lock();
    /* Reserve 8 trailing bytes for the overflow canary (checked in kfree):
     * block payload is ALIGN_UP(size,8)+8, caller writes <= size. */
    size = ALIGN_UP(size, 8) + 8;
    block_header_t* prev = NULL;
    block_header_t* curr = free_list;
    void* result = NULL;
    u32 guard = 0;
    int rebuilt = 0;
scan_again:
    while (curr) {
        if (++guard > 2000000) { print("[kmalloc scan guard] size="); printhex(size); print(" guard="); printhex(guard); print("\n"); mem_unlock(flags); return NULL; }
        if (curr->magic != KMAGIC && !rebuilt) {
            rebuilt = 1;
            block_header_t* nh = registry_rebuild_freelist();
            if (nh) {
                free_list = nh;
                prev = NULL;
                curr = nh;
                guard = 0;
                continue;
            }
        }
        if (curr->magic != KMAGIC) {
            /* Quarantine the corrupted block: unlink it and keep scanning
             * instead of failing every later allocation. */
            static int badn;
            if (badn < 8) { badn++; print("[kmalloc bad magic at "); printhex((u64)curr); print(" magic="); printhex(curr->magic); print(" size="); printhex(curr->size); print(" ra="); printhex((u64)__builtin_return_address(0)); print("]\n"); }
            block_header_t* dead = curr;
            block_header_t* nxt = curr->next;
            /* A zeroed/stomped header has next==0 (or garbage): the
             * freelist would be severed there and every later alloc
             * fails. Recover by forward-scanning for the next sane
             * header (magic + plausible size) within a bound. */
            if (!nxt || ((u64)nxt & 7) || (u64)nxt <= (u64)curr || nxt->magic != KMAGIC) {
                nxt = registry_next_free((u64)curr);
            }
            if (!nxt || ((u64)nxt & 7) || (u64)nxt <= (u64)curr || (u64)nxt > (u64)curr + 0x1000000ULL || nxt->magic != KMAGIC) {
                /* Forward-scan for the next FREE block header, skipping
                 * over allocated blocks (magic ok, free==0) by size. */
                nxt = NULL;
                u64 scan = (u64)curr + 8;
                u64 scan_end = (u64)curr + 0x1000000ULL;
                while (scan + sizeof(block_header_t) <= scan_end) {
                    block_header_t* cand = (block_header_t*)scan;
                    if (cand->magic == KMAGIC && cand->size > 0 && cand->size <= total_memory && (cand->size & 7) == 0) {
                        if (cand->free) { nxt = cand; break; }
                        scan = (u64)cand + sizeof(block_header_t) + cand->size;
                        continue;
                    }
                    scan += 8;
                }
            }
            curr = nxt;
            if (prev) prev->next = curr;
            else free_list = curr;
            (void)dead;
            continue;
        }
        if (curr->free && curr->size >= size) {
            u64 remaining = curr->size - size;
            if (remaining >= sizeof(block_header_t) + 16) {
                block_header_t* new_block = (block_header_t*)((u8*)curr + sizeof(block_header_t) + size);
                new_block->size = remaining - sizeof(block_header_t);
                new_block->free = 1;
                new_block->magic = KMAGIC;
                new_block->next = curr->next;
                curr->size = size;
                curr->next = new_block;
                registry_record_free((u64)new_block, new_block->size);
            }
            if (prev) prev->next = curr->next;
            else free_list = curr->next;
            curr->free = 0;
            curr->next = NULL;
            curr->alloc_ra = (u64)__builtin_return_address(0);
            reg_ptr[reg_next & 1023] = (u64)curr;
            reg_ra[reg_next & 1023] = curr->alloc_ra;
            reg_sz[reg_next & 1023] = curr->size;
            reg_next++;
            *(volatile u64*)((u8*)curr + sizeof(block_header_t) + curr->size - 8) = KCANARY;
            used_memory += curr->size + sizeof(block_header_t);
            result = (void*)((u8*)curr + sizeof(block_header_t));
            break;
        }
        prev = curr;
        curr = curr->next;
    }
    if (!result && !rebuilt) {
        /* Silent sever: scan ended at a NULL next without hitting a
         * bad header. Rebuild from the registry and rescan once. */
        rebuilt = 1;
        block_header_t* nh = registry_rebuild_freelist();
        if (!nh) { registry_resurrect_all(); nh = registry_rebuild_freelist(); }
        if (!nh) nh = registry_next_free(0);
        if (nh) {
            free_list = nh;
            prev = NULL;
            curr = nh;
            guard = 0;
            goto scan_again;
        }
    }
    if (!result) {
        print("[kmalloc exhausted] size="); printhex(size); print(" nodes="); printhex(guard); print("\n");
    }
    mem_unlock(flags);
    return result;
}

void kfree(void* ptr) {
    if (!initialized || !ptr) return;
    u64 flags = mem_lock();
    block_header_t* block = (block_header_t*)((u8*)ptr - sizeof(block_header_t));
    if (block->magic != KMAGIC) {
        static int bn;
        if (bn < 16) { bn++; print("[kfree bad magic ptr="); printhex((u64)ptr); print(" magic="); printhex(block->magic); print(" size="); printhex(block->size); print(" owner_ra="); printhex(registry_lookup((u64)block)); print(" prev_owner_ra="); printhex(registry_prev_owner((u64)block)); print("]\n"); }
        mem_unlock(flags); return;
    }
    if (block->free) {
        mem_unlock(flags);
        return;
    }
    if (*(volatile u64*)((u8*)block + sizeof(block_header_t) + block->size - 8) != KCANARY) {
        static int cn;
        if (cn < 8) { cn++; print("[kfree canary BAD block="); printhex((u64)block);
            print(" size="); printhex(block->size);
            print(" alloc_ra="); printhex(block->alloc_ra);
            print(" canary="); printhex(*(volatile u64*)((u8*)block + sizeof(block_header_t) + block->size - 8));
            print("]\n"); }
    }
    block->free = 1;
    used_memory -= block->size + sizeof(block_header_t);
    block_header_t** pp = &free_list;
    while (*pp && (u64)(*pp) < (u64)block) {
        pp = &(*pp)->next;
    }
    block->next = *pp;
    *pp = block;
    if (block->next) {
        u8* block_end = (u8*)block + sizeof(block_header_t) + block->size;
        if (block_end == (u8*)block->next) {
            block->size += sizeof(block_header_t) + block->next->size;
            block->next = block->next->next;
        }
    }
    block_header_t* prev = NULL;
    block_header_t* curr = free_list;
    while (curr && curr != block) {
        prev = curr;
        curr = curr->next;
    }
    {
        block_header_t* surv = block;
        if (prev) {
            u8* prev_end = (u8*)prev + sizeof(block_header_t) + prev->size;
            if (prev_end == (u8*)block) {
                prev->size += sizeof(block_header_t) + block->size;
                prev->next = block->next;
                surv = prev;
            }
        }
        registry_record_free((u64)surv, surv->size);
    }
    mem_unlock(flags);
}

u64 memory_used(void) { return used_memory; }
u64 memory_free(void) { return total_memory - used_memory; }
u64 memory_total(void) { return total_memory; }

#define PMM_PAGE_SIZE 4096

static u8* pmm_bitmap = NULL;
static u64 pmm_base = 0;
static u64 pmm_total = 0;
static u64 pmm_cursor = 0;

void pmm_reserve_range(u64 base, u64 size) {
    if (!pmm_bitmap || !size) return;
    u64 start = base & ~(u64)(PMM_PAGE_SIZE - 1);
    u64 end = (base + size + PMM_PAGE_SIZE - 1) & ~(u64)(PMM_PAGE_SIZE - 1);
    for (u64 addr = start; addr < end; addr += PMM_PAGE_SIZE) {
        if (addr < pmm_base) continue;
        u64 idx = (addr - pmm_base) / PMM_PAGE_SIZE;
        if (idx >= pmm_total) continue;
        pmm_bitmap[idx / 8] |= (u8)(1 << (idx % 8));
    }
}

static u64 pmm_bitmap_lo = 0, pmm_bitmap_hi = 0;
void pmm_bitmap_range(u64* lo, u64* hi) { *lo = pmm_bitmap_lo; *hi = pmm_bitmap_hi; }

/* Multi-region PMM: bitmap indexed by phys/4096 from phys 0 (covers
 * arbitrary RAM sizes / holes), all bits used except pages inside
 * the available ranges. The bitmap itself lives in the lowest
 * sub-1GiB range (kernel alloc paths touch it on user CR3s). */
void pmm_init_ranges(const u64* starts, const u64* ends, int n, u64 phys_top) {
    if (pmm_bitmap || n <= 0) return;

    u64 pages = phys_top / PMM_PAGE_SIZE;
    if (pages < 16) return;
    u64 bitmap_bytes = (pages + 7) / 8;
    u64 bitmap_pages = (bitmap_bytes + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE;

    /* Placement: lowest range that fits the bitmap below 1 GiB
     * (fall back to any range). */
    u64 bitmap_addr = 0;
    for (int pass = 0; pass < 2 && !bitmap_addr; pass++) {
        u64 best = ~0ULL;
        for (int i = 0; i < n; i++) {
            u64 b = (starts[i] + PMM_PAGE_SIZE - 1) & ~(u64)(PMM_PAGE_SIZE - 1);
            u64 e = ends[i] & ~(u64)(PMM_PAGE_SIZE - 1);
            if (pass == 0 && b >= 0x40000000ULL) continue;
            if (e > b + bitmap_pages * PMM_PAGE_SIZE && b < best) best = b;
        }
        if (best != ~0ULL) bitmap_addr = best;
    }
    if (!bitmap_addr) return;

    pmm_bitmap = (u8*)bitmap_addr;
    memset(pmm_bitmap, 0xFF, bitmap_pages * PMM_PAGE_SIZE);
    pmm_base = 0;
    pmm_total = pages;
    pmm_cursor = 0;
    pmm_bitmap_lo = bitmap_addr;
    pmm_bitmap_hi = bitmap_addr + bitmap_pages * PMM_PAGE_SIZE;

    for (int i = 0; i < n; i++) {
        u64 b = (starts[i] + PMM_PAGE_SIZE - 1) & ~(u64)(PMM_PAGE_SIZE - 1);
        u64 e = ends[i] & ~(u64)(PMM_PAGE_SIZE - 1);
        for (u64 addr = b; addr < e; addr += PMM_PAGE_SIZE) {
            u64 idx = addr / PMM_PAGE_SIZE;
            if (idx < pmm_total) pmm_bitmap[idx / 8] &= (u8)~(1 << (idx % 8));
        }
    }

    /* Reserve low memory, kernel, page-table pool, bitmap, HW areas. */
    extern u64 __bss_end;
    u64 kend = ((u64)&__bss_end + PMM_PAGE_SIZE - 1) & ~(u64)(PMM_PAGE_SIZE - 1);
    pmm_reserve_range(0, 0x100000); /* low 1MB */
    pmm_reserve_range(0x100000, kend - 0x100000); /* kernel */
    pmm_reserve_range(0x1800000, 0x400000); /* page table pool */
    pmm_reserve_range(bitmap_addr, bitmap_pages * PMM_PAGE_SIZE);
    extern u64 g_mod_lo, g_mod_hi;
    if (g_mod_hi > g_mod_lo) pmm_reserve_range(g_mod_lo, g_mod_hi - g_mod_lo);

    /* Reserve boot framebuffer/scratch so PMM never hands them to heap/ELF. */
    extern boot_info_t* bootinfo_get(void);
    boot_info_t* bi = bootinfo_get();
    if (bi && bi->fb.addr && bi->fb.pitch && bi->fb.height) {
        pmm_reserve_range(bi->fb.addr, (u64)bi->fb.pitch * bi->fb.height);
    }
    /* drm_scratch is PMM-allocated on demand (drm.c): no reserve needed. */
}

void pmm_init_region(u64 base, u64 size) {
    u64 e = base + size;
    pmm_init_ranges(&base, &e, 1, e);
}

u64 pmm_total_bytes(void) { return pmm_total * PMM_PAGE_SIZE; }
u64 pmm_free_bytes(void) {
    if (!pmm_bitmap) return 0;
    u64 n = 0;
    for (u64 i = 0; i < pmm_total; i++) {
        if (!(pmm_bitmap[i / 8] & (u8)(1 << (i % 8)))) n++;
    }
    return n * PMM_PAGE_SIZE;
}

static int pmm_reclaiming = 0;
extern u64 kcr3_enter(void);
extern void kcr3_exit(u64 old_cr3);
static void* pmm_alloc_page_locked(void) {
    if (!pmm_bitmap) return NULL;
    for (int pass = 0; pass < 4; pass++) {
        u64 flags = mem_lock();
        void* p = NULL;
        for (u64 i = 0; i < pmm_total; i++) {
            u64 idx = (pmm_cursor + i) % pmm_total;
            u64 byte = idx / 8;
            u8 bit = (u8)(1 << (idx % 8));
            if (!(pmm_bitmap[byte] & bit)) {
                pmm_bitmap[byte] |= bit;
                pmm_cursor = (idx + 1) % pmm_total;
                p = (void*)(pmm_base + idx * PMM_PAGE_SIZE);
                break;
            }
        }
        mem_unlock(flags);
        if (p) { extern u64 kcr3_enter(void); extern void kcr3_exit(u64); u64 ko = kcr3_enter(); memset(p, 0, PMM_PAGE_SIZE); kcr3_exit(ko); return p; }
        if (pmm_reclaiming) break;
        int reclaimed = 0;
        pmm_reclaiming = 1;
        if (pass == 0) {
            extern int zram_enabled(void);
            extern u64 sched_current_cr3(void);
            extern int paging_zram_reclaim_process(u64* pml4, u64 max_pages);
            if (zram_enabled()) {
                u64 cr3 = sched_current_cr3();
                if (cr3) {
                    paging_zram_reclaim_process((u64*)cr3, 64);
                    reclaimed = 1;
                }
            }
        }
        if (!reclaimed) {
            extern int sched_oom_kill(void);
            reclaimed = sched_oom_kill();
        }
        pmm_reclaiming = 0;
        if (!reclaimed) break;
    }
    return NULL;
}

/* Contiguous run allocation for kernel stacks (9 pages: 1 guard +
 * 8 usable). Single bitmap scan; one OOM-kill retry like the
 * single-page path. Returned pointer is identity-mapped VA. */
static void* pmm_alloc_pages_locked(u32 n, u64 phys_limit) {
    if (!pmm_bitmap || n == 0) return NULL;
    for (int pass = 0; pass < 2; pass++) {
        u64 flags = mem_lock();
        void* p = NULL;
        for (u64 start = 0; start + n <= pmm_total; start++) {
            u64 idx0 = (pmm_cursor + start) % pmm_total;
            int ok = 1;
            for (u32 k = 0; k < n; k++) {
                u64 idx = idx0 + k;
                if (idx >= pmm_total) { ok = 0; break; }
                if (pmm_base + idx * PMM_PAGE_SIZE >= phys_limit) { ok = 0; break; }
                if (pmm_bitmap[idx / 8] & (u8)(1 << (idx % 8))) { ok = 0; break; }
            }
            if (!ok) continue;
            for (u32 k = 0; k < n; k++) {
                u64 idx = idx0 + k;
                pmm_bitmap[idx / 8] |= (u8)(1 << (idx % 8));
            }
            pmm_cursor = (idx0 + n) % pmm_total;
            p = (void*)(pmm_base + idx0 * PMM_PAGE_SIZE);
            break;
        }
        mem_unlock(flags);
        if (p) { extern u64 kcr3_enter(void); extern void kcr3_exit(u64); u64 ko = kcr3_enter(); memset(p, 0, (u64)n * PMM_PAGE_SIZE); kcr3_exit(ko); return p; }
        if (pmm_reclaiming) break;
        pmm_reclaiming = 1;
        extern int sched_oom_kill(void);
        int reclaimed = sched_oom_kill();
        pmm_reclaiming = 0;
        if (!reclaimed) break;
    }
    return NULL;
}

void* pmm_alloc_pages(u32 n) {
    u64 old = kcr3_enter();
    void* p = pmm_alloc_pages_locked(n, ~0ULL);
    kcr3_exit(old);
    return p;
}

void* pmm_alloc_pages_under(u64 phys_limit, u32 n) {
    u64 old = kcr3_enter();
    void* p = pmm_alloc_pages_locked(n, phys_limit);
    kcr3_exit(old);
    return p;
}

void pmm_free_pages(void* ptr, u32 n) {
    if (!pmm_bitmap || !ptr || n == 0) return;
    u64 flags = mem_lock();
    u64 addr = (u64)ptr;
    if (addr >= pmm_base) {
        u64 idx0 = (addr - pmm_base) / PMM_PAGE_SIZE;
        for (u32 k = 0; k < n && idx0 + k < pmm_total; k++) {
            u64 idx = idx0 + k;
            pmm_bitmap[idx / 8] &= (u8)~(1 << (idx % 8));
        }
    }
    mem_unlock(flags);
}

void* pmm_alloc_page(void) {
    /* memset of the fresh page and reclaim's phys accesses must run
     * under the kernel CR3 identity mapping (see kcr3_enter). */
    u64 old = kcr3_enter();
    void* p = pmm_alloc_page_locked();
    kcr3_exit(old);
    return p;
}

/* Is addr a page the PMM owns?  Guards reclaim walks against bogus PTEs. */
int pmm_page_valid(u64 addr) {
    if (!pmm_bitmap || addr < pmm_base) return 0;
    u64 idx = (addr - pmm_base) / PMM_PAGE_SIZE;
    return idx < pmm_total;
}

void pmm_free_page(void* ptr) {
    if (!pmm_bitmap || !ptr) return;
    u64 flags = mem_lock();
    u64 addr = (u64)ptr;

    if (addr >= pmm_base) {
        u64 idx = (addr - pmm_base) / PMM_PAGE_SIZE;
        if (idx < pmm_total) {
            u64 byte = idx / 8;
            u8 bit = (u8)(1 << (idx % 8));
            pmm_bitmap[byte] &= (u8)~bit;
        }
    }
    mem_unlock(flags);
}

void* kmalloc_aligned(u64 size, u32 alignment) {
    if (alignment < 8) alignment = 8;

    u64 total_size = size + alignment + sizeof(void*);
    void* ptr = kmalloc(total_size);
    if (!ptr) return NULL;

    void** aligned_ptr = (void**)(((u64)ptr + alignment + sizeof(void*)) & ~(alignment - 1));
    aligned_ptr[-1] = ptr;

    return aligned_ptr;
}

void kfree_aligned(void* ptr) {
    if (!ptr) return;
    void** aligned_ptr = (void**)ptr;
    kfree(aligned_ptr[-1]);
}
