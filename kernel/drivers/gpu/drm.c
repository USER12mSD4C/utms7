// drivers/drm.c

#include "drm.h"
#include "../input/mouse.h"
#include "../../../include/string.h"
#include "../../../include/font.h"
#include "../../../include/multiboot2.h"
#include "../../../include/io.h"
#include "../../arch/x86_64/paging.h"
#include "../../core/memory.h"
extern u64 sched_uptime_ms(void);
#include "../../core/bootinfo.h"
#include "gem.h"
#include "i915.h"
#include "../input/keyboard.h"

/* Capability lookup lives in Wand: kernel/drivers/gpu/drm_caps.w */
extern u64 drm_cap_value(u64 cap);

/* Numeric UAPI field assembly lives in Wand: drm_uapi.w */
extern u64 drm_fill_resources(void* r, u64 maxw, u64 maxh);
extern u64 drm_fill_connector(void* c, u64 mode_count, u64 connected);
extern u64 drm_fill_plane(void* p, u64 crtc_id, u64 fb_id);
extern u64 drm_fill_plane_res(void* p);
extern u64 drm_plane_format(u64 index);
extern u64 drm_page_flip_valid(u64 crtc_id, u64 fb_id);
extern u64 drm_vblank_sequence(u64 type, u64 requested);

/* Large enough for common laptop LVDS panels (up to 1920x1200).  Plane A
 * scans this with the stride and source size taken from the BIOS mode, so the
 * scratch buffer must be wider than the panel or rows will overlap.
 *
 * MUST be page-aligned: i915_gtt_bind() maps whole physical pages, and the
 * plane starts reading at the beginning of the first mapped page.  If the CPU
 * writes start mid-page, the displayed image is shifted by that byte offset
 * and every scanline looks torn. */
/* Fallback framebuffer allocated from the PMM on first use (was a
 * 9.1 MiB static BSS array - the kernel must stay under 4 MiB). */
static u32* drm_scratch_ptr = NULL;

/* Console framebuffers must not live in the low virtual range where Linux
 * ET_EXEC binaries are loaded (0x400000+).  Syscalls run on the user's CR3,
 * so a low framebuffer pointer would be translated through the user page
 * tables and overwrite user code.  Map the framebuffer in PML4[256], which
 * create_address_space() copies into every process. */
#define CONS_CELL_W 8
#define DRM_FB_VBASE 0xFFFF800000000000ULL

static void drm_use_scratch(void) {
    if (!drm_scratch_ptr) {
        u64 bytes = 1920ULL * 1200 * 4;
        drm_scratch_ptr = (u32*)pmm_alloc_pages((u32)((bytes + 4095) / 4096));
        if (!drm_scratch_ptr) return;
    }
    drm_set_framebuffer((u64)drm_scratch_ptr, 1920, 1200, 1920 * 4, 32);
}

drm_device_t drm_dev;
volatile int drm_fb_dirty = 0;

void (*drm_flush_hook)(void);
u32 drm_dirty_x0 = 0xFFFFFFFFu;
u32 drm_dirty_y0 = 0xFFFFFFFFu;
u32 drm_dirty_x1 = 0;
u32 drm_dirty_y1 = 0;

static void drm_clflush_range(u64 start, u64 len) {
    __asm__ volatile("mfence" ::: "memory");
    for (u64 a = start & ~63ULL; a < start + len; a += 64) {
        __asm__ volatile("clflush (%0)" :: "r"(a) : "memory");
    }
    __asm__ volatile("mfence" ::: "memory");
}


static void drm_sync_legacy(void){
    if (drm_dev.crtc_count>0) drm_dev.crtc = drm_dev.crtcs[0];
    if (drm_dev.connector_count>0) drm_dev.connector = drm_dev.connectors[0];
}
static void drm_default_flush(void) {
    if (!drm_dev.initialized) return;
    drm_framebuffer_t* fb = &drm_dev.primary_fb;
    if (!fb->vaddr || !fb->size) return;
    if (drm_dirty_x0 == 0xFFFFFFFFu || drm_dirty_x1 < drm_dirty_x0 || drm_dirty_y1 < drm_dirty_y0) {
        drm_fb_dirty = 0;
        return;
    }
    u32 x0 = drm_dirty_x0 * CONS_CELL_W;
    u32 x1 = (drm_dirty_x1 + 1) * CONS_CELL_W;
    u32 y0 = drm_dirty_y0 * 8;
    u32 y1 = (drm_dirty_y1 + 1) * 8;
    if (x1 > fb->width) x1 = fb->width;
    if (y1 > fb->height) y1 = fb->height;
    u32 bpp = fb->bpp ? fb->bpp : 32;
    u32 bytes_per_px = bpp / 8;
    for (u32 y = y0; y < y1; y++) {
        u64 start = (u64)fb->vaddr + (u64)y * fb->pitch + (u64)x0 * bytes_per_px;
        u64 len = (u64)(x1 - x0) * bytes_per_px;
        drm_clflush_range(start, len);
    }
    drm_dirty_x0 = 0xFFFFFFFFu;
    drm_dirty_y0 = 0xFFFFFFFFu;
    drm_dirty_x1 = 0;
    drm_dirty_y1 = 0;
    drm_fb_dirty = 0;
}

/* Minimal VGA text mirror.  The kernel console normally draws into the offscreen
 * drm_scratch buffer, which is invisible until i915 modeset succeeds.  Mirroring
 * printable characters to the legacy 80x25 text buffer gives us a visible boot
 * trace on real hardware even when native display bring-up fails.  The kernel
 * entry stubs identity-map the first 1 GB, so 0xB8000 is always accessible. */
#define VGA_TEXT_BASE 0xB8000ULL
#define VGA_COLS 80
#define VGA_ROWS 25
static u32 vga_col = 0;
static u32 vga_row = 0;
static u8  vga_attr = 0x0F;

static void vga_text_scroll(void) {
    volatile u16* vga = (volatile u16*)VGA_TEXT_BASE;
    for (u32 r = 1; r < VGA_ROWS; r++) {
        for (u32 c = 0; c < VGA_COLS; c++) {
            vga[(r - 1) * VGA_COLS + c] = vga[r * VGA_COLS + c];
        }
    }
    for (u32 c = 0; c < VGA_COLS; c++) {
        vga[(VGA_ROWS - 1) * VGA_COLS + c] = (u16)(0x0700 | ' ');
    }
    vga_row = VGA_ROWS - 1;
}

static void vga_text_clear(void) {
    volatile u16* vga = (volatile u16*)VGA_TEXT_BASE;
    for (u32 i = 0; i < VGA_COLS * VGA_ROWS; i++) {
        vga[i] = (u16)(0x0700 | ' ');
    }
    vga_col = 0;
    vga_row = 0;
}

static void vga_text_putchar(char c) {
    volatile u16* vga = (volatile u16*)VGA_TEXT_BASE;
    if (c == '\r') { vga_col = 0; return; }
    if (c == '\n') {
        vga_col = 0;
        if (++vga_row >= VGA_ROWS) vga_text_scroll();
        return;
    }
    if ((u8)c < 32) return;
    /* vga_row/vga_col are BSS: if anything ever stomps them, clamp
     * instead of computing a wild VGA index and faulting (which the
     * KUSER handler used to recurse on). */
    if (vga_row >= VGA_ROWS) vga_row = VGA_ROWS - 1;
    if (vga_col >= VGA_COLS) vga_col = VGA_COLS - 1;
    vga[vga_row * VGA_COLS + vga_col] = (u16)((vga_attr << 8) | (u8)c);
    if (++vga_col >= VGA_COLS) {
        vga_col = 0;
        if (++vga_row >= VGA_ROWS) vga_text_scroll();
    }
}

/* Linux VT / ANSI default palette (ARGB) */
static const u32 ansi_palette[16] = {
    0xFF000000, /* 0 black   */
    0xFFAA0000, /* 1 red     */
    0xFF00AA00, /* 2 green   */
    0xFFAA5500, /* 3 brown/yellow */
    0xFF0000AA, /* 4 blue    */
    0xFFAA00AA, /* 5 magenta */
    0xFF00AAAA, /* 6 cyan    */
    0xFFAAAAAA, /* 7 light grey */
    0xFF555555, /* 8 dark grey */
    0xFFFF0000, /* 9 bright red */
    0xFF00FF00, /* 10 bright green */
    0xFFFFFF00, /* 11 bright yellow */
    0xFF0000FF, /* 12 bright blue */
    0xFFFF00FF, /* 13 bright magenta */
    0xFF00FFFF, /* 14 bright cyan */
    0xFFFFFFFF  /* 15 white */
};

typedef struct { u8 ch; u32 fg; u32 bg; } cons_cell_t;
#define MAX_CONS_COLS 768
#define MAX_CONS_ROWS 128
static cons_cell_t cons_screen_static[MAX_CONS_COLS * MAX_CONS_ROWS];
static cons_cell_t* cons_screen = NULL;
static u32 cons_cols = 0;
static u32 cons_rows = 0;
static u32 cons_cur_x = 0;
static u32 cons_cur_y = 0;
static int cons_cur_on = 0;

/* --- Virtual terminals (Ctrl+Alt+F1..F6) -------------------------------
 * Each VT keeps its own screen buffer (VT0 = the static boot screen),
 * cursor and colors. Buffers for VT1+ are allocated on first switch.
 * Input routing lives in the tty layer (devfs_tty.w). */
#define VT_COUNT 6
static cons_cell_t* vt_screens[VT_COUNT];
static u32 vt_cur_x[VT_COUNT];
static u32 vt_cur_y[VT_COUNT];
static u32 vt_fg[VT_COUNT];
static u32 vt_bg[VT_COUNT];
static u32 vt_idx = 0;

static void cons_render_all(void);

u32 vt_active(void) { return vt_idx; }

