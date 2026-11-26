sc.false

const GEM_MAX_BUFFERS = 16;
const GEM_OFFSET_SHIFT = 24;

struct GemBuffer version 1 {
    u64 handle version 1;
    u64 paddr version 1;
    u64 vaddr version 1;
    u64 size version 1;
    u64 token version 1;
    u32 width version 1;
    u32 height version 1;
    u32 bpp version 1;
    u32 pitch version 1;
    u32 used version 1;
    u32 domain version 1;
}

GemBuffer buffers[GEM_MAX_BUFFERS];
u64 next_handle = 1;

extern fn gem_backing_alloc(u64 size, u64* paddr*o, u64* vaddr*o, u64* token*o) -> u64;
extern fn gem_backing_free(u64 token);
extern fn gem_backing_alloc_domain(u64 size, u64* paddr*o, u64* vaddr*o, u64* token*o, u64 domain) -> u64;
extern fn gem_backing_free_domain(u64 token, u64 domain);

fn gem_init() -> u64 {
    for (u64 i = 0; i < GEM_MAX_BUFFERS; i++) {
        buffers[i].used = 0;
        buffers[i].handle = 0;
        buffers[i].paddr = 0;
        buffers[i].vaddr = 0;
        buffers[i].size = 0;
        buffers[i].token = 0;
        buffers[i].domain = 0;
    }
    next_handle = 1;
    return(0);
}

fn gem_create_dumb(u64* handle*o, u32 width, u32 height, u32 bpp,
                   u32* pitch*o, u64* size*o, u64* vaddr*o, u64* paddr*o) -> u64 {
    if (width == 0 || height == 0) {
        return(1);
    }

    u64 cpp = (u64)(bpp / 8);
    if (cpp == 0) {
        cpp = 1;
    }

    u64 slot = GEM_MAX_BUFFERS;
    for (u64 i = 0; i < GEM_MAX_BUFFERS; i++) {
        if (buffers[i].used == 0) {
            slot = i;
            break;
        }
    }
    if (slot == GEM_MAX_BUFFERS) {
        return(2);
    }

    u64 raw_pitch = (u64)width * cpp;
    u64 aligned_pitch = (raw_pitch + 3) & ~3;
    u64 raw_size = aligned_pitch * (u64)height;
    u64 alloc_size = (raw_size + 4095) & ~4095;

    u64 phys = 0;
    u64 virt = 0;
    u64 token = 0;
    if (gem_backing_alloc_domain(alloc_size, phys*adr, virt*adr, token*adr, 0) != 0) {
        return(3);
    }

    GemBuffer* b = buffers[slot]*adr;
    b->handle = next_handle;
    next_handle++;
    b->paddr = phys;
    b->vaddr = virt;
    b->size = alloc_size;
    b->token = token;
    b->width = width;
    b->height = height;
    b->bpp = bpp;
    b->pitch = (u32)aligned_pitch;
    b->used = 1;
    b->domain = 0;

    handle = b->handle;
    pitch = b->pitch;
    size = b->size;
    vaddr = b->vaddr;
    paddr = b->paddr;
    return(0);
}

fn gem_lookup(u32 h, u64* paddr*o, u64* vaddr*o, u32* pitch*o, u64* size*o) -> u64 {
    for (u64 i = 0; i < GEM_MAX_BUFFERS; i++) {
        if (buffers[i].used != 0 && buffers[i].handle == (u64)h) {
            paddr = buffers[i].paddr;
            vaddr = buffers[i].vaddr;
            pitch = buffers[i].pitch;
            size = buffers[i].size;
            return(0);
        }
    }
    return(1);
}

fn gem_destroy(u32 h) -> u64 {
    for (u64 i = 0; i < GEM_MAX_BUFFERS; i++) {
        if (buffers[i].used != 0 && buffers[i].handle == (u64)h) {
            gem_backing_free_domain(buffers[i].token, (u64)buffers[i].domain);
            buffers[i].used = 0;
            buffers[i].handle = 0;
            buffers[i].paddr = 0;
            buffers[i].vaddr = 0;
            buffers[i].size = 0;
            buffers[i].token = 0;
            buffers[i].domain = 0;
            return(0);
        }
    }
    return(1);
}

fn gem_mmap_offset(u32 h) -> u64 {
    u64 value = (u64)h;
    return(value << GEM_OFFSET_SHIFT);
}

fn gem_handle_from_offset(u64 offset) -> u32 {
    return((u32)(offset >> GEM_OFFSET_SHIFT));
}
