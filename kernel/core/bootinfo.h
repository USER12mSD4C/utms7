#ifndef BOOTINFO_H
#define BOOTINFO_H

#include "../../include/types.h"

/* Bootloader-neutral description of the handoff.  Multiboot2 (GRUB, Limine
 * in MB2 mode) is the first producer; a native Limine or bare-handoff
 * producer can be added without touching the display code. */
typedef enum {
    BOOT_FB_NONE = 0,
    BOOT_FB_RGB,
    BOOT_FB_INDEXED,
    BOOT_FB_TEXT,
} boot_fb_type_t;

typedef struct {
    boot_fb_type_t type;
    u64 addr;
    u32 width;
    u32 height;
    u32 pitch;
    u32 bpp;
    u8 red_pos;
    u8 red_size;
    u8 green_pos;
    u8 green_size;
    u8 blue_pos;
    u8 blue_size;
} boot_fb_t;

typedef struct {
    boot_fb_t fb;
    u64 mmap_addr;
    u32 mmap_size;
    const char* cmdline;
} boot_info_t;

void bootinfo_parse_multiboot2(u64 mbi);
void bootinfo_parse_bare(void);
boot_info_t* bootinfo_get(void);

#endif
