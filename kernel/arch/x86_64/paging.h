// kernel/paging.h
#ifndef PAGING_H
#define PAGING_H

#include "../include/types.h"

#define PAGE_PRESENT    (1ULL << 0)
#define PAGE_WRITABLE   (1ULL << 1)
#define PAGE_USER       (1ULL << 2)
#define PAGE_HUGE       (1ULL << 7)
#define PAGE_ZRAM       (1ULL << 9)  /* software: non-present page stored in zram */
#define PAGE_ZRAMABLE   (1ULL << 10) /* software: present anonymous page eligible for zram */
#define PAGE_NX         (1ULL << 63) /* no-execute, requires EFER.NXE */
#define PTE_ADDR_MASK   0x000FFFFFFFFFF000ULL /* physical address bits in a PTE (clears NX/software bits) */

#define ZRAM_PTE_SLOT(pte) (((pte) >> 12) & 0xFFFFFFFFFULL)

int paging_init(void);
void paging_identity_extend(u64 limit);

int paging_map(u64 phys_addr, u64 virt_addr, u64 flags);
int paging_map_range(u64 phys_start, u64 virt_start, u64 size, u64 flags);
void mmio_register(u64 base, u64 len);
void paging_enable(void);

u64* create_address_space(void);
void free_address_space(u64* pml4);
int paging_map_for_process(u64* pml4, u64 phys_addr, u64 virt_addr, u64 flags);
int paging_map_huge_for_process(u64* pml4, u64 phys_addr, u64 virt_addr, u64 flags);
u64* copy_address_space(u64* src_pml4);
u64 paging_virt_to_phys_for(u64* pml4_ptr, u64 virt_addr);
int paging_unmap_for_process(u64* pml4, u64 virt_addr);
void paging_free_user_range(u64* pml4, u64 virt, u64 pages);
void paging_unmap_range(u64* pml4, u64 virt, u64 pages);
int paging_range_free(u64* pml4, u64 virt, u64 pages);
int paging_zram_reclaim_process(u64* pml4, u64 max_pages);
int paging_zram_fault(u64* pml4, u64 fault_addr);
u64 paging_count_user_pages(u64* pml4);

#endif

u64 kcr3_enter(void);
void kcr3_exit(u64 old_cr3);
