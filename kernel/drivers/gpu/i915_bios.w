sc.false

fn i915_pick_visible(u64 src, u64 active, u64 pf, u64 pf_enabled) -> u64 {
    u64 v = src;
    if (pf_enabled == 1) {
        if (pf >= 320) {
            if (pf <= 4096) { v = pf; }
        }
    }
    if (active >= 320) {
        if (active <= 4096) { v = active; }
    }
    if (v < 320) { v = src; }
    return(v);
}

fn i915_align_stride(u64 width, u64 bios_stride, u64 pitch) -> u64 {
    u64 min_stride = (width * 4 + 63) & 18446744073709551552;
    u64 s = bios_stride;
    if (s < min_stride) { s = 0; }
    if (s > 16384) { s = 0; }
    if (s == 0) {
        if (pitch >= min_stride) {
            if (pitch <= 16384) { s = pitch; }
        }
    }
    if (s == 0) { s = min_stride; }
    return(s);
}