void vt_switch_to(u32 n) {
    if (n >= VT_COUNT || n == vt_idx) return;
    if (!cons_screen) return;
    /* save current VT state */
    if (vt_screens[vt_idx] == NULL) vt_screens[vt_idx] = cons_screen;
    vt_cur_x[vt_idx] = drm_dev.cursor_x;
    vt_cur_y[vt_idx] = drm_dev.cursor_y;
    vt_fg[vt_idx] = drm_dev.text_fg;
    vt_bg[vt_idx] = drm_dev.text_bg;
    /* load target VT */
    vt_idx = n;
    if (vt_screens[n] == NULL) {
        u64 bytes = (u64)cons_cols * (u64)cons_rows * sizeof(cons_cell_t);
        cons_cell_t* scr = NULL;
        if (bytes > 0) scr = (cons_cell_t*)kmalloc(bytes);
        if (scr == NULL) {
            scr = cons_screen_static;
        } else {
            for (u32 i = 0; i < cons_cols * cons_rows; i++) {
                scr[i].ch = ' ';
                scr[i].fg = ansi_palette[15];
                scr[i].bg = ansi_palette[0];
            }
        }
        vt_screens[n] = scr;
        vt_cur_x[n] = 0; vt_cur_y[n] = 0;
        vt_fg[n] = ansi_palette[15];
        vt_bg[n] = ansi_palette[0];
    }
    cons_screen = vt_screens[n];
    drm_dev.cursor_x = vt_cur_x[n];
    drm_dev.cursor_y = vt_cur_y[n];
    if (vt_fg[n] != 0) drm_dev.text_fg = vt_fg[n];
    if (vt_bg[n] != 0) drm_dev.text_bg = vt_bg[n];
    cons_cur_x = drm_dev.cursor_x;
    cons_cur_y = drm_dev.cursor_y;
    cons_cur_on = 0;
    print("[vt] active="); printnum(vt_idx); print("\n");
    cons_render_all();
}


static void cons_render_cell(u32 x, u32 y, int with_cursor) {
    if (!drm_dev.initialized || !cons_screen) return;
    if (x >= cons_cols || y >= cons_rows) return;
    drm_fb_dirty = 1;
    if (x < drm_dirty_x0) drm_dirty_x0 = x;
    if (y < drm_dirty_y0) drm_dirty_y0 = y;
    if (x > drm_dirty_x1) drm_dirty_x1 = x;
    if (y > drm_dirty_y1) drm_dirty_y1 = y;
    cons_cell_t* cell = &cons_screen[y * cons_cols + x];
    u32 fg = cell->fg;
    u32 bg = cell->bg;
    if (with_cursor) { u32 t = fg; fg = bg; bg = t; }
    drm_framebuffer_t* fb = &drm_dev.primary_fb;
    u32 wpl = fb->pitch / 4;
    volatile u32* base = (volatile u32*)fb->vaddr;
    u32 px = x * CONS_CELL_W;
    u32 py = y * 8;
    if (cell->ch < 32 || cell->ch > 126) {
        for (u32 dy = 0; dy < 8; dy++) {
            for (u32 dx = 0; dx < CONS_CELL_W; dx++) {
                base[(py + dy) * wpl + px + dx] = bg;
            }
        }
        return;
    }
    const u8* glyph = font8x8[(int)cell->ch];
    for (u32 dy = 0; dy < 8; dy++) {
        u8 line = glyph[dy];
        for (u32 dx = 0; dx < CONS_CELL_W; dx++) {
            base[(py + dy) * wpl + px + dx] = (line & (1 << (7 - dx))) ? fg : bg;
        }
    }
}

static void cons_render_all(void) {
    for (u32 y = 0; y < cons_rows; y++) {
        for (u32 x = 0; x < cons_cols; x++) {
            cons_render_cell(x, y, 0);
        }
    }
    drm_dirty_x0 = 0; drm_dirty_y0 = 0;
    drm_dirty_x1 = cons_cols ? cons_cols - 1 : 0;
    drm_dirty_y1 = cons_rows ? cons_rows - 1 : 0;
    drm_flush_sync();
}

static void cons_cursor_refresh(void) {
    if (!drm_dev.initialized || !cons_screen) return;
    u32 nx = drm_dev.cursor_x;
    u32 ny = drm_dev.cursor_y;
    if (nx >= cons_cols) nx = cons_cols - 1;
    if (ny >= cons_rows) ny = cons_rows - 1;
    if (cons_cur_on && (cons_cur_x != nx || cons_cur_y != ny)) {
        cons_render_cell(cons_cur_x, cons_cur_y, 0);
    }
    cons_render_cell(nx, ny, 1);
    cons_cur_x = nx;
    cons_cur_y = ny;
    cons_cur_on = 1;
}

void drm_flush_sync(void) {
    if (drm_flush_hook) drm_flush_hook();
    else drm_default_flush();
}

void drm_flush_if_dirty(void) {
    if (drm_fb_dirty) drm_flush_sync();
}

static void console_putchar(char c);

void print(const char* s) {
    /* Safety cap: a corrupted/unterminated string otherwise spews
     * megabytes of repeated bytes to fb+serial and wedges boot
     * (observed intermittent 'KKKK...' floods after netdev init). */
    int guard = 8192;
    while (*s && guard-- > 0) console_putchar(*s++);
    if (*s) console_putchar('~');
}

void println(const char* s) {
    print(s);
    console_putchar('\n');
}

void printnum(u64 num) {
    char buf[32];
    int i = 0;
    if (num == 0) {
        console_putchar('0');
        return;
    }
    while (num > 0) {
        buf[i++] = '0' + (num % 10);
        num /= 10;
    }
    while (i > 0) console_putchar(buf[--i]);
}

void printhex(u64 num) {
    static const char hex[] = "0123456789ABCDEF";
    console_putchar('0');
    console_putchar('x');
    for (int i = 60; i >= 0; i -= 4) console_putchar(hex[(num >> i) & 0xF]);
}

void print_setcolor(u8 fg, u8 bg) {
    drm_dev.text_fg = ansi_palette[fg & 0x0F];
    drm_dev.text_bg = ansi_palette[bg & 0x0F];
}


static inline int drm_fb_sane(drm_framebuffer_t* fb) {
    if (!fb || !fb->paddr || !fb->vaddr || !fb->size) return 0;
    if ((u64)fb->vaddr != (DRM_FB_VBASE + fb->paddr)) return 0;
    if (fb->pitch == 0 || fb->width == 0 || fb->height == 0) return 0;
    return 1;
}
void print_clear(void) {
    vga_text_clear();
    if (!drm_dev.initialized) return;
    drm_dev.cursor_x = 0;
    drm_dev.cursor_y = 0;
    cons_cur_x = 0; cons_cur_y = 0; cons_cur_on = 0;
    if (cons_screen) {
        for (u32 i = 0; i < cons_cols * cons_rows; i++) {
            cons_screen[i].ch = ' ';
            cons_screen[i].fg = drm_dev.text_fg;
            cons_screen[i].bg = drm_dev.text_bg;
        }
    }
    drm_framebuffer_t* fb = &drm_dev.primary_fb;
    if (!drm_fb_sane(fb)) return;
    volatile u32 *p = (volatile u32*)fb->vaddr;
    u32 count = (u32)(fb->size / 4);
    for (u32 i = 0; i < count; i++) p[i] = drm_dev.text_bg;
    drm_dirty_x0 = 0; drm_dirty_y0 = 0;
    drm_dirty_x1 = cons_cols ? cons_cols - 1 : 0;
    drm_dirty_y1 = cons_rows ? cons_rows - 1 : 0;
    drm_flush_sync();
}

void print_char(char c) {
    console_putchar(c);
}

void drm_switch_fb(u64 paddr, void* vaddr, u32 w, u32 h, u32 pitch) {
    (void)vaddr;
    drm_framebuffer_t* fb = &drm_dev.primary_fb;
    u64 fb_va = DRM_FB_VBASE + paddr;
    fb->paddr = paddr;
    fb->vaddr = (void*)fb_va;
    fb->width = w;
    fb->height = h;
    fb->pitch = pitch;
    fb->bpp = 32;
    fb->size = (u64)pitch * h;
    fb->refcount = 1;

    extern void pmm_reserve_range(u64 base, u64 size);
    pmm_reserve_range(paddr, fb->size);

    u64 phys_base = paddr & ~0xFFFULL;
    u64 virt_base = fb_va & ~0xFFFULL;
    u64 span = (paddr & 0xFFFULL) + fb->size;
    for (u64 off = 0; off < span; off += 0x1000) {
        paging_map(phys_base + off, virt_base + off,
                   PAGE_PRESENT | PAGE_WRITABLE);
    }
    fb->vaddr = (void*)fb_va;

    drm_dev.crtcs[0].fb = fb; drm_dev.crtc.fb = fb;
    drm_dev.crtcs[0].enabled = 1; drm_dev.crtc.enabled = 1;
    drm_dev.text_cols = w / CONS_CELL_W;
    drm_dev.text_rows = h / 8;
    drm_dev.cursor_x = 0;
    drm_dev.cursor_y = 0;

    cons_cols = drm_dev.text_cols;
    cons_rows = drm_dev.text_rows;
    if (cons_cols > MAX_CONS_COLS) cons_cols = MAX_CONS_COLS;
    if (cons_rows > MAX_CONS_ROWS) cons_rows = MAX_CONS_ROWS;

    if (!cons_screen) cons_screen = cons_screen_static;
    for (u32 i = 0; i < cons_cols * cons_rows; i++) {
        cons_screen[i].ch = ' ';
        cons_screen[i].fg = ansi_palette[15];
        cons_screen[i].bg = ansi_palette[0];
    }
    cons_cur_on = 0;
    cons_render_all();
    cons_cursor_refresh();
    drm_flush_sync();
}

static drm_display_mode_t make_mode(u32 w, u32 h) {
    drm_display_mode_t m;

    /* The old clock formula was (w*h*60)/1000, which ignores blanking: for
     * 1024x768 it produced 47.2 MHz.  Combined with timings that imply a
     * 65 MHz dot clock, the panel saw a ~47 Hz signal and could stay dark.
     * Derive the dot clock from the actual total frame size instead. */
    m.hdisplay    = w;
    m.hsync_start = w + (w / 16);
    m.hsync_end   = m.hsync_start + (w / 80);
    m.htotal      = m.hsync_end + (w / 16);
    m.vdisplay    = h;
    m.vsync_start = h + (h / 16);
    m.vsync_end   = m.vsync_start + 3;
    m.vtotal      = m.vsync_end + (h / 16);
    m.clock       = (m.htotal * m.vtotal * 60) / 1000;

    /* Standard VESA 1024x768@60, which Linux proves works on this class of
     * panel.  Use it verbatim instead of the generic approximation. */
    if (w == 1024 && h == 768) {
        m.hsync_start = 1048;
        m.hsync_end   = 1184;
        m.htotal      = 1344;
        m.vsync_start = 771;
        m.vsync_end   = 777;
        m.vtotal      = 806;
        m.clock       = 65000;
    }

    m.flags = DRM_MODE_FLAG_PHSYNC | DRM_MODE_FLAG_PVSYNC;
    return m;
}

#define DRM_MAX_USER_FBS  4
static drm_framebuffer_t user_fb_pool[DRM_MAX_USER_FBS];
static int user_fb_used[DRM_MAX_USER_FBS];

