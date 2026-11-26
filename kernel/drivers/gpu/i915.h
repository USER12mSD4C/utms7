#ifndef I915_H
#define I915_H

#include "../include/types.h"
#include "../pci/pci.h"

/* Forward declaration; full definition lives in drm.h */
typedef struct drm_display_mode drm_display_mode_t;

int i915_init(pci_dev_t* dev);
u64 i915_gem_create(u32 size);
void i915_gem_destroy(u64 handle);
void* i915_gem_map(u64 handle);
u64 i915_gem_phys(u64 handle);
/* Program the display for an existing framebuffer.  fb_phys/fb_size are the
 * physical address and byte size of the pixel buffer; the driver maps it into
 * the GGTT and uses the resulting offset for the plane surface address.
 */
int i915_modeset(u64 fb_phys, u64 fb_size, const drm_display_mode_t* mode,
                 u32 bpp, u32 pitch);
/* Keep the BIOS/GRUB display mode and only swap the scanout buffer.
 * out_width/out_height receive the detected panel size for console sizing. */
int i915_bios_fb_enable(u64 fb_phys, u64 fb_size, u32 pitch, u32 bpp,
                        u32* out_width, u32* out_height, u32* out_stride);
int i915_bios_pipe_size(u32* out_width, u32* out_height);
int i915_present(void);
int i915_mmio_readonly_enabled(void);
int i915_get_diag(char *out, int max);

#endif
