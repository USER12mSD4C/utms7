sc.false

fn netdev_mac_pack_hi(u8* mac) -> u32 {
    return(((u32)mac[0] << 8) | (u32)mac[1]);
}

fn netdev_mac_pack_lo(u8* mac) -> u32 {
    return(((u32)mac[2] << 24) | ((u32)mac[3] << 16) | ((u32)mac[4] << 8) | (u32)mac[5]);
}

fn netdev_mac_valid(u8* mac) -> u32 {
    if (mac[0] == 0 && mac[1] == 0 && mac[2] == 0 && mac[3] == 0 && mac[4] == 0 && mac[5] == 0) { return(0); }
    return(1);
}
