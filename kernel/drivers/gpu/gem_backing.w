sc.false

// GEM backing allocator dispatch - Wand. C bad, Wand good.

extern fn kmalloc(u64 size) -> u64;
extern fn kfree(u64 ptr) -> u64;
extern fn memset(u64 ptr, u32 val, u64 size) -> u64;
extern fn amdgpu_present() -> u64;
extern fn i915_present() -> u64;
extern fn amdgpu_gem_alloc(u64 size, u64 paddr_ptr, u64 vaddr_ptr, u64 token_ptr, u32 domain) -> u64;
extern fn amdgpu_gem_free(u64 token, u32 domain) -> u64;
extern fn i915_gem_create(u32 size) -> u64;
extern fn i915_gem_map(u64 handle) -> u64;
extern fn i915_gem_destroy(u64 handle) -> u64;
extern fn i915_gem_phys(u64 handle) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;

fn gem_backing_alloc_domain(u64 size, u64 paddr, u64 vaddr, u64 token, u64 domain) -> u64 {
    if (size == 0) { return(1); }
    if (paddr == 0) { return(1); }
    if (vaddr == 0) { return(1); }
    if (token == 0) { return(1); }

    u64 use_amdgpu = 0;
    if (amdgpu_present() != 0) {
        if (domain != 0) { use_amdgpu = 1; }
    }
    if (use_amdgpu != 0) {
        if (amdgpu_gem_alloc(size, paddr, vaddr, token, (u32)domain) == 0) {
            return(0);
        }
    }

    if (i915_present() != 0) {
        u64 handle = i915_gem_create((u32)size);
        if (handle == 0) { return(1); }
        u64 mem = i915_gem_map(handle);
        if (mem == 0) {
            i915_gem_destroy(handle);
            return(1);
        }
        mem_store_u64(vaddr, mem);
        mem_store_u64(paddr, i915_gem_phys(handle));
        mem_store_u64(token, handle);
        return(0);
    }

    u64 mem = kmalloc(size);
    if (mem == 0) { return(1); }
    memset(mem, 0, size);
    mem_store_u64(vaddr, mem);
    mem_store_u64(paddr, mem);
    mem_store_u64(token, mem);
    return(0);
}

fn gem_backing_alloc(u64 size, u64 paddr, u64 vaddr, u64 token) -> u64 {
    return(gem_backing_alloc_domain(size, paddr, vaddr, token, 0));
}

fn gem_backing_free_domain(u64 token, u64 domain) -> u64 {
    if (token == 0) { return(0); }
    u64 use_amdgpu = 0;
    if (amdgpu_present() != 0) {
        if (domain != 0) { use_amdgpu = 1; }
    }
    if (use_amdgpu != 0) {
        amdgpu_gem_free(token, (u32)domain);
        return(0);
    }
    if (i915_present() != 0) {
        i915_gem_destroy(token);
        return(0);
    }
    kfree(token);
    return(0);
}

fn gem_backing_free(u64 token) -> u64 {
    gem_backing_free_domain(token, 0);
    return(0);
}