static int drm_user_fb_slot(const drm_framebuffer_t* fb) {
    for (int i = 0; i < DRM_MAX_USER_FBS; i++) {
        if (&user_fb_pool[i] == fb) return i;
    }
    return -1;
}

drm_framebuffer_t* drm_framebuffer_create(u64 paddr, void* vaddr, u32 width,
                                          u32 height, u32 pitch, u32 bpp) {
    int slot = -1;
    for (int i = 0; i < DRM_MAX_USER_FBS; i++) {
        if (!user_fb_used[i]) { slot = i; break; }
    }
    if (slot < 0) return (drm_framebuffer_t*)NULL;

    drm_framebuffer_t* fb = &user_fb_pool[slot];
    fb->width   = width;
    fb->height  = height;
    fb->pitch   = pitch;
    fb->bpp     = bpp;
    fb->paddr   = paddr;
    fb->size    = (u64)pitch * height;
    fb->vaddr   = vaddr;
    fb->refcount = 1;

    for (u64 off = 0; off < fb->size; off += 0x200000) {
        paging_map(paddr + off, paddr + off,
                   PAGE_PRESENT | PAGE_WRITABLE | PAGE_HUGE);
    }

    user_fb_used[slot] = 1;
    return fb;
}

void drm_framebuffer_destroy(drm_framebuffer_t* fb) {
    int slot = drm_user_fb_slot(fb);
    if (slot < 0) return;
    user_fb_used[slot] = 0;
    fb->refcount = 0;
}

void drm_set_framebuffer(u64 addr, u32 width, u32 height, u32 pitch, u32 bpp) {
    drm_framebuffer_t* fb = &drm_dev.primary_fb;
    u64 fb_va = DRM_FB_VBASE + addr;
    fb->paddr  = addr;
    fb->width  = width;
    fb->height = height;
    fb->pitch  = pitch;
    fb->bpp    = bpp;
    fb->size   = (u64)pitch * height;
    fb->vaddr  = (void*)fb_va;
    fb->refcount = 1;

    /* Prevent PMM from handing framebuffer pages out as heap/user memory. */
    extern void pmm_reserve_range(u64 base, u64 size);
    pmm_reserve_range(addr, fb->size);

    u64 phys_base = addr & ~0xFFFULL;
    u64 virt_base = fb_va & ~0xFFFULL;
    u64 span = (addr & 0xFFFULL) + fb->size;
    for (u64 off = 0; off < span; off += 0x1000) {
        paging_map(phys_base + off, virt_base + off,
                   PAGE_PRESENT | PAGE_WRITABLE);
    }
    /* Use high kernel VA for console drawing; identity VA overlaps user ELF VAs. */
    fb->vaddr = (void*)fb_va;
}

static void drm_connector_init(drm_connector_t* c) {
    c->id = 1;
    c->connected = 1;
    c->type = DRM_CONN_TYPE_VIRTUAL;
    c->mode_count = 0;
    c->crtc = &drm_dev.crtc;

    static const struct { u32 w, h; } presets[] = {
        { 640,  480  },
        { 800,  600  },
        { 1024, 768  },
        { 1280, 720  },
        { 1280, 1024 },
        { 1920, 1080 },
    };
    for (u32 i = 0; i < sizeof(presets) / sizeof(presets[0]); i++) {
        if (c->mode_count >= 8) break;
        if (presets[i].w > drm_dev.primary_fb.width)  continue;
        if (presets[i].h > drm_dev.primary_fb.height) continue;
        c->modes[c->mode_count++] = make_mode(presets[i].w, presets[i].h);
    }
    if (c->mode_count == 0) {
        c->modes[0] = make_mode(drm_dev.primary_fb.width,
                                drm_dev.primary_fb.height);
        c->mode_count = 1;
    }
}

int drm_init(void) {
    if (drm_dev.initialized) return 0;

    drm_framebuffer_t* fb = &drm_dev.primary_fb;
    if (fb->width == 0 || fb->height == 0 || fb->paddr == 0) {
        /* Boot-time scratch allocation ran before PMM init and
         * failed; retry now (module init runs after memory init). */
        drm_use_scratch();
    }
    if (fb->width == 0 || fb->height == 0 || fb->paddr == 0) {
        return -1;
    }

    drm_dev.crtc_count = DRM_MAX_CRTCS;
    drm_dev.connector_count = DRM_MAX_CONNECTORS;
    drm_dev.encoder_count = DRM_MAX_ENCODERS;
    for(u32 i=0;i<drm_dev.crtc_count;i++){ drm_dev.crtcs[i].id=i+1; drm_dev.crtcs[i].enabled=0; drm_dev.crtcs[i].fb=fb; drm_dev.crtcs[i].x=0; drm_dev.crtcs[i].y=0; }
    for(u32 i=0;i<drm_dev.encoder_count;i++){ drm_dev.encoders[i].id=i+1; drm_dev.encoders[i].crtc_id=i+1; drm_dev.encoders[i].possible_crtcs=1u<<i; drm_dev.encoders[i].possible_clones=0; }
    for(u32 i=0;i<drm_dev.connector_count;i++){
        drm_dev.connectors[i].id=i+1; drm_dev.connectors[i].connected = (i==0)?1:0; drm_dev.connectors[i].type=DRM_CONN_TYPE_VIRTUAL;
        drm_dev.connectors[i].mode_count=0; drm_dev.connectors[i].crtc=&drm_dev.crtcs[i];
        drm_dev.connectors[i].x = i * 1024; drm_dev.connectors[i].y = 0;
        drm_dev.connectors[i].mm_width = 0; drm_dev.connectors[i].mm_height = 0;
    }
    drm_dev.crtc = drm_dev.crtcs[0];
    drm_dev.connector = drm_dev.connectors[0];
    drm_connector_init(&drm_dev.connector);
    drm_dev.connectors[0] = drm_dev.connector;
    for(u32 i=1;i<drm_dev.connector_count;i++){
        drm_dev.connectors[i].mode_count = drm_dev.connectors[0].mode_count;
        for(u32 m=0;m<drm_dev.connectors[0].mode_count;m++) drm_dev.connectors[i].modes[m]=drm_dev.connectors[0].modes[m];
    }

    drm_display_mode_t best = drm_dev.connector.modes[0];
    for (u32 i = 1; i < drm_dev.connector.mode_count; i++) {
        drm_display_mode_t* m = &drm_dev.connector.modes[i];
        if ((u64)m->hdisplay * m->vdisplay >
            (u64)best.hdisplay * best.vdisplay) {
            best = *m;
        }
    }
    drm_mode_set_crtc(drm_dev.crtc.id, fb, 0, 0, &best);

    print("[drm] fb "); printnum(fb->width); print("x"); printnum(fb->height);
    print(" pitch="); printnum(fb->pitch);
    print(" mode="); printnum(best.hdisplay); print("x"); printnum(best.vdisplay);
    print(" clock="); printnum(best.clock); print("\n");

    drm_dev.text_cols = fb->width / CONS_CELL_W;
    drm_dev.text_rows = fb->height / 8;
    drm_dev.cursor_x = 0;
    drm_dev.cursor_y = 0;
    drm_dev.text_fg  = ansi_palette[15];
    drm_dev.text_bg  = ansi_palette[0];

    cons_cols = drm_dev.text_cols;
    cons_rows = drm_dev.text_rows;
    if (cons_cols > MAX_CONS_COLS) cons_cols = MAX_CONS_COLS;
    if (cons_rows > MAX_CONS_ROWS) cons_rows = MAX_CONS_ROWS;
    cons_screen = cons_screen_static;
    for (u32 i = 0; i < cons_cols * cons_rows; i++) {
        cons_screen[i].ch = ' ';
        cons_screen[i].fg = ansi_palette[15];
        cons_screen[i].bg = ansi_palette[0];
    }
    cons_cur_on = 0;

    gem_init();

    drm_dev.initialized = 1;
    drm_cursor_init();
    return 0;
}

/* drm_init() runs before PCI probing, so i915_present() is still false and
 * the initial modeset is skipped.  Re-apply the mode once PCI drivers are up.
 *
 * The console uses a kernel-owned framebuffer ("drm_scratch") rather than the
 * one handed to us by the bootloader.  This makes the display path independent
 * of GRUB / Limine / any firmware console: native i915 simply scans out our
 * buffer, so even a broken UEFI GOP handoff cannot black out the panel. */
static void drm_clear(u8 r, u8 g, u8 b);
static void drm_fit_console_to(u32 pw, u32 ph) {
    if (pw > drm_dev.primary_fb.width) pw = drm_dev.primary_fb.width;
    if (ph > drm_dev.primary_fb.height) ph = drm_dev.primary_fb.height;
    if (pw < 320 || ph < 200) return;
    /* Only shrink the visible text grid to the pipe/panel size. The
     * framebuffer geometry (width/height/pitch/buffer) must stay as the
     * scanout was set up, otherwise text is drawn with a stride that does
     * not match the buffer and runs past the visible area. */
    drm_dev.text_cols = pw / CONS_CELL_W;
    drm_dev.text_rows = ph / 8;
    if (drm_dev.text_cols > MAX_CONS_COLS) drm_dev.text_cols = MAX_CONS_COLS;
    if (drm_dev.text_rows > MAX_CONS_ROWS) drm_dev.text_rows = MAX_CONS_ROWS;
    cons_cols = drm_dev.text_cols;
    cons_rows = drm_dev.text_rows;
    if (cons_screen) {
        for (u32 i = 0; i < cons_cols * cons_rows; i++) {
            cons_screen[i].ch = ' ';
            cons_screen[i].fg = drm_dev.text_fg;
            cons_screen[i].bg = drm_dev.text_bg;
        }
    }
    drm_dev.cursor_x = 0;
    drm_dev.cursor_y = 0;
    drm_clear(0, 0, 0);
}

static u32 drm_last_panel_w = 0, drm_last_panel_h = 0;
static const char* drm_modeset_result = "none";

void drm_late_summary(void) {
    extern const char* i915_modeset_fail_reason(void);
    print("[drm] fb=");
    printnum(drm_dev.primary_fb.width); print("x"); printnum(drm_dev.primary_fb.height);
    print(" pitch="); printnum(drm_dev.primary_fb.pitch);
    print(" panel="); printnum(drm_last_panel_w); print("x"); printnum(drm_last_panel_h);
    print(" modeset="); print(drm_modeset_result);
    print(" i915fail="); print(i915_modeset_fail_reason());
    print("\n");
}

