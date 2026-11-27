sc.false

// Pure capability lookup. No module state: this object links directly into
// the C kernel, and Wand globals are not backed by storage in that build mode.
// 0 means unsupported; the C ioctl wrapper turns that into -EINVAL.

fn drm_cap_value(u64 cap) -> u64 {
    if (cap == 1) {
        return(1);
    }
    if (cap == 4) {
        return(1);
    }
    if (cap == 5) {
        return(1);
    }
    if (cap == 6) {
        return(1);
    }
    if (cap == 8) {
        return(64);
    }
    if (cap == 9) {
        return(64);
    }
    return(0);
}
