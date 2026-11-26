#include "../../../include/config.h"
#ifdef CONFIG_AMDGPU

#include "amdgpu.h"
#include "../../core/memory.h"
#include "../../../include/string.h"

/*
 * GEM/BO backing separation for amdgpu.
 *
 * Domains are intentionally simple for staged bringup:
 *  0 = system RAM (kmalloc-backed, identity paddr for now)
 *  1 = GTT  (skeleton: falls back to system RAM until GMC/GART enabled)
 *  2 = VRAM (skeleton: falls back to system RAM until GMC enabled)
 *
 * When CONFIG_AMDGPU_GEM_VRAM is enabled, the amdgpu path owns allocation
 * policy; drm/gem_backing.c can route to it without knowing VRAM details.
 */

enum {
    AMDGPU_GEM_DOMAIN_SYSTEM = 0,
    AMDGPU_GEM_DOMAIN_GTT    = 1,
    AMDGPU_GEM_DOMAIN_VRAM   = 2,
};

u64 amdgpu_gem_alloc(u64 size, u64 *paddr, u64 *vaddr, u64 *token, u32 domain) {
    if (size == 0 || !paddr || !vaddr || !token) return 1;

#ifdef CONFIG_AMDGPU_GEM_VRAM
    /* Staged: GTT/VRAM allocators plug in here once GMC/GART is initialized. */
    if (domain == AMDGPU_GEM_DOMAIN_GTT || domain == AMDGPU_GEM_DOMAIN_VRAM) {
        const amdgpu_device_t *adev = amdgpu_get_device();
        if (!adev || !adev->gmc.initialized) {
            /* Safe fallback: no VRAM programming, keep system backing. */
            domain = AMDGPU_GEM_DOMAIN_SYSTEM;
        } else {
            /* Placeholder until real VRAM/GTT allocator lands with GMC. */
            domain = AMDGPU_GEM_DOMAIN_SYSTEM;
        }
    }
#else
    (void)domain;
#endif

    void *mem = kmalloc(size);
    if (!mem) return 1;
    memset(mem, 0, (u64)size);
    *vaddr = (u64)mem;
    *paddr = (u64)mem;
    *token = (u64)mem;
    return 0;
}

void amdgpu_gem_free(u64 token, u32 domain) {
    (void)domain;
    if (token == 0) return;
    kfree((void *)token);
}

#else

#include "../../../include/types.h"
u64 amdgpu_gem_alloc(u64 size, u64 *paddr, u64 *vaddr, u64 *token, u32 domain) {
    (void)size; (void)paddr; (void)vaddr; (void)token; (void)domain; return 1;
}
void amdgpu_gem_free(u64 token, u32 domain) { (void)token; (void)domain; }

#endif
