sc.false

// ZRAM page compressor store. Wand-compiled kernel module.
// Uses LZ4 block codec; stores compressed pages in kmalloc buffers.

extern fn kmalloc(u64 size) -> u8*;
extern fn kfree(u8* ptr) -> u64;
extern fn memset(u8* dst, i32 c, u64 n) -> u8*;
extern fn memcpy(u8* dst, u8* src, u64 n) -> u8*;
extern fn lz4_compress(u8* src, i32 src_size, u8* dst, i32 dst_cap) -> i32;
extern fn lz4_decompress_safe(u8* src, i32 src_size, u8* dst, i32 dst_cap) -> i32;
extern fn print(u8* s) -> u64;
extern fn printnum(u64 n) -> u64;
extern fn zram_lock() -> u64;
extern fn zram_unlock() -> u64;

const ZRAM_MAX_SLOTS = 65536;
const ZRAM_CHUNK = 4096;
const ZRAM_RAW_MARKER = 65535;

struct ZramSlot {
    u8* data;
    u16 size;
    u16 pad;
}

struct ZramState {
    ZramSlot[65536] slots;
    u32[65536] free_stack;
    u32 free_top;
    u32 watermark;
    u64 used;
    u64 orig;
    u64 slot_count;
    u64 compress_ops;
    u64 decompress_ops;
    u64 reclaim_pages;
    u64 fault_pages;
    u64 raw_pages;
    u64 fail_alloc;
    u32 ready;
}

u8[4352] zram_tmp;
u64 zram_free_top = 0;
u64 zram_watermark = 0;
u64 zram_used = 0;
u64 zram_orig = 0;
u32 zram_slot_count = 0;
ZramSlot* zram_slots = 0;
u32* zram_free_stack = 0;
u64 zram_compress_ops = 0;
u64 zram_decompress_ops = 0;
u64 zram_reclaim_pages = 0;
u64 zram_fault_pages = 0;
u64 zram_raw_pages = 0;
u64 zram_fail_alloc = 0;
u32 zram_ready = 0;

fn zr_lock() -> u64 { zram_lock(); return(0); }
fn zr_unlock() -> u64 { zram_unlock(); return(0); }

// Slot table and free stack are allocated on first use so an idle zram
// costs no RAM.  sizeof(ZramSlot) is 16 (8-byte data, u16 size, u16 pad).
fn slots_ensure() -> u32 {
    if (zram_slots == 0) { zram_slots = (ZramSlot*)kmalloc(ZRAM_MAX_SLOTS * 16); }
    if (zram_free_stack == 0) { zram_free_stack = (u32*)kmalloc(ZRAM_MAX_SLOTS * 4); }
    if (zram_slots == 0 || zram_free_stack == 0) { return(0); }
    return(1);
}

export fn zram_init(u64 max_bytes) -> i32 {
    max_bytes = max_bytes;
    zram_free_top = 0; zram_watermark = 0;
    zram_used = 0; zram_orig = 0; zram_slot_count = 0;
    zram_compress_ops = 0; zram_decompress_ops = 0; zram_reclaim_pages = 0;
    zram_fault_pages = 0; zram_raw_pages = 0; zram_fail_alloc = 0; zram_ready = 1;
    print("[zram] initialized slots="); printnum(ZRAM_MAX_SLOTS); print("\n");
    return(0);
}

export fn zram_enabled() -> i32 { return((i32)zram_ready); }

fn alloc_slot_locked() -> u32 {
    if (slots_ensure() == 0) { return(0xFFFFFFFF); }
    if (zram_free_top > 0) { zram_free_top = zram_free_top - 1; return(zram_free_stack[zram_free_top]); }
    if (zram_watermark < ZRAM_MAX_SLOTS) {
        u32 idx = zram_watermark; zram_watermark = zram_watermark + 1;
        zram_slots[idx].data = (u8*)0; zram_slots[idx].size = 0; return(idx);
    }
    return(0xFFFFFFFF);
}

fn release_slot_locked(u32 idx) -> u64 {
    if (idx >= ZRAM_MAX_SLOTS) { return(0); }
    if (slots_ensure() == 0) { return(0); }
    if (zram_slots[idx].data == 0 && zram_slots[idx].size == 0) { return(0); }
    if (zram_slots[idx].data != 0) {
        u64 bsz = ZRAM_CHUNK;
        if (zram_slots[idx].size != ZRAM_RAW_MARKER) { bsz = (u64)zram_slots[idx].size; }
        if (zram_used >= bsz) { zram_used = zram_used - bsz; }
        kfree(zram_slots[idx].data);
    }
    if (zram_slots[idx].size == ZRAM_RAW_MARKER && zram_raw_pages > 0) { zram_raw_pages = zram_raw_pages - 1; }
    zram_slots[idx].data = (u8*)0;
    zram_slots[idx].size = 0;
    if (zram_slot_count > 0) { zram_slot_count = zram_slot_count - 1; }
    if (zram_orig >= ZRAM_CHUNK) { zram_orig = zram_orig - ZRAM_CHUNK; }
    if (zram_free_top < ZRAM_MAX_SLOTS) { zram_free_stack[zram_free_top] = idx; zram_free_top = zram_free_top + 1; }
    return(0);
}

