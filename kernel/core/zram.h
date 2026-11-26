#ifndef UTMS_ZRAM_H
#define UTMS_ZRAM_H
#include "../../include/types.h"

typedef struct {
    u64 stored_bytes;
    u64 orig_bytes;
    u64 slots_used;
    u64 slots_max;
    u64 compress_ops;
    u64 decompress_ops;
    u64 reclaim_pages;
    u64 fault_pages;
    u64 raw_pages;
    u64 fail_alloc;
} zram_stats_t;

int zram_init(u64 max_bytes);
int zram_enabled(void);
u64 zram_compress_page(u64 phys, u64* out_slot);
int zram_decompress_page(u64 slot, u64 phys);
void zram_free_slot(u64 slot);
void zram_stats(u64* used, u64* orig, u64* slots);
void zram_get_stats(zram_stats_t* out);
void zram_stat_inc_reclaim(void);
void zram_stat_inc_fault(void);

#endif