int drm_late_init(void) {
    if (!drm_dev.initialized) {
        int rc = drm_init();
        if (rc != 0) return rc;
    }

    /* Always try to detect real panel size from i915 BIOS/pipe state when
     * MMIO snapshot is available. This fixes console going below visible area
     * on laptops where boot/scratch fb is larger than panel. */
    {
        extern int i915_bios_pipe_size(u32* out_width, u32* out_height);
        u32 pw = 0, ph = 0;
        if (i915_bios_pipe_size(&pw, &ph) == 0 && pw >= 320 && ph >= 200) {
            drm_last_panel_w = pw; drm_last_panel_h = ph;
            drm_fit_console_to(pw, ph);
            /* Printed after the resize: fitting clears the console, so
             * anything printed before it never reaches the screen. */
            print("drm: panel size ");
            printhex(pw); print("x"); printhex(ph); print("\n");
            { extern void i915_dump_raw(void); i915_dump_raw(); }
        }
    }

#ifdef CONFIG_I915_HW_BRINGUP
    {
        extern int i915_modeset(u64 fb_phys, u64 fb_size, const drm_display_mode_t* mode, u32 bpp, u32 pitch);
        int rc = i915_modeset(drm_dev.primary_fb.paddr, drm_dev.primary_fb.size, &drm_dev.crtc.mode, drm_dev.primary_fb.bpp, drm_dev.primary_fb.pitch);
        if (rc == 0) { drm_modeset_result = "full"; print("drm: i915 hw bringup scanout active\n"); return 0; }
        drm_modeset_result = "bios-swap";
        print("drm: i915 hw bringup scanout not applied\n");
        {
            extern int amdgpu_modeset(u64 fb_phys, u64 fb_size, u32 pitch, u32 width, u32 height);
            int arc = amdgpu_modeset(drm_dev.primary_fb.paddr, drm_dev.primary_fb.size,
                                     drm_dev.primary_fb.pitch, drm_dev.primary_fb.width,
                                     drm_dev.primary_fb.height);
            if (arc == 0) { print("drm: amdgpu scanout active\n"); return 0; }
            print("drm: amdgpu scanout not applied\n");
        }
    }
#else
    (void)0;
#endif
    return 0;
}

int drm_mode_set_crtc(u32 crtc_id,
                      drm_framebuffer_t* fb,
                      u32 x, u32 y,
                      const drm_display_mode_t* mode) {
    if (crtc_id != 1 || !fb || !mode) return -1;
    if (mode->hdisplay == 0 || mode->vdisplay == 0) return -1;
    if (x + mode->hdisplay > fb->width)  return -1;
    if (y + mode->vdisplay > fb->height) return -1;

    drm_dev.crtc.id      = crtc_id;
    drm_dev.crtc.fb      = fb;
    drm_dev.crtc.x       = x;
    drm_dev.crtc.y       = y;
    drm_dev.crtc.mode    = *mode;
    drm_dev.crtcs[0].enabled = 1; drm_dev.crtc.enabled = 1;
    if (i915_present()) {
        int rc = i915_modeset(fb->paddr, fb->size, mode, fb->bpp, fb->pitch);
        if (rc != 0) return rc;   /* do not report a failed modeset as OK */
    }
    return 0;
}

void drm_clear(u8 r, u8 g, u8 b) {
    if (!drm_dev.initialized) return;
    drm_framebuffer_t* fb = &drm_dev.primary_fb;
    if (!drm_fb_sane(fb)) return;
    u32 color = (u32)r << 16 | (u32)g << 8 | b;
    u32 words_per_line = fb->pitch / 4;
    volatile u32* base = (volatile u32*)fb->vaddr;
    u32 h = fb->height;
    if (h > 1200) h = 1200;
    for (u32 y = 0; y < h; y++) {
        for (u32 x = 0; x < fb->width; x++) {
            base[y * words_per_line + x] = color;
        }
    }
    drm_dev.cursor_x = 0;
    drm_dev.cursor_y = 0;
}

u32 drm_get_width (void) { return drm_dev.primary_fb.width;  }
u64 drm_fb_phys(void) { return drm_dev.primary_fb.paddr; }
void* drm_fb_vaddr(void) { return drm_dev.primary_fb.vaddr; }
u64 drm_fb_size(void) { return drm_dev.primary_fb.size; }
u32 drm_get_height(void) { return drm_dev.primary_fb.height; }

int drm_get_diag(char *out, int max) {
    if (!out || max <= 0) return -1;
    int n = snprintf(out, (u32)max,
        "drm: init=%d fb=%ux%u pitch=%u bpp=%u phys=%llx size=%llx\n"
        "drm: text=%ux%u cursor=%u,%u cons=%ux%u\n",
        drm_dev.initialized,
        drm_dev.primary_fb.width, drm_dev.primary_fb.height,
        drm_dev.primary_fb.pitch, drm_dev.primary_fb.bpp,
        (unsigned long long)drm_dev.primary_fb.paddr,
        (unsigned long long)drm_dev.primary_fb.size,
        drm_dev.text_cols, drm_dev.text_rows,
        drm_dev.cursor_x, drm_dev.cursor_y,
        cons_cols, cons_rows);
    return n;
}

static inline void serial_putchar(char c) {
    if (c == '\n') {
        outb(0x3F8, '\r');
    }
    outb(0x3F8, (u8)c);
}

/* Raw COM1 output for fault paths: port IO cannot fault, unlike the
 * console_emit path (VGA/FB writes under a process CR3 can). */
void serial_putc_raw(char c) {
    if (c == '\n') outb(0x3F8, '\r');
    outb(0x3F8, (u8)c);
}

#define CONS_NORMAL 0
#define CONS_ESC    1
#define CONS_CSI    2

static int cons_state = CONS_NORMAL;
static int cons_params[16];
static int cons_param_count = 0;
static int cons_cur_param = 0;
static int cons_has_param = 0;
static u32 cons_saved_x = 0;
static u32 cons_saved_y = 0;

static int cons_param(int idx, int defval) {
    if (idx < cons_param_count && cons_params[idx] >= 0) return cons_params[idx];
    return defval;
}

static void scroll_one(void);
static void cons_clear_cell(u32 col, u32 row);
static void cons_clear_line_range(u32 row, u32 from_col, u32 to_col);
static void cons_clear_screen(void);
static void console_emit(char c);
static void console_putchar(char c);

