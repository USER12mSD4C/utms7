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

#endif
