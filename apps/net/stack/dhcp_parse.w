sc.false

fn dhcp_magic_ok(u8* pkt, u32 len) -> u32 {
    if (len < 240) { return(0); }
    if (pkt[236] == 0x63 && pkt[237] == 0x82 && pkt[238] == 0x53 && pkt[239] == 0x63) { return(1); }
    return(0);
}

fn dhcp_get_xid(u8* pkt, u32 len) -> u32 {
    if (len < 8) { return(0); }
    return(((u32)pkt[4] << 24) | ((u32)pkt[5] << 16) | ((u32)pkt[6] << 8) | (u32)pkt[7]);
}

fn dhcp_get_yiaddr(u8* pkt, u32 len) -> u32 {
    if (len < 20) { return(0); }
    return(((u32)pkt[16] << 24) | ((u32)pkt[17] << 16) | ((u32)pkt[18] << 8) | (u32)pkt[19]);
}

fn dhcp_opt_find(u8* pkt, u32 len, u32 code, u8* out, u32 max) -> u32 {
    if (len < 240) { return(0); }
    u32 i = 240;
    while (i < len) {
        u32 c = (u32)pkt[i];
        if (c == 255) { return(0); }
        if (c == 0) { i = i + 1; }
        else {
            if (i + 1 >= len) { return(0); }
            u32 l = (u32)pkt[i + 1];
            if (i + 2 + l > len) { return(0); }
            if (c == code) {
                u32 n = l;
                if (n > max) { n = max; }
                for (u32 j = 0; j < n; j++) { out[j] = pkt[i + 2 + j]; }
                return(l);
            }
            i = i + 2 + l;
        }
    }
    return(0);
}
