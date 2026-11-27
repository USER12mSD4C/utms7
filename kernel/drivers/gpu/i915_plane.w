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