export fn zram_compress_page(u64 phys, u64* out_slot) -> u64 {
    if (zram_ready == 0 || out_slot == 0) { return(0); }
    // Hold zr_lock across compress+install: scratch buffers are static,
    // and the raw path reads phys under lock so the page cannot be
    // reclaimed/reused between the lz4 pass and the memcpy.
    zr_lock();
    i32 csz = lz4_compress((u8*)phys, ZRAM_CHUNK, (u8*)zram_tmp, 4352);
    u32 idx = alloc_slot_locked();
    if (idx == 0xFFFFFFFF) { zram_fail_alloc = zram_fail_alloc + 1; zr_unlock(); return(0); }

    u32 store_raw = 0;
    if (csz <= 0 || csz >= ZRAM_CHUNK - 128) { store_raw = 1; }
    u16 store_size = (u16)csz;
    u64 store_bytes = (u64)csz;
    u8* src = (u8*)zram_tmp;
    if (store_raw != 0) { store_size = ZRAM_RAW_MARKER; store_bytes = ZRAM_CHUNK; src = (u8*)phys; }

    u8* buf = kmalloc(store_bytes);
    if (buf == 0) {
        zram_fail_alloc = zram_fail_alloc + 1;
        if (zram_free_top < ZRAM_MAX_SLOTS) { zram_free_stack[zram_free_top] = idx; zram_free_top = zram_free_top + 1; }
        zr_unlock();
        return(0);
    }
    memcpy(buf, src, store_bytes);

    if (zram_slots[idx].data != 0 || zram_slots[idx].size != 0) {
        release_slot_locked(idx); zram_fail_alloc = zram_fail_alloc + 1; zr_unlock(); kfree(buf); return(0);
    }
    zram_slots[idx].data = buf;
    zram_slots[idx].size = store_size;
    zram_used = zram_used + store_bytes;
    zram_orig = zram_orig + ZRAM_CHUNK;
    zram_slot_count = zram_slot_count + 1;
    zram_compress_ops = zram_compress_ops + 1;
    if (store_raw != 0) { zram_raw_pages = zram_raw_pages + 1; }
    out_slot[0] = (u64)idx;
    zr_unlock();
    return(store_bytes);
}

export fn zram_decompress_page(u64 slot, u64 phys) -> i32 {
    if (zram_ready == 0 || slot >= ZRAM_MAX_SLOTS) { return(-1); }
    zr_lock();
    u8* data = zram_slots[slot].data;
    u16 size = zram_slots[slot].size;
    u8* src = 0;
    u64 bsz = ZRAM_CHUNK;
    if (size != ZRAM_RAW_MARKER) { bsz = (u64)size; }
    if (data != 0 && size != 0) {
        src = kmalloc(bsz);
        if (src != 0) { memcpy(src, data, bsz); }
    }
    zr_unlock();
    if (src == 0) { return(-1); }
    i32 ok = 0;
    if (size == ZRAM_RAW_MARKER) { memcpy((u8*)phys, src, ZRAM_CHUNK); ok = 1; }
    else { i32 r = lz4_decompress_safe(src, (i32)size, (u8*)phys, ZRAM_CHUNK); if (r == ZRAM_CHUNK) { ok = 1; } }
    kfree(src);
    if (ok != 0) { zr_lock(); zram_decompress_ops = zram_decompress_ops + 1; zr_unlock(); }
    if (ok != 0) { return(0); }
    return(-1);
}

export fn zram_free_slot(u64 slot) -> u64 {
    if (zram_ready == 0 || slot >= ZRAM_MAX_SLOTS) { return(0); }
    zr_lock(); release_slot_locked((u32)slot); zr_unlock();
    return(0);
}

export fn zram_stats(u64* used, u64* orig, u64* slots) -> u64 {
    zr_lock();
    if (used != 0) { used[0] = zram_used; }
    if (orig != 0) { orig[0] = zram_orig; }
    if (slots != 0) { slots[0] = zram_slot_count; }
    zr_unlock();
    return(0);
}

export fn zram_get_stats(u8* out) -> u64 {
    if (out == 0) { return(0); }
    u64* o = (u64*)out;
    zr_lock();
    o[0] = zram_used; o[1] = zram_orig; o[2] = zram_slot_count; o[3] = ZRAM_MAX_SLOTS;
    o[4] = zram_compress_ops; o[5] = zram_decompress_ops; o[6] = zram_reclaim_pages;
    o[7] = zram_fault_pages; o[8] = zram_raw_pages; o[9] = zram_fail_alloc;
    zr_unlock();
    return(0);
}

export fn zram_stat_inc_reclaim() -> u64 { zr_lock(); zram_reclaim_pages = zram_reclaim_pages + 1; zr_unlock(); return(0); }
export fn zram_stat_inc_fault() -> u64 { zr_lock(); zram_fault_pages = zram_fault_pages + 1; zr_unlock(); return(0); }
