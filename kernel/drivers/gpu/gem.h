#ifndef UTMS_KERNEL_GEM_H
#define UTMS_KERNEL_GEM_H

#include "../../../include/types.h"

/* Implemented in gem.w (Wand), linked as a relocatable object. */
u64 gem_init(void);
u64 gem_create_dumb(u64* handle, u32 width, u32 height, u32 bpp,
                    u32* pitch, u64* size, u64* vaddr, u64* paddr);
u64 gem_lookup(u32 handle, u64* paddr, u64* vaddr, u32* pitch, u64* size);
u64 gem_destroy(u32 handle);
u64 gem_mmap_offset(u32 handle);
u32 gem_handle_from_offset(u64 offset);

/* Called from gem.w; implemented here in C. */
u64 gem_backing_alloc(u64 size, u64* paddr, u64* vaddr, u64* token);
void gem_backing_free(u64 token);
u64 gem_backing_alloc_domain(u64 size, u64* paddr, u64* vaddr, u64* token, u64 domain);
void gem_backing_free_domain(u64 token, u64 domain);

#endif
