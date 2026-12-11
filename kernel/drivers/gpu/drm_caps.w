sc.false

// Pure capability lookup. No module state: this object links directly into
// the C kernel, and Wand globals are not backed by storage in that build mode.
// 0 means unsupported; the C ioctl wrapper turns that into -EINVAL.

fn drm_cap_value(u64 cap) -> u64 {
    if (cap == 1) { return(1); }
    if (cap == 2) { return(0); }
    if (cap == 3) { return(64); }
    if (cap == 4) { return(0); }
    if (cap == 5) { return(3); }
    if (cap == 6) { return(1); }
    if (cap == 7) { return(0); }
    if (cap == 8) { return(64); } // CURSOR_WIDTH: modesetting treats success+0 as a 0x0 cursor and faults
    if (cap == 9) { return(64); } // CURSOR_HEIGHT
    if (cap == 0x10) { return(0); }
    if (cap == 0x12) { return(1); }
    if (cap == 0x13) { return(1); }
    if (cap == 0x14) { return(0); }
    return(0);
}
