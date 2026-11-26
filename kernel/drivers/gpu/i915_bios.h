#ifndef I915_BIOS_WAND_H
#define I915_BIOS_WAND_H

#include "../include/types.h"

u64 i915_pick_visible(u64 src, u64 active, u64 pf, u64 pf_enabled);
u64 i915_align_stride(u64 width, u64 bios_stride, u64 pitch);

#endif
