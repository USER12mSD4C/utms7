sc.false

// Gen6/ILK plane setup, following Linux 7.2.1
// drivers/gpu/drm/i915/display/i9xx_plane.c:
//   i9xx_plane_ctl()
//   i9xx_plane_update_noarm()
//   i9xx_plane_update_arm()
//
// Pure arithmetic only: the C shim performs the MMIO writes.  Wand globals
// have no backing storage in directly linked -fo objects, so none are used.

const DISP_ENABLE = 0x80000000;
const DISP_PIPE_GAMMA_ENABLE = 0x40000000;
const DISP_FORMAT_BGRX888 = 0x18000000;
const DISP_TRICKLE_FEED_DISABLE = 0x00004000;

struct WI915PlaneOut version 1 {
    u32 stride version 1;
    u32 ctl version 1;
    u32 linoff version 1;
    u32 tileoff version 1;
}

struct WI915EdidMode version 1 {
    u32 clock_khz version 1;
    u32 hdisplay version 1;
    u32 hsync_start version 1;
    u32 hsync_end version 1;
    u32 htotal version 1;
    u32 vdisplay version 1;
    u32 vsync_start version 1;
    u32 vsync_end version 1;
    u32 vtotal version 1;
}

// Parse EDID block 0 preferred detailed timing (offset 54). Validates the
// 00 FF FF FF FF FF FF 00 header and the block checksum. Returns 1 on
// success. Field layout per EDID 1.4 detailed timing descriptor.
fn i915_edid_parse_preferred(u8* edid, u32 len, WI915EdidMode* out*o) -> u32 {
    if (len < 128) { return(0); }
    if (edid[0] != 0 || edid[1] != 255 || edid[2] != 255 || edid[3] != 255 ||
        edid[4] != 255 || edid[5] != 255 || edid[6] != 255 || edid[7] != 0) {
        return(0);
    }
    u32 sum = 0;
    u32 i = 0;
    while (i < 128) { sum = sum + edid[i]; i = i + 1; }
    if ((sum & 255) != 0) { return(0); }
    u8* d = edid + 54;
    u32 clock_raw = (u32)d[0] | ((u32)d[1] << 8);
    if (clock_raw == 0) { return(0); }
    u32 hactive = (u32)d[2] | (((u32)d[4] >> 4) << 8);
    u32 hblank = (u32)d[3] | (((u32)d[4] & 15) << 8);
    u32 vactive = (u32)d[5] | (((u32)d[7] >> 4) << 8);
    u32 vblank = (u32)d[6] | (((u32)d[7] & 15) << 8);
    u32 hfront = (u32)d[8] | (((u32)d[10] & 192) << 2);
    u32 hwidth = (u32)d[9] | (((u32)d[10] & 48) << 4);
    u32 vfront = ((u32)d[11] >> 4) | (((u32)d[10] & 12) << 2);
    u32 vwidth = ((u32)d[11] & 15) | (((u32)d[10] & 3) << 4);
    if (hactive == 0 || vactive == 0) { return(0); }
    out->clock_khz = clock_raw * 10;
    out->hdisplay = hactive;
    out->hsync_start = hactive + hfront;
    out->hsync_end = hactive + hfront + hwidth;
    out->htotal = hactive + hblank;
    out->vdisplay = vactive;
    out->vsync_start = vactive + vfront;
    out->vsync_end = vactive + vfront + vwidth;
    out->vtotal = vactive + vblank;
    return(1);
}

// Plan a linear XRGB8888 plane on top of an already active CRTC mode.
//
// stride is the framebuffer pitch in bytes.  It MUST equal the row size used
// by the console renderer: if the plane fetches rows with a different stride
// than the CPU writes them, every displayed line starts at the wrong offset
// and the image turns into diagonal "lines in random places".
//
// PIPESRC belongs to the CRTC, not the plane.  When we keep the BIOS mode we
// leave it untouched -- writing a guessed source size was the other cause of
// the torn display.
fn i915_plane_plan(u32 fb_pitch, u32 bpp, u32 gamma_enable,
                   WI915PlaneOut* out*o) -> u32 {
    if (fb_pitch == 0) { return(0); }
    if ((bpp / 8) != 4) { return(0); }

    out->stride = fb_pitch;

    u32 ctl = DISP_ENABLE | DISP_FORMAT_BGRX888 | DISP_TRICKLE_FEED_DISABLE;
    if (gamma_enable != 0) { ctl = ctl | DISP_PIPE_GAMMA_ENABLE; }
    out->ctl = ctl;

    out->linoff = 0;
    out->tileoff = 0;
    return(1);
}
