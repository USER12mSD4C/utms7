#include "bootinfo.h"
#include "../../include/multiboot2.h"

static boot_info_t info;

static void parse_fb_tag(u8* tag) {
    multiboot2_tag_framebuffer_t* fb = (multiboot2_tag_framebuffer_t*)tag;
    if (!fb->framebuffer_addr || !fb->framebuffer_width ||
        !fb->framebuffer_height || !fb->framebuffer_pitch) {
        return;
    }

    info.fb.addr   = fb->framebuffer_addr;
    info.fb.width  = fb->framebuffer_width;
    info.fb.height = fb->framebuffer_height;
    info.fb.pitch  = fb->framebuffer_pitch;
    info.fb.bpp    = fb->framebuffer_bpp ? fb->framebuffer_bpp : 32;

    /* framebuffer_type: 0 = indexed, 1 = RGB, 2 = EGA text */
    if (fb->framebuffer_type == 2) {
        info.fb.type = BOOT_FB_TEXT;
        return;
    }
    if (fb->framebuffer_type == 0) {
        info.fb.type = BOOT_FB_INDEXED;
        return;
    }

    info.fb.type = BOOT_FB_RGB;
    /* RGB type appends six byte fields after the common header. */
    if (fb->framebuffer_type == 1) {
        u8* masks = tag + sizeof(multiboot2_tag_framebuffer_t);
        info.fb.red_size   = masks[0];
        info.fb.red_pos    = masks[1];
        info.fb.green_size = masks[2];
        info.fb.green_pos  = masks[3];
        info.fb.blue_size  = masks[4];
        info.fb.blue_pos   = masks[5];
        /* Our console renderer emits 0xAARRGGBB words.  If the firmware uses
         * a different channel order, normalise it here later. */
    }
}

void bootinfo_parse_multiboot2(u64 mbi) {
    info.fb.type = BOOT_FB_NONE;
    info.mmap_addr = 0;
    info.mmap_size = 0;
    info.cmdline = 0;
    if (!mbi) return;

    u8* ptr = (u8*)(mbi + 8);
    while (1) {
        u32 type = *(u32*)ptr;
        u32 size = *(u32*)(ptr + 4);
        if (type == MULTIBOOT2_TAG_END || size == 0) break;
        if (type == MULTIBOOT2_TAG_FRAMEBUFFER) {
            parse_fb_tag(ptr);
        } else if (type == MULTIBOOT2_TAG_CMDLINE) {
            info.cmdline = (const char*)(ptr + 8);
        } else if (type == MULTIBOOT2_TAG_MMAP) {
            info.mmap_addr = (u64)(ptr + 8);
            info.mmap_size = size - 8;
        }
        ptr += (size + 7) & ~7;
    }
}

void bootinfo_parse_bare(void) {
    info.fb.type = BOOT_FB_NONE;
    info.mmap_addr = 0;
    info.mmap_size = 0;
    info.cmdline = 0;
}

boot_info_t* bootinfo_get(void) {
    return &info;
}
