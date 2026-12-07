sc.false

extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_load_u16(u64 addr) -> u16;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_load_u64(u64 addr) -> u64;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_store_u16(u64 addr, u16 val) -> u64;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;

const BOOT_FB_NONE = 0;
const BOOT_FB_RGB = 1;
const BOOT_FB_INDEXED = 2;
const BOOT_FB_TEXT = 3;

const MULTIBOOT2_TAG_END = 0;
const MULTIBOOT2_TAG_CMDLINE = 1;
const MULTIBOOT2_TAG_MMAP = 6;
const MULTIBOOT2_TAG_FRAMEBUFFER = 8;

sect.shared
u8 boot_info_buf[72];
EOS

fn bi_base() -> u64 { return(shared:boot_info_buf*adr); }

fn clear_info() -> u64 {
    u64 i = 0;
    while (i < 72) { mem_store_u8(bi_base() + i, 0); i = i + 1; }
    mem_store_u32(bi_base(), BOOT_FB_NONE);
    return(0);
}

fn parse_fb_tag(u64 tag) -> u64 {
    u64 addr = mem_load_u64(tag + 8);
    u32 pitch = mem_load_u32(tag + 16);
    u32 width = mem_load_u32(tag + 20);
    u32 height = mem_load_u32(tag + 24);
    u8 bpp = mem_load_u8(tag + 28);
    u8 fbtype = mem_load_u8(tag + 29);
    if (addr == 0) { return(0); }
    if (width == 0) { return(0); }
    if (height == 0) { return(0); }
    if (pitch == 0) { return(0); }

    mem_store_u64(bi_base() + 8, addr);
    mem_store_u32(bi_base() + 16, width);
    mem_store_u32(bi_base() + 20, height);
    mem_store_u32(bi_base() + 24, pitch);
    u32 bpp32 = (u32)bpp;
    if (bpp32 == 0) { bpp32 = 32; }
    mem_store_u32(bi_base() + 28, bpp32);

    if (fbtype == 2) { mem_store_u32(bi_base(), BOOT_FB_TEXT); return(0); }
    if (fbtype == 0) { mem_store_u32(bi_base(), BOOT_FB_INDEXED); return(0); }
    mem_store_u32(bi_base(), BOOT_FB_RGB);
    if (fbtype == 1) {
        u64 masks = tag + 32;
        mem_store_u8(bi_base() + 32, mem_load_u8(masks));
        mem_store_u8(bi_base() + 33, mem_load_u8(masks + 1));
        mem_store_u8(bi_base() + 34, mem_load_u8(masks + 2));
        mem_store_u8(bi_base() + 35, mem_load_u8(masks + 3));
        mem_store_u8(bi_base() + 36, mem_load_u8(masks + 4));
        mem_store_u8(bi_base() + 37, mem_load_u8(masks + 5));
    }
    return(0);
}

export fn bootinfo_parse_multiboot2(u64 mbi) -> u64 {
    clear_info();
    if (mbi == 0) { return(0); }
    u64 ptr = mbi + 8;
    while (1) {
        u32 tag_type = mem_load_u32(ptr);
        u32 size = mem_load_u32(ptr + 4);
        if (tag_type == MULTIBOOT2_TAG_END) { return(0); }
        if (size == 0) { return(0); }
        if (tag_type == MULTIBOOT2_TAG_FRAMEBUFFER) { parse_fb_tag(ptr); }
        if (tag_type == MULTIBOOT2_TAG_CMDLINE) { mem_store_u64(bi_base() + 64, ptr + 8); }
        if (tag_type == MULTIBOOT2_TAG_MMAP) {
            mem_store_u64(bi_base() + 48, ptr + 8);
            mem_store_u32(bi_base() + 56, size - 8);
        }
        u64 adv = (((u64)size + 7) & (~(u64)7));
        ptr = ptr + adv;
    }
    return(0);
}

export fn bootinfo_parse_bare() -> u64 {
    clear_info();
    return(0);
}

export fn bootinfo_get() -> u64 {
    return(bi_base());
}