static u32 ansi256_color(int n) {
    static const u32 levels[6] = {0, 95, 135, 175, 215, 255};
    if (n < 16) return ansi_palette[n];
    if (n < 232) {
        int m = n - 16;
        u32 r = levels[(m / 36) % 6], g = levels[(m / 6) % 6], b = levels[m % 6];
        return 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    u32 v = 8 + 10 * (u32)(n - 232);
    return 0xFF000000u | (v << 16) | (v << 8) | v;
}

static void cons_csi_dispatch(char final) {
    switch (final) {
        case 'H':
        case 'f': {
            int row = cons_param(0, 1);
            int col = cons_param(1, 1);
            if (row < 1) row = 1;
            if (col < 1) col = 1;
            drm_dev.cursor_y = (u32)(row - 1);
            drm_dev.cursor_x = (u32)(col - 1);
            if (drm_dev.cursor_y >= drm_dev.text_rows) drm_dev.cursor_y = drm_dev.text_rows - 1;
            if (drm_dev.cursor_x >= drm_dev.text_cols) drm_dev.cursor_x = drm_dev.text_cols - 1;
            break;
        }
        case 'J': {
            int mode = cons_param(0, 0);
            if (mode == 2 || mode == 3) {
                cons_clear_screen();
                drm_dev.cursor_x = 0;
                drm_dev.cursor_y = 0;
            } else if (mode == 1) {
                cons_clear_line_range(drm_dev.cursor_y, 0, drm_dev.cursor_x + 1);
                for (u32 r = 0; r < drm_dev.cursor_y; r++)
                    cons_clear_line_range(r, 0, drm_dev.text_cols);
                drm_flush_sync();
            } else {
                cons_clear_line_range(drm_dev.cursor_y, drm_dev.cursor_x, drm_dev.text_cols);
                for (u32 r = drm_dev.cursor_y + 1; r < drm_dev.text_rows; r++)
                    cons_clear_line_range(r, 0, drm_dev.text_cols);
                drm_flush_sync();
            }
            break;
        }
        case 'K': {
            int mode = cons_param(0, 0);
            if (mode == 1) {
                cons_clear_line_range(drm_dev.cursor_y, 0, drm_dev.cursor_x + 1);
            } else if (mode == 2) {
                cons_clear_line_range(drm_dev.cursor_y, 0, drm_dev.text_cols);
            } else {
                cons_clear_line_range(drm_dev.cursor_y, drm_dev.cursor_x, drm_dev.text_cols);
            }
            break;
        }
        case 'A': {
            int n = cons_param(0, 1);
            if ((int)drm_dev.cursor_y >= n) drm_dev.cursor_y -= (u32)n;
            else drm_dev.cursor_y = 0;
            break;
        }
        case 'B': {
            int n = cons_param(0, 1);
            drm_dev.cursor_y += (u32)n;
            if (drm_dev.cursor_y >= drm_dev.text_rows) drm_dev.cursor_y = drm_dev.text_rows - 1;
            break;
        }
        case 'C': {
            int n = cons_param(0, 1);
            drm_dev.cursor_x += (u32)n;
            if (drm_dev.cursor_x >= drm_dev.text_cols) drm_dev.cursor_x = drm_dev.text_cols - 1;
            break;
        }
        case 'D': {
            int n = cons_param(0, 1);
            if ((int)drm_dev.cursor_x >= n) drm_dev.cursor_x -= (u32)n;
            else drm_dev.cursor_x = 0;
            break;
        }
        case 's':
            cons_saved_x = drm_dev.cursor_x;
            cons_saved_y = drm_dev.cursor_y;
            break;
        case 'u':
            drm_dev.cursor_x = cons_saved_x;
            drm_dev.cursor_y = cons_saved_y;
            break;
        case 'm': {
            int bold = 0;
            for (int i = 0; i < cons_param_count; i++) {
                int v = cons_params[i];
                if (v < 0) v = 0;
                if (v == 0) {
                    drm_dev.text_fg = ansi_palette[15];
                    drm_dev.text_bg = ansi_palette[0];
                    bold = 0;
                } else if (v == 1) {
                    bold = 1;
                } else if (v == 7) {
                    u32 t = drm_dev.text_fg;
                    drm_dev.text_fg = drm_dev.text_bg;
                    drm_dev.text_bg = t;
                } else if (v == 39) {
                    drm_dev.text_fg = ansi_palette[15];
                } else if (v == 49) {
                    drm_dev.text_bg = ansi_palette[0];
                } else if (v == 38 || v == 48) {
                    int is_bg = (v == 48);
                    if (i + 2 < cons_param_count && cons_params[i + 1] == 5) {
                        u32 c = ansi256_color(cons_params[i + 2]);
                        if (is_bg) drm_dev.text_bg = c; else drm_dev.text_fg = c;
                        i += 2;
                    } else if (i + 4 < cons_param_count && cons_params[i + 1] == 2) {
                        u32 c = 0xFF000000u | ((u32)(cons_params[i + 2] & 255) << 16) |
                                ((u32)(cons_params[i + 3] & 255) << 8) | (u32)(cons_params[i + 4] & 255);
                        if (is_bg) drm_dev.text_bg = c; else drm_dev.text_fg = c;
                        i += 4;
                    }
                } else if (v >= 30 && v <= 37) {
                    drm_dev.text_fg = ansi_palette[v - 30];
                } else if (v >= 40 && v <= 47) {
                    drm_dev.text_bg = ansi_palette[v - 40];
                } else if (v >= 90 && v <= 97) {
                    drm_dev.text_fg = ansi_palette[v - 90 + 8];
                } else if (v >= 100 && v <= 107) {
                    drm_dev.text_bg = ansi_palette[v - 100 + 8];
                }
            }
            if (bold) {
                for (int k = 0; k < 8; k++) {
                    if (drm_dev.text_fg == ansi_palette[k]) { drm_dev.text_fg = ansi_palette[k + 8]; break; }
                }
            }
            break;
        }
        default:
            break;
    }
}

static void mode_to_uapi(const drm_display_mode_t* in,
                         struct drm_mode_modeinfo* out) {
    out->clock        = in->clock;
    out->hdisplay     = (u16)in->hdisplay;
    out->hsync_start  = (u16)in->hsync_start;
    out->hsync_end    = (u16)in->hsync_end;
    out->htotal       = (u16)in->htotal;
    out->hskew        = 0;
    out->vdisplay     = (u16)in->vdisplay;
    out->vsync_start  = (u16)in->vsync_start;
    out->vsync_end    = (u16)in->vsync_end;
    out->vtotal       = (u16)in->vtotal;
    out->vscan        = 0;
    out->vrefresh     = 60;
    out->flags        = in->flags;
    out->type         = DRM_MODE_TYPE_BUILTIN | DRM_MODE_TYPE_PREFERRED;
    for (int i = 0; i < 32; i++) out->name[i] = 0;
    const char label[] = "UTMS7";
    for (int i = 0; i < 32 && label[i]; i++) out->name[i] = label[i];
}

static int drm_uapi_ready(void) {
    return drm_dev.initialized;
}

static int drm_uapi_version(struct drm_version* v) {
    if (!v) return -22;
    const char name[]  = "utms7-drm";
    const char date[]  = "20261129";
    const char desc[]  = "UTMS7 KMS";
    /* Linux protocol: copy min(len, caller_len) and always report the
     * full length so callers can size their buffers first. */
    if (v->name) {
        u64 n = v->name_len < sizeof(name) ? v->name_len : sizeof(name);
        for (u64 i = 0; i < n; i++) v->name[i] = name[i];
    }
    v->name_len = sizeof(name) - 1;
    if (v->date) {
        u64 n = v->date_len < sizeof(date) ? v->date_len : sizeof(date);
        for (u64 i = 0; i < n; i++) v->date[i] = date[i];
    }
    v->date_len = sizeof(date) - 1;
    if (v->desc) {
        u64 n = v->desc_len < sizeof(desc) ? v->desc_len : sizeof(desc);
        for (u64 i = 0; i < n; i++) v->desc[i] = desc[i];
    }
    v->desc_len = sizeof(desc) - 1;
    v->version_major     = 1;
    v->version_minor     = 4;
    v->version_patchlevel = 0;
    return 0;
}

static int drm_uapi_get_cap(struct drm_get_cap* c) {
    if (!c) return -22;
    /* Known capabilities may legitimately report 0 (Linux returns success
     * with value 0); only unknown capabilities are EINVAL. The set mirrors
     * the table in drm_caps.w, which conflates unknown and known-zero. */
    switch (c->capability) {
        case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 9:
        case 0x10: case 0x12: case 0x13: case 0x14:
            break;
        default:
            return -22;
    }
    c->value = drm_cap_value(c->capability);
    return 0;
}

extern u64 drm_fill_resources_n(void* r, u64 crtcs, u64 connectors, u64 encoders, u64 maxw, u64 maxh);
static int drm_uapi_get_resources(struct drm_mode_card_res* r) {
    if (!r) return -22;
    /* Wand overwrites count_* with the actual totals; save the caller's
     * buffer capacities first so copies never exceed the supplied arrays. */
    u32 cap_fbs = r->count_fbs, cap_crtcs = r->count_crtcs;
    u32 cap_connectors = r->count_connectors, cap_encoders = r->count_encoders;
    drm_fill_resources_n(r, drm_dev.crtc_count, drm_dev.connector_count, drm_dev.encoder_count,
                         drm_dev.primary_fb.width, drm_dev.primary_fb.height);
    if (r->crtc_id_ptr) {
        for (u32 i=0;i<cap_crtcs && i<drm_dev.crtc_count;i++) ((u32*)r->crtc_id_ptr)[i]=drm_dev.crtcs[i].id;
    }
    if (r->connector_id_ptr) {
        for (u32 i=0;i<cap_connectors && i<drm_dev.connector_count;i++) ((u32*)r->connector_id_ptr)[i]=drm_dev.connectors[i].id;
    }
    if (r->encoder_id_ptr) {
        for (u32 i=0;i<cap_encoders && i<drm_dev.encoder_count;i++) ((u32*)r->encoder_id_ptr)[i]=drm_dev.encoders[i].id;
    }
    if (r->fb_id_ptr && cap_fbs > 0) {
        ((u32*)r->fb_id_ptr)[0] = 1;
    }
    return 0;
}

static drm_connector_t* drm_find_connector(u32 id){
    for(u32 i=0;i<drm_dev.connector_count;i++) if(drm_dev.connectors[i].id==id) return &drm_dev.connectors[i];
    return NULL;
}
static drm_crtc_t* drm_find_crtc(u32 id){
    for(u32 i=0;i<drm_dev.crtc_count;i++) if(drm_dev.crtcs[i].id==id) return &drm_dev.crtcs[i];
    return NULL;
}
static drm_encoder_t* drm_find_encoder(u32 id){
    for(u32 i=0;i<drm_dev.encoder_count;i++) if(drm_dev.encoders[i].id==id) return &drm_dev.encoders[i];
    return NULL;
}
static int drm_uapi_get_connector(struct drm_mode_get_connector* c) {
    if (!c) return -22;
    drm_connector_t* con = drm_find_connector(c->connector_id ? c->connector_id : 1);
    if(!con) return -2;
    /* Save caller capacities: drm_fill_connector overwrites them with totals. */
    u32 cap_modes = c->count_modes, cap_encoders = c->count_encoders;
    drm_fill_connector(c, con->mode_count, con->connected ? 1 : 0);
    c->connector_id = con->id;
    c->encoder_id = con->id; /* simple 1:1 */
    if (c->modes_ptr && cap_modes > 0) {
        u32 n = cap_modes;
        if (n > con->mode_count) n = con->mode_count;
        for (u32 i = 0; i < n; i++) mode_to_uapi(&con->modes[i], ((struct drm_mode_modeinfo*)c->modes_ptr) + i);
    }
    if (c->encoders_ptr && cap_encoders>0) {
        ((u32*)c->encoders_ptr)[0] = con->id;
        c->count_encoders = 1;
    }
    return 0;
}

static int drm_uapi_get_encoder(struct drm_mode_get_encoder* e) {
    if (!e) return -22;
    drm_encoder_t* enc = drm_find_encoder(e->encoder_id ? e->encoder_id : 1);
    if(!enc) return -2;
    e->encoder_id = enc->id;
    e->encoder_type = 2; /* TMDS/virtual-ish */
    e->crtc_id = enc->crtc_id;
    e->possible_crtcs = enc->possible_crtcs;
    e->possible_clones = enc->possible_clones;
    return 0;
}

static void scroll_one(void) {
    if (!cons_screen) return;
    for (u32 y = 0; y + 1 < cons_rows; y++) {
        for (u32 x = 0; x < cons_cols; x++) {
            cons_screen[y * cons_cols + x] = cons_screen[(y + 1) * cons_cols + x];
        }
    }
    for (u32 x = 0; x < cons_cols; x++) {
        cons_cell_t* cell = &cons_screen[(cons_rows - 1) * cons_cols + x];
        cell->ch = ' ';
        cell->fg = ansi_palette[15];
        cell->bg = ansi_palette[0];
    }
    cons_render_all();
}

static void cons_clear_cell(u32 col, u32 row) {
    if (!cons_screen || col >= cons_cols || row >= cons_rows) return;
    cons_cell_t* cell = &cons_screen[row * cons_cols + col];
    cell->ch = ' ';
    cell->fg = drm_dev.text_fg;
    cell->bg = drm_dev.text_bg;
    cons_render_cell(col, row, 0);
}

static void cons_clear_line_range(u32 row, u32 from_col, u32 to_col) {
    for (u32 c = from_col; c < to_col && c < cons_cols; c++) {
        cons_clear_cell(c, row);
    }
}

static void cons_clear_screen(void) {
    if (cons_screen) {
        for (u32 i = 0; i < cons_cols * cons_rows; i++) {
            cons_screen[i].ch = ' ';
            cons_screen[i].fg = drm_dev.text_fg;
            cons_screen[i].bg = drm_dev.text_bg;
        }
    }
    if (drm_dev.initialized) {
        volatile u32 *p = (volatile u32*)drm_dev.primary_fb.vaddr;
        u32 wpl = drm_dev.primary_fb.pitch / 4;
        u32 w = drm_dev.primary_fb.width;
        u32 h = drm_dev.text_rows * 8;
        if (h > drm_dev.primary_fb.height) h = drm_dev.primary_fb.height;
        for (u32 y = 0; y < h; y++) {
            for (u32 x = 0; x < w; x++) p[y*wpl + x] = drm_dev.text_bg;
        }
        drm_dirty_x0 = 0; drm_dirty_y0 = 0;
        drm_dirty_x1 = cons_cols ? cons_cols - 1 : 0;
        drm_dirty_y1 = cons_rows ? cons_rows - 1 : 0;
        drm_flush_sync();
    }
}

static void console_emit(char c) {
    serial_putchar(c);
    vga_text_putchar(c);
    if (!drm_dev.initialized) return;

    if (c == '\n') {
        drm_dev.cursor_x = 0;
        drm_dev.cursor_y++;
        if (drm_dev.cursor_y >= drm_dev.text_rows) {
            scroll_one();
            drm_dev.cursor_y = drm_dev.text_rows - 1;
        }
        return;
    }
    if (c == '\r') { drm_dev.cursor_x = 0; return; }

    if (c == '\b') {
        if (drm_dev.cursor_x > 0) drm_dev.cursor_x--;
        return;
    }

    if ((u8)c < 32) return;

    if (drm_dev.cursor_x >= drm_dev.text_cols) {
        drm_dev.cursor_x = 0;
        drm_dev.cursor_y++;
        if (drm_dev.cursor_y >= drm_dev.text_rows) {
            scroll_one();
            drm_dev.cursor_y = drm_dev.text_rows - 1;
        }
    }

    if (cons_screen && drm_dev.cursor_y < cons_rows && drm_dev.cursor_x < cons_cols) {
        cons_cell_t* cell = &cons_screen[drm_dev.cursor_y * cons_cols + drm_dev.cursor_x];
        cell->ch = (u8)c;
        cell->fg = drm_dev.text_fg;
        cell->bg = drm_dev.text_bg;
        cons_render_cell(drm_dev.cursor_x, drm_dev.cursor_y, 0);
    }
    drm_dev.cursor_x++;
    if (drm_dev.cursor_x >= drm_dev.text_cols) {
        drm_dev.cursor_x = 0;
        drm_dev.cursor_y++;
        if (drm_dev.cursor_y >= drm_dev.text_rows) {
            scroll_one();
            drm_dev.cursor_y = drm_dev.text_rows - 1;
        }
    }
}

static void console_putchar(char c) {
    if (cons_state == CONS_ESC) {
        if (c == '[') {
            cons_state = CONS_CSI;
            cons_param_count = 0;
            cons_cur_param = 0;
            cons_has_param = 0;
        } else {
            cons_state = CONS_NORMAL;
        }
        return;
    }

    if (cons_state == CONS_CSI) {
        if (c >= '0' && c <= '9') {
            cons_cur_param = cons_cur_param * 10 + (c - '0');
            cons_has_param = 1;
        } else if (c == ';') {
            if (cons_param_count < 16) {
                cons_params[cons_param_count++] = cons_has_param ? cons_cur_param : -1;
            }
            cons_cur_param = 0;
            cons_has_param = 0;
        } else if (c >= 0x40 && c <= 0x7E) {
            if (cons_param_count < 16) {
                cons_params[cons_param_count++] = cons_has_param ? cons_cur_param : -1;
            }
            cons_csi_dispatch(c);
            cons_state = CONS_NORMAL;
            cons_cursor_refresh();
        }
        return;
    }

    if (c == 0x1B) {
        cons_state = CONS_ESC;
        return;
    }

    static u32 flush_ctr = 0;
    console_emit(c);
    cons_cursor_refresh();
    flush_ctr++;
    if (c == '\n' || c == '\r' || flush_ctr >= 32) { drm_flush_sync(); flush_ctr = 0; }
}

static int drm_uapi_get_crtc(struct drm_mode_crtc* c) {
    if (!c) return -22;
    drm_crtc_t* cr = drm_find_crtc(c->crtc_id ? c->crtc_id : 1);
    if(!cr) return -2;
    c->crtc_id = cr->id;
    c->fb_id = cr->enabled ? 1 : 0;
    c->x = cr->x; c->y = cr->y;
    c->gamma_size = 0;
    c->count_connectors = 1;
    c->mode_valid = cr->enabled ? 1 : 0;
    if (cr->enabled) mode_to_uapi(&cr->mode, &c->mode);
    return 0;
}

static int drm_uapi_set_crtc(struct drm_mode_crtc* c) {
    if (!c) return -22;
    drm_crtc_t* cr = drm_find_crtc(c->crtc_id ? c->crtc_id : 1);
    if (!cr) return -2;
    if (c->fb_id == 0) { cr->enabled = 0; cr->fb = NULL; if (cr->id == 1) drm_dev.crtc = *cr; return 0; }
    drm_framebuffer_t* fb = NULL;
    if (c->fb_id == 1) fb = &drm_dev.primary_fb;
    else {
        int slot = (int)c->fb_id - 2;
        if (slot >= 0 && slot < DRM_MAX_USER_FBS && user_fb_used[slot]) fb = &user_fb_pool[slot];
    }
    if (!fb) return -2;
    drm_display_mode_t mode;
    mode.hdisplay=c->mode.hdisplay; mode.vdisplay=c->mode.vdisplay; mode.clock=c->mode.clock; mode.flags=c->mode.flags;
    mode.hsync_start=c->mode.hsync_start; mode.hsync_end=c->mode.hsync_end; mode.htotal=c->mode.htotal;
    mode.vsync_start=c->mode.vsync_start; mode.vsync_end=c->mode.vsync_end; mode.vtotal=c->mode.vtotal;
    int ret = drm_mode_set_crtc(cr->id, fb, c->x, c->y, &mode);
    return ret == 0 ? 0 : -22;
}

static int drm_uapi_get_fb(struct drm_mode_fb_cmd* f) {
    if (!f) return -22;
    if (f->fb_id == 0 || f->fb_id == 1) {
        f->fb_id  = 1;
        f->width  = drm_dev.primary_fb.width;
        f->height = drm_dev.primary_fb.height;
        f->pitch  = drm_dev.primary_fb.pitch;
        f->bpp    = drm_dev.primary_fb.bpp;
        f->depth  = 24;
        f->handle = 1;
        return 0;
    }

    int slot = f->fb_id - 2;
    if (slot >= 0 && slot < DRM_MAX_USER_FBS && user_fb_used[slot]) {
        drm_framebuffer_t* fb = &user_fb_pool[slot];
        f->width  = fb->width;
        f->height = fb->height;
        f->pitch  = fb->pitch;
        f->bpp    = fb->bpp;
        f->depth  = 24;
        f->handle = slot + 2;
        return 0;
    }
    return -2;
}

static int drm_uapi_add_fb(struct drm_mode_fb_cmd* f) {
    if (!f) return -22;

    u64 paddr = 0;
    u64 vaddr = 0;
    u64 buf_size = 0;
    u32 pitch = 0;

    if (gem_lookup(f->handle, &paddr, &vaddr, &pitch, &buf_size) != 0) {
        return -2;
    }

    drm_framebuffer_t* fb = drm_framebuffer_create(paddr, (void*)vaddr,
                                                   f->width, f->height,
                                                   f->pitch ? f->pitch : pitch,
                                                   32);
    if (!fb) return -12;

    int slot = drm_user_fb_slot(fb);
    if (slot < 0) return -12;

    f->fb_id = (u32)slot + 2;
    return 0;
}

static int drm_uapi_add_fb2(struct drm_mode_fb_cmd2* f) {
    if (!f) return -22;

    u64 paddr = 0;
    u64 vaddr = 0;
    u64 buf_size = 0;
    u32 pitch = 0;
    u32 bpp = 32;

    if (gem_lookup(f->handles[0], &paddr, &vaddr, &pitch, &buf_size) != 0) {
        return -2;
    }

    drm_framebuffer_t* fb = drm_framebuffer_create(paddr, (void*)vaddr,
                                                   f->width, f->height,
                                                   f->pitches[0] ? f->pitches[0] : pitch,
                                                   bpp);
    if (!fb) return -12;

    int slot = drm_user_fb_slot(fb);
    if (slot < 0) return -12;

    f->fb_id = (u32)slot + 2;
    return 0;
}

static int drm_uapi_rm_fb(unsigned int* fb_id) {
    if (!fb_id) return -22;
    unsigned int id = *fb_id;
    if (id == 1) return -1;

    int slot = id - 2;
    if (slot >= 0 && slot < DRM_MAX_USER_FBS) {
        if (user_fb_used[slot]) {
            drm_framebuffer_destroy(&user_fb_pool[slot]);
            return 0;
        }
    }
    return -2;
}

static int drm_uapi_get_planes(struct drm_mode_get_plane_res* p) {
    if (!p) return -22;
    u32 cap_planes = p->count_planes;
    drm_fill_plane_res(p);
    if (p->plane_id_ptr && cap_planes > 0) {
        ((u32*)p->plane_id_ptr)[0] = 1;
    }
    return 0;
}

static int drm_uapi_get_plane(struct drm_mode_get_plane* p) {
    if (!p) return -22;
    if (p->plane_id != 1) return -2;

    u32 fb_id = 1;
    if (drm_dev.crtc.fb) {
        int slot = drm_user_fb_slot(drm_dev.crtc.fb);
        fb_id = (slot >= 0) ? (u32)slot + 2 : 1;
    }
    u32 cap_formats = p->count_format_types;
    drm_fill_plane(p, drm_dev.crtc.id ? drm_dev.crtc.id : 1, fb_id);

    if (p->format_type_ptr && cap_formats > 0) {
        u32 n = cap_formats;
        if (n > 1) n = 1;
        for (u32 i = 0; i < n; i++) {
            ((u32*)p->format_type_ptr)[i] = (u32)drm_plane_format(i);
        }
    }
    return 0;
}

/* DRM event queue (page-flip completion + vblank), wire format is
 * struct drm_event_vblank (32 bytes) as in Linux uAPI. wlroots-class
 * compositors block in poll() on the DRM fd for flip events; without
 * this the legacy modeset path hangs at the first flip. */
#define DRM_EVENT_VBLANK_TYPE 0x01
#define DRM_EVENT_FLIP_COMPLETE_TYPE 0x02
#define DRM_MODE_PAGE_FLIP_EVENT_FLAG 0x01
#define DRM_VBLANK_EVENT_FLAG 0x04000000u
struct drm_event_vblank_wire {
    u32 type;
    u32 length;
    u64 user_data;
    u32 tv_sec;
    u32 tv_usec;
    u32 sequence;
    u32 crtc_id;
};
#define DRM_EVENT_RING 64
static struct drm_event_vblank_wire drm_event_ring[DRM_EVENT_RING];
static u32 drm_event_head = 0, drm_event_tail = 0, drm_event_count = 0;
static u64 drm_event_seq_total = 0;
int drm_events_pending(void) { return drm_event_count > 0; }
u64 drm_events_seq(void) { return drm_event_seq_total; }
static void drm_event_enqueue(u32 type, u64 user_data, u32 crtc_id) {
    if (drm_event_count >= DRM_EVENT_RING) return;
    u64 ms = sched_uptime_ms();
    struct drm_event_vblank_wire* e = &drm_event_ring[drm_event_head];
    e->type = type;
    e->length = sizeof(*e);
    e->user_data = user_data;
    e->tv_sec = (u32)(ms / 1000);
    e->tv_usec = (u32)((ms % 1000) * 1000);
    e->sequence = (u32)(ms / 16);
    e->crtc_id = crtc_id;
    drm_event_head = (drm_event_head + 1) % DRM_EVENT_RING;
    drm_event_count++;
    drm_event_seq_total++;
}
int drm_pop_event(void* out) {
    if (!drm_event_count) return 0;
    *(struct drm_event_vblank_wire*)out = drm_event_ring[drm_event_tail];
    drm_event_tail = (drm_event_tail + 1) % DRM_EVENT_RING;
    drm_event_count--;
    return 1;
}

static int drm_uapi_page_flip(struct drm_mode_crtc_page_flip* f) {
    if (!f) return -22;
    drm_crtc_t* cr = drm_find_crtc(f->crtc_id ? f->crtc_id : 1);
    if (!cr) return -2;
    drm_framebuffer_t* fb = NULL;
    if (f->fb_id == 1) fb = &drm_dev.primary_fb;
    else {
        int slot = (int)f->fb_id - 2;
        if (slot >= 0 && slot < DRM_MAX_USER_FBS && user_fb_used[slot]) fb = &user_fb_pool[slot];
    }
    if (!fb) return -2;
    if (f->flags & DRM_MODE_PAGE_FLIP_EVENT_FLAG)
        drm_event_enqueue(DRM_EVENT_FLIP_COMPLETE_TYPE, f->user_data, cr->id);
    cr->fb = fb;
    if (cr->id == 1) {
        drm_dev.crtc.fb = fb;
#ifdef CONFIG_I915_HW_BRINGUP
        i915_modeset(fb->paddr, fb->size, &cr->mode, fb->bpp, fb->pitch);
#else
        if (i915_present()) i915_modeset(fb->paddr, fb->size, &cr->mode, fb->bpp, fb->pitch);
#endif
    }
    return 0;
}

static int drm_uapi_wait_vblank(union drm_wait_vblank* v) {
    if (!v) return -22;
    if (v->request.type & DRM_VBLANK_EVENT_FLAG)
        drm_event_enqueue(DRM_EVENT_VBLANK_TYPE, v->request.signal, v->request.type & 0xFF);
    u64 seq = drm_vblank_sequence(v->request.type, v->request.sequence);
    v->reply.type     = v->request.type;
    v->reply.sequence = (u32)seq;
    v->reply.tval_sec  = 0;
    v->reply.tval_usec = 0;
    return 0;
}

static int drm_uapi_gem_create(struct drm_gem_create* g) {
    if (!g || g->size == 0) return -22;

    u64 handle = 0;
    u64 size = 0;
    u64 vaddr = 0;
    u64 paddr = 0;
    u32 pitch = 0;

    if (gem_create_dumb(&handle, (u32)g->size, 1, 8,
                        &pitch, &size, &vaddr, &paddr) != 0) {
        return -12;
    }

    g->handle = (u32)handle;
    g->pad = 0;
    return 0;
}

static int drm_uapi_gem_close(struct drm_gem_close* g) {
    if (!g) return -22;
    return gem_destroy(g->handle) == 0 ? 0 : -2;
}

static int drm_uapi_gem_mmap(struct drm_gem_mmap* m) {
    if (!m) return -22;
    u64 paddr = 0, vaddr = 0, buf_size = 0;
    u32 pitch = 0;
    if (gem_lookup(m->handle, &paddr, &vaddr, &pitch, &buf_size) != 0) return -2;
    m->offset = gem_mmap_offset(m->handle);
    return 0;
}

static int drm_uapi_create_dumb(struct drm_mode_create_dumb* c) {
    if (!c) return -22;

    u32 bpp = c->bpp ? c->bpp : 32;
    u64 handle = 0;
    u64 size = 0;
    u64 vaddr = 0;
    u64 paddr = 0;
    u32 pitch = 0;

    u64 ret = gem_create_dumb(&handle, c->width, c->height, bpp,
                              &pitch, &size, &vaddr, &paddr);
    if (ret != 0) return ret == 1 ? -22 : -12;

    c->handle = (u32)handle;
    c->pitch = pitch;
    c->size = size;
    return 0;
}

static int drm_uapi_map_dumb(struct drm_mode_map_dumb* m) {
    if (!m) return -22;
    u64 paddr = 0, vaddr = 0, buf_size = 0;
    u32 pitch = 0;
    if (gem_lookup(m->handle, &paddr, &vaddr, &pitch, &buf_size) != 0) return -2;
    m->offset = gem_mmap_offset(m->handle);
    return 0;
}

static int drm_uapi_destroy_dumb(struct drm_mode_destroy_dumb* d) {
    if (!d) return -22;
    return gem_destroy(d->handle) == 0 ? 0 : -2;
}

int drm_ioctl(unsigned int cmd, unsigned long arg) {
    if (!drm_uapi_ready()) return -19;

    void* a = (void*)arg;
    switch (cmd) {
        case DRM_IOCTL_VERSION:               return drm_uapi_version((struct drm_version*)a);
        case DRM_IOCTL_GET_UNIQUE:            {
            struct drm_unique* u=(struct drm_unique*)a;
            if(!u) return -22;
            const char uniq[]="pci:0000:00:02.0";
            if(u->unique_len>0 && u->unique){ u32 n=u->unique_len; if(n>sizeof(uniq)) n=sizeof(uniq); for(u32 i=0;i<n;i++) u->unique[i]=uniq[i]; u->unique[n-1]='\0'; }
            u->unique_len=sizeof(uniq)-1;
            return 0;
        }
        case DRM_IOCTL_GET_MAGIC:             { if(a) ((struct drm_auth*)a)->magic=1; return 0; }
        case DRM_IOCTL_AUTH_MAGIC:            return 0;
        case DRM_IOCTL_IRQ_BUSID:             {
            struct drm_irq_busid* b=(struct drm_irq_busid*)a;
            if(!b) return -22;
            const char busid[]="pci:0000:00:02.0";
            if(b->busid_len>0 && b->busid){ u64 n=b->busid_len; if(n>sizeof(busid)) n=sizeof(busid); for(u64 i=0;i<n;i++) b->busid[i]=busid[i]; b->busid[n-1]='\0'; }
            b->busid_len=sizeof(busid)-1;
            return 0;
        }
        case DRM_IOCTL_SET_CLIENT_CAP:        {
            if(a){
                struct drm_set_client_cap* c=(struct drm_set_client_cap*)a;
                /* Accept common caps; ATOMIC/UNIVERSAL_PLANES/WRITEBACK_CONNECTORS are not fully supported but report success to allow probing. */
                (void)c;
            }
            return 0;
        }
        case DRM_IOCTL_GET_CAP:               return drm_uapi_get_cap((struct drm_get_cap*)a);
        case DRM_IOCTL_MODE_GETRESOURCES:     return drm_uapi_get_resources((struct drm_mode_card_res*)a);
        case DRM_IOCTL_MODE_GETCRTC:          return drm_uapi_get_crtc((struct drm_mode_crtc*)a);
        case DRM_IOCTL_MODE_SETCRTC:          return drm_uapi_set_crtc((struct drm_mode_crtc*)a);
        case DRM_IOCTL_MODE_GETENCODER:       return drm_uapi_get_encoder((struct drm_mode_get_encoder*)a);
        case DRM_IOCTL_MODE_GETCONNECTOR:     return drm_uapi_get_connector((struct drm_mode_get_connector*)a);
        case DRM_IOCTL_MODE_GETFB:            {
            struct drm_mode_fb_cmd* f=(struct drm_mode_fb_cmd*)a;
            if(!f) return -22;
            u32 id=f->fb_id?f->fb_id:1;
            drm_framebuffer_t* fb=NULL;
            if(id==1) fb=&drm_dev.primary_fb;
            else { int slot=(int)id-2; if(slot>=0&&slot<DRM_MAX_USER_FBS&&user_fb_used[slot]) fb=&user_fb_pool[slot]; }
            if(!fb) return -22;
            f->width=fb->width; f->height=fb->height; f->pitch=fb->pitch; f->bpp=fb->bpp; f->depth=24; f->handle=id;
            return 0;
        }
        case DRM_IOCTL_MODE_ADDFB:            return drm_uapi_add_fb((struct drm_mode_fb_cmd*)a);
        case DRM_IOCTL_MODE_ADDFB2:           return drm_uapi_add_fb2((struct drm_mode_fb_cmd2*)a);
        case DRM_IOCTL_MODE_GETFB2:           {
            if(a){
                struct drm_mode_fb_cmd2* f=(struct drm_mode_fb_cmd2*)a; u32 id=f->fb_id?f->fb_id:1;
                drm_framebuffer_t* fb=NULL;
                if(id==1) fb=&drm_dev.primary_fb;
                else { int slot=(int)id-2; if(slot>=0&&slot<DRM_MAX_USER_FBS&&user_fb_used[slot]) fb=&user_fb_pool[slot]; }
                if(!fb) return -22;
                memset(f,0,sizeof(*f)); f->fb_id=id; f->width=fb->width; f->height=fb->height;
                f->pixel_format=DRM_FORMAT_XRGB8888; f->pitches[0]=fb->pitch; f->handles[0]=id;
            } return 0; }
        case DRM_IOCTL_MODE_RMFB:             return drm_uapi_rm_fb((unsigned int*)a);
        case DRM_IOCTL_MODE_DIRTYFB:          return 0;
        case DRM_IOCTL_MODE_GETPLANERESOURCES:return drm_uapi_get_planes((struct drm_mode_get_plane_res*)a);
        case DRM_IOCTL_MODE_GETPLANE:         return drm_uapi_get_plane((struct drm_mode_get_plane*)a);
        case DRM_IOCTL_MODE_PAGE_FLIP:        return drm_uapi_page_flip((struct drm_mode_crtc_page_flip*)a);
        case DRM_IOCTL_WAIT_VBLANK:           return drm_uapi_wait_vblank((union drm_wait_vblank*)a);
        case DRM_IOCTL_GEM_CREATE:            return drm_uapi_gem_create((struct drm_gem_create*)a);
        case DRM_IOCTL_GEM_CLOSE:             return drm_uapi_gem_close((struct drm_gem_close*)a);
        case DRM_IOCTL_GEM_MMAP:              return drm_uapi_gem_mmap((struct drm_gem_mmap*)a);
        case DRM_IOCTL_PRIME_HANDLE_TO_FD:    {
            if(!a) return -22;
            struct drm_prime_handle* p=(struct drm_prime_handle*)a;
            u64 pa=0, va=0, sz=0; u32 pi=0;
            if (gem_lookup(p->handle, &pa, &va, &pi, &sz) != 0) return -22;
            extern int utms_fd_alloc_dmabuf(u32 handle);
            int nfd = utms_fd_alloc_dmabuf(p->handle);
            if (nfd < 0) return -24;
            p->fd = nfd;
            return 0;
        }
        case DRM_IOCTL_PRIME_FD_TO_HANDLE:    {
            if(!a) return -22;
            struct drm_prime_handle* p=(struct drm_prime_handle*)a;
            extern int utms_fd_dmabuf_handle(int fd);
            int h = utms_fd_dmabuf_handle(p->fd);
            if (h < 0) return -9;
            p->handle = (u32)h;
            return 0;
        }
        case DRM_IOCTL_MODE_CREATE_DUMB:      return drm_uapi_create_dumb((struct drm_mode_create_dumb*)a);
        case DRM_IOCTL_MODE_MAP_DUMB:         return drm_uapi_map_dumb((struct drm_mode_map_dumb*)a);
        case DRM_IOCTL_MODE_DESTROY_DUMB:     return drm_uapi_destroy_dumb((struct drm_mode_destroy_dumb*)a);
        case DRM_IOCTL_MODE_OBJ_GETPROPERTIES:{ if(a){ struct drm_mode_obj_get_properties* p=(struct drm_mode_obj_get_properties*)a; p->count_props=0; } return 0; }
        case DRM_IOCTL_MODE_OBJ_SETPROPERTY:  return 0;
        case DRM_IOCTL_MODE_GETPROPERTY:     { if(a){ struct drm_mode_get_property* p=(struct drm_mode_get_property*)a; p->count_values=0; p->count_enum_blobs=0; p->flags=0; p->name[0]=0; } return 0; }
        case DRM_IOCTL_MODE_GETPROPBLOB:     { if(a){ struct drm_mode_get_blob* p=(struct drm_mode_get_blob*)a; p->length=0; } return 0; }
        case DRM_IOCTL_MODE_CREATEPROPBLOB:  { if(a){ struct drm_mode_create_blob* p=(struct drm_mode_create_blob*)a; p->blob_id=1; } return 0; }
        case DRM_IOCTL_MODE_DESTROYPROPBLOB: return 0;
        case DRM_IOCTL_GEM_FLINK:            { if(a){ struct drm_gem_flink* f=(struct drm_gem_flink*)a; f->name=f->handle; } return 0; }
        case DRM_IOCTL_GEM_OPEN:             { if(a){ struct drm_gem_open* o=(struct drm_gem_open*)a; o->handle=o->name; o->size=4096; } return 0; }
        case DRM_IOCTL_MODE_CURSOR:
        case DRM_IOCTL_MODE_CURSOR2:         return 0;
        case DRM_IOCTL_SET_MASTER:
        case DRM_IOCTL_DROP_MASTER:          return 0;
        /* Atomic/lease/syncobj stubs - report unsupported safely where appropriate */
        case DRM_IOCTL_MODE_ATOMIC:           return -22; /* EINVAL: no atomic props/objs yet */
        case DRM_IOCTL_MODE_CREATE_LEASE:
        case DRM_IOCTL_MODE_LIST_LEASES:
        case DRM_IOCTL_MODE_GET_LEASE:
        case DRM_IOCTL_MODE_REVOKE_LEASE:     return -22;
        case DRM_IOCTL_SYNCOBJ_CREATE:
        case DRM_IOCTL_SYNCOBJ_DESTROY:
        case DRM_IOCTL_SYNCOBJ_HANDLE_TO_FD:
        case DRM_IOCTL_SYNCOBJ_FD_TO_HANDLE:
        case DRM_IOCTL_SYNCOBJ_WAIT:
        case DRM_IOCTL_SYNCOBJ_RESET:
        case DRM_IOCTL_SYNCOBJ_SIGNAL:        return -22;
        default:                              return -25;
    }
}

u64 drm_mmap_fb(u64 offset, u64 size) {
    (void)size;
    if (offset == 0) {
        return drm_dev.primary_fb.paddr;
    }

    u32 handle = gem_handle_from_offset(offset);
    u64 paddr = 0;
    u64 vaddr = 0;
    u64 buf_size = 0;
    u32 pitch = 0;

    if (handle != 0 && gem_lookup(handle, &paddr, &vaddr, &pitch, &buf_size) == 0) {
        return paddr;
    }
    return 0;
}

drm_cursor_t drm_cursor;

static u32 default_cursor[16 * 16] = {
    0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0xFF000000, 0xFF000000, 0xFF000000, 0xFF000000, 0xFF000000, 0xFF000000, 0xFF000000, 0x00000000, 0x00000000, 0x00000000,
    0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000
};

static void drm_mark_dirty_pixels(u32 px0, u32 py0, u32 px1, u32 py1) {
    u32 cx0 = px0 / CONS_CELL_W;
    u32 cy0 = py0 / 8;
    u32 cx1 = px1 / CONS_CELL_W;
    u32 cy1 = py1 / 8;
    drm_fb_dirty = 1;
    if (cx0 < drm_dirty_x0) drm_dirty_x0 = cx0;
    if (cy0 < drm_dirty_y0) drm_dirty_y0 = cy0;
    if (cx1 > drm_dirty_x1) drm_dirty_x1 = cx1;
    if (cy1 > drm_dirty_y1) drm_dirty_y1 = cy1;
}

void drm_cursor_init(void) {
    drm_cursor.visible = 0;
    drm_cursor.x = 0;
    drm_cursor.y = 0;
    drm_cursor.width = 16;
    drm_cursor.height = 16;
    drm_cursor.image_data = default_cursor;
    drm_cursor.saved_x = 0;
    drm_cursor.saved_y = 0;
    drm_cursor.saved_width = 0;
    drm_cursor.saved_height = 0;
}

void drm_cursor_set_image(u32* image, u32 width, u32 height) {
    if (image && width <= 32 && height <= 32) {
        drm_cursor.image_data = image;
        drm_cursor.width = width;
        drm_cursor.height = height;
    }
}

void drm_cursor_hide(void) {
    if (!drm_cursor.visible || !drm_dev.initialized) return;

    drm_framebuffer_t* fb = &drm_dev.primary_fb;
    u32 wpl = fb->pitch / 4;
    volatile u32* base = (volatile u32*)fb->vaddr;

    for (int dy = 0; dy < drm_cursor.saved_height; dy++) {
        for (int dx = 0; dx < drm_cursor.saved_width; dx++) {
            int px = drm_cursor.saved_x + dx;
            int py = drm_cursor.saved_y + dy;
            if (px >= 0 && px < (int)fb->width && py >= 0 && py < (int)fb->height) {
                base[py * wpl + px] = drm_cursor.saved_bg[dy * (int)drm_cursor.width + dx];
            }
        }
    }

    drm_mark_dirty_pixels((u32)drm_cursor.saved_x, (u32)drm_cursor.saved_y,
                          (u32)(drm_cursor.saved_x + drm_cursor.saved_width),
                          (u32)(drm_cursor.saved_y + drm_cursor.saved_height));
    drm_cursor.visible = 0;
}

void drm_cursor_show(u32 x, u32 y) {
    if (!drm_dev.initialized) return;

    if (drm_cursor.visible) {
        drm_cursor_hide();
    }

    drm_framebuffer_t* fb = &drm_dev.primary_fb;
    u32 wpl = fb->pitch / 4;
    volatile u32* base = (volatile u32*)fb->vaddr;

    drm_cursor.x = x;
    drm_cursor.y = y;
    drm_cursor.saved_x = (int)x;
    drm_cursor.saved_y = (int)y;
    drm_cursor.saved_width = (int)drm_cursor.width;
    drm_cursor.saved_height = (int)drm_cursor.height;

    if (drm_cursor.saved_x + drm_cursor.saved_width > (int)fb->width) {
        drm_cursor.saved_width = (int)fb->width - drm_cursor.saved_x;
    }
    if (drm_cursor.saved_y + drm_cursor.saved_height > (int)fb->height) {
        drm_cursor.saved_height = (int)fb->height - drm_cursor.saved_y;
    }
    if (drm_cursor.saved_width <= 0 || drm_cursor.saved_height <= 0) return;

    for (int dy = 0; dy < drm_cursor.saved_height; dy++) {
        for (int dx = 0; dx < drm_cursor.saved_width; dx++) {
            int px = drm_cursor.saved_x + dx;
            int py = drm_cursor.saved_y + dy;
            drm_cursor.saved_bg[dy * (int)drm_cursor.width + dx] = base[py * wpl + px];
        }
    }

    for (int dy = 0; dy < drm_cursor.saved_height; dy++) {
        for (int dx = 0; dx < drm_cursor.saved_width; dx++) {
            u32 pixel = drm_cursor.image_data[dy * drm_cursor.width + dx];
            if (pixel == 0x00000000) continue;
            int px = drm_cursor.saved_x + dx;
            int py = drm_cursor.saved_y + dy;
            base[py * wpl + px] = pixel;
        }
    }

    drm_mark_dirty_pixels((u32)drm_cursor.saved_x, (u32)drm_cursor.saved_y,
                          (u32)(drm_cursor.saved_x + drm_cursor.saved_width),
                          (u32)(drm_cursor.saved_y + drm_cursor.saved_height));
    drm_flush_sync();
    drm_cursor.visible = 1;
}

void drm_cursor_move(u32 x, u32 y) {
    drm_cursor_show(x, y);
}

void drm_set_boot_framebuffer(void) {
    /* Use the bootloader's linear framebuffer if one was handed to us.  This
     * is only an early-console bonus: native i915 replaces it with a
     * kernel-owned buffer in drm_late_init(), so display bring-up does not
     * depend on GRUB, Limine, or any firmware console. */
    boot_info_t* bi = bootinfo_get();
    if (bi->fb.type == BOOT_FB_RGB && bi->fb.addr &&
        bi->fb.width && bi->fb.height && bi->fb.pitch) {
        drm_set_framebuffer(bi->fb.addr, bi->fb.width, bi->fb.height,
                            bi->fb.pitch, bi->fb.bpp);
        return;
    }
    drm_use_scratch();
}

static const char __drm_name[] __attribute__((section(".module_name"))) = "drm";
static int (*__drm_entry)(void) __attribute__((section(".module_entry"))) = drm_init;
