sc.false

# ZRAM page compressor store. Wand-compiled kernel module.
# Uses LZ4 block codec; stores compressed pages in kmalloc buffers.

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

static ZramState zram;

fn zr_lock() -> u64 { zram_lock(); return(0); }
fn zr_unlock() -> u64 { zram_unlock(); return(0); }

export fn zram_init(u64 max_bytes) -> i32 {
    max_bytes = max_bytes;
    zram.free_top = 0; zram.watermark = 0;
    zram.used = 0; zram.orig = 0; zram.slot_count = 0;
    zram.compress_ops = 0; zram.decompress_ops = 0; zram.reclaim_pages = 0;
    zram.fault_pages = 0; zram.raw_pages = 0; zram.fail_alloc = 0; zram.ready = 1;
    print("[zram] initialized slots="); printnum(ZRAM_MAX_SLOTS); print("\n");
    return(0);
}

export fn zram_enabled() -> i32 { return((i32)zram.ready); }

fn alloc_slot_locked() -> u32 {
    if (zram.free_top > 0) { zram.free_top = zram.free_top - 1; return(zram.free_stack[zram.free_top]); }
    if (zram.watermark < ZRAM_MAX_SLOTS) {
        u32 idx = zram.watermark; zram.watermark = zram.watermark + 1;
        zram.slots[idx].data = (u8*)0; zram.slots[idx].size = 0; return(idx);
    }
    return(0xFFFFFFFF);
}

fn release_slot_locked(u32 idx) -> u64 {
    if (idx >= ZRAM_MAX_SLOTS) { return(0); }
    if (zram.slots[idx].data == 0 && zram.slots[idx].size == 0) { return(0); }
    if (zram.slots[idx].data != 0) {
        u64 bsz = ZRAM_CHUNK;
        if (zram.slots[idx].size != ZRAM_RAW_MARKER) { bsz = (u64)zram.slots[idx].size; }
        if (zram.used >= bsz) { zram.used = zram.used - bsz; }
        kfree(zram.slots[idx].data);
    }
    if (zram.slots[idx].size == ZRAM_RAW_MARKER && zram.raw_pages > 0) { zram.raw_pages = zram.raw_pages - 1; }
    zram.slots[idx].data = (u8*)0;
    zram.slots[idx].size = 0;
    if (zram.slot_count > 0) { zram.slot_count = zram.slot_count - 1; }
    if (zram.orig >= ZRAM_CHUNK) { zram.orig = zram.orig - ZRAM_CHUNK; }
    if (zram.free_top < ZRAM_MAX_SLOTS) { zram.free_stack[zram.free_top] = idx; zram.free_top = zram.free_top + 1; }
    return(0);
}

export fn zram_compress_page(u64 phys, u64* out_slot) -> u64 {
    if (zram.ready == 0 || out_slot == 0) { return(0); }
    u8[4352] tmp;
    i32 csz = lz4_compress((u8*)phys, ZRAM_CHUNK, (u8*)tmp, 4352);
    zr_lock();
    u32 idx = alloc_slot_locked();
    if (idx == 0xFFFFFFFF) { zram.fail_alloc = zram.fail_alloc + 1; zr_unlock(); return(0); }
    zr_unlock();

    u32 store_raw = 0;
    if (csz <= 0 || csz >= ZRAM_CHUNK - 128) { store_raw = 1; }
    u16 store_size = (u16)csz;
    u64 store_bytes = (u64)csz;
    u8* src = (u8*)tmp;
    if (store_raw != 0) { store_size = ZRAM_RAW_MARKER; store_bytes = ZRAM_CHUNK; src = (u8*)phys; }

    u8* buf = kmalloc(store_bytes);
    if (buf == 0) {
        zr_lock(); zram.fail_alloc = zram.fail_alloc + 1;
        if (zram.free_top < ZRAM_MAX_SLOTS) { zram.free_stack[zram.free_top] = idx; zram.free_top = zram.free_top + 1; }
        zr_unlock();
        return(0);
    }
    memcpy(buf, src, store_bytes);

    zr_lock();
    if (zram.slots[idx].data != 0 || zram.slots[idx].size != 0) {
        release_slot_locked(idx); zram.fail_alloc = zram.fail_alloc + 1; zr_unlock(); kfree(buf); return(0);
    }
    zram.slots[idx].data = buf;
    zram.slots[idx].size = store_size;
    zram.used = zram.used + store_bytes;
    zram.orig = zram.orig + ZRAM_CHUNK;
    zram.slot_count = zram.slot_count + 1;
    zram.compress_ops = zram.compress_ops + 1;
    if (store_raw != 0) { zram.raw_pages = zram.raw_pages + 1; }
    out_slot[0] = (u64)idx;
    zr_unlock();
    return(store_bytes);
}

export fn zram_decompress_page(u64 slot, u64 phys) -> i32 {
    if (zram.ready == 0 || slot >= ZRAM_MAX_SLOTS) { return(-1); }
    zr_lock();
    u8* data = zram.slots[slot].data;
    u16 size = zram.slots[slot].size;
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
    if (ok != 0) { zr_lock(); zram.decompress_ops = zram.decompress_ops + 1; zr_unlock(); }
    if (ok != 0) { return(0); }
    return(-1);
}

export fn zram_free_slot(u64 slot) -> u64 {
    if (zram.ready == 0 || slot >= ZRAM_MAX_SLOTS) { return(0); }
    zr_lock(); release_slot_locked((u32)slot); zr_unlock();
    return(0);
}

export fn zram_stats(u64* used, u64* orig, u64* slots) -> u64 {
    zr_lock();
    if (used != 0) { used[0] = zram.used; }
    if (orig != 0) { orig[0] = zram.orig; }
    if (slots != 0) { slots[0] = zram.slot_count; }
    zr_unlock();
    return(0);
}

export fn zram_get_stats(u8* out) -> u64 {
    if (out == 0) { return(0); }
    u64* o = (u64*)out;
    zr_lock();
    o[0] = zram.used; o[1] = zram.orig; o[2] = zram.slot_count; o[3] = ZRAM_MAX_SLOTS;
    o[4] = zram.compress_ops; o[5] = zram.decompress_ops; o[6] = zram.reclaim_pages;
    o[7] = zram.fault_pages; o[8] = zram.raw_pages; o[9] = zram.fail_alloc;
    zr_unlock();
    return(0);
}

export fn zram_stat_inc_reclaim() -> u64 { zr_lock(); zram.reclaim_pages = zram.reclaim_pages + 1; zr_unlock(); return(0); }
export fn zram_stat_inc_fault() -> u64 { zr_lock(); zram.fault_pages = zram.fault_pages + 1; zr_unlock(); return(0); }
