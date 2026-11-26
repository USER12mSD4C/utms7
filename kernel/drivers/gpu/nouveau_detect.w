sc.false

fn nouveau_is_gp107(u64 did) -> u64 {
    if (did == 0x1c82) { return(1); }
    if (did == 0x1c83) { return(1); }
    if (did == 0x1c8c) { return(1); }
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
