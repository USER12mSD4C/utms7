// файл: kernel/memory.h
#ifndef MEMORY_H
#define MEMORY_H

#include "../include/types.h"

typedef struct block_header {
    u64 size;
    struct block_header* next;
    u8 free;
    u8 pad[3];
    u32 magic; /* KMAG64 check: catches adjacent-block header stomps */
    u64 alloc_ra; /* kmalloc caller, for overflow attribution */
} block_header_t;
#define KCANARY 0xCAFEBABECAFEBABEULL
#define KMAGIC 0x4B4D4147u

void memory_init(u64 mem_start, u64 mem_size);
void memory_add_region(u64 base, u64 size);
void* kmalloc(u64 size);
void kfree(void* ptr);
u64 memory_used(void);
u64 memory_free(void);
u64 memory_total(void);
u64 pmm_total_bytes(void);
u64 pmm_free_bytes(void);
void pmm_reserve_range(u64 base, u64 size);
void pmm_init_region(u64 base, u64 size);
void pmm_init_ranges(const u64* starts, const u64* ends, int n, u64 phys_top);
void pmm_bitmap_range(u64* lo, u64* hi);
void* pmm_alloc_page(void);
void pmm_free_page(void* ptr);
void* pmm_alloc_pages(u32 n);
void* pmm_alloc_pages_under(u64 phys_limit, u32 n);
void pmm_free_pages(void* ptr, u32 n);
void* kmalloc_aligned(u64 size, u32 alignment);
void kfree_aligned(void* ptr);
#endif
