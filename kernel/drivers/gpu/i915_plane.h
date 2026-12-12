/* C mirror of the Wand plane structs in i915_plane.w.
 * All fields are u32, so the Wand ABI matches this layout exactly.
 */
#ifndef I915_PLANE_H
#define I915_PLANE_H

#include "types.h"

typedef struct {
    u32 stride;
    u32 ctl;
    u32 linoff;
    u32 tileoff;
} i915_plane_out_t;

u32 i915_plane_plan(u32 fb_pitch, u32 bpp, u32 gamma_enable,
                    i915_plane_out_t* out);

typedef struct {
    u32 clock_khz, hdisplay, hsync_start, hsync_end, htotal;
    u32 vdisplay, vsync_start, vsync_end, vtotal;
} i915_edid_mode_t;
u32 i915_edid_parse_preferred(u8* edid, u32 len, i915_edid_mode_t* out);

#endif
