sc.false

fn nouveau_is_gp107(u64 did) -> u64 {
    if (did == 0x1c82) { return(1); }
    if (did == 0x1c83) { return(1); }
    if (did == 0x1c8c) { return(1); }
    return(0);
}

fn nouveau_is_gp102(u64 did) -> u64 {
    if (did == 0x1B06) { return(1); }
    if (did == 0x1B01) { return(1); }
    if (did == 0x1B80) { return(1); }
    if (did == 0x1B02) { return(1); }
    if (did == 0x1B82) { return(1); } // GTX 1080 Ti
    return(0);
}

fn nouveau_is_blackwell(u64 did) -> u64 {
    if (did == 0x2F04) { return(1); }
    if (did == 0x2C05) { return(1); }
    if (did == 0x2D18) { return(1); }
    if (did == 0x2D58) { return(1); }
    return(0);
}

// Family codes for log identification: 0=other NVIDIA, 1=GP107 (probed),
// 2=GP102 Pascal, 3=GB203 Blackwell, 4=GB205 Blackwell.
fn nouveau_family(u64 did) -> u64 {
    if (nouveau_is_gp107(did) == 1) { return(1); }
    if (nouveau_is_gp102(did) == 1) { return(2); }
    if (did == 0x2C05) { return(3); }
    if (did == 0x2F04) { return(4); }
    if (nouveau_is_blackwell(did) == 1) { return(4); }
    return(0);
}

fn nouveau_is_supported(u64 vendor, u64 did) -> u64 {
    if (vendor != 0x10de) { return(0); }
    if (nouveau_is_gp107(did) == 1) { return(1); }
    return(0);
}

fn nouveau_is_gtx1050ti(u64 did) -> u64 {
    if (did == 0x1c82) { return(1); }
    return(0);
}

fn nouveau_mmio_bar(u64 did) -> u64 {
    if (nouveau_is_gp107(did) == 1) { return(0); }
    return(0);
}

fn nouveau_fb_bar(u64 did) -> u64 {
    if (nouveau_is_gp107(did) == 1) { return(1); }
    return(1);
}

fn nouveau_mmio_map_size() -> u64 {
    return(0x1000000);
}
