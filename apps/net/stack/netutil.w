sc.false

// Pure network helpers for the userspace stack.  State is owned by C.

fn net_bswap16(u32 x) -> u32 {
    u32 lo = x & 0xff;
    u32 hi = (x >> 8) & 0xff;
    return((lo << 8) | hi);
}

fn net_bswap32(u32 x) -> u32 {
    u32 b0 = (x >> 24) & 0xff;
    u32 b1 = (x >> 16) & 0xff;
    u32 b2 = (x >> 8) & 0xff;
    u32 b3 = x & 0xff;
    return((b3 << 24) | (b2 << 16) | (b1 << 8) | b0);
}

fn net_checksum_bytes(u8* data, u32 len) -> u32 {
    u32 sum = 0;
    u32 i = 0;
    while (i + 1 < len) {
        u32 w = ((u32)data[i] << 8) | (u32)data[i + 1];
        sum = sum + w;
        i = i + 2;
    }
    if (i < len) {
        sum = sum + ((u32)data[i] << 8);
    }
    while ((sum >> 16) != 0) {
        sum = (sum & 0xffff) + (sum >> 16);
    }
    u32 inv = ~sum;
    return(inv & 0xffff);
}

fn net_checksum_finish(u32 sum) -> u32 {
    while ((sum >> 16) != 0) {
        sum = (sum & 0xffff) + (sum >> 16);
    }
    u32 inv = ~sum;
    return(inv & 0xffff);
}

fn net_checksum_add_bytes(u32 sum, u8* data, u32 len) -> u32 {
    u32 i = 0;
    while (i + 1 < len) {
        u32 w = ((u32)data[i] << 8) | (u32)data[i + 1];
        sum = sum + w;
        i = i + 2;
    }
    if (i < len) {
        sum = sum + ((u32)data[i] << 8);
    }
    return(sum);
}

fn net_arp_lookup(u32* ips, u32* mac_hi, u32* mac_lo, u32 count, u32 ip, u32* out_hi, u32* out_lo) -> u32 {
    for (u32 i = 0; i < count; i++) {
        if (ips[i] == ip) {
            out_hi[0] = mac_hi[i];
            out_lo[0] = mac_lo[i];
            return(1);
        }
    }
    return(0);
}

fn net_arp_put(u32* ips, u32* mac_hi, u32* mac_lo, u32 count, u32 max, u32 ip, u32 hi, u32 lo) -> u32 {
    for (u32 i = 0; i < count; i++) {
        if (ips[i] == ip) {
            mac_hi[i] = hi;
            mac_lo[i] = lo;
            return(count);
        }
        if (ips[i] == 0) {
            ips[i] = ip;
            mac_hi[i] = hi;
            mac_lo[i] = lo;
            return(count + 1);
        }
    }
    if (count < max) {
        ips[count] = ip;
        mac_hi[count] = hi;
        mac_lo[count] = lo;
        return(count + 1);
    }
    for (u32 i = 1; i < max; i++) {
        ips[i - 1] = ips[i];
        mac_hi[i - 1] = mac_hi[i];
        mac_lo[i - 1] = mac_lo[i];
    }
    u32 last = max - 1;
    ips[last] = ip;
    mac_hi[last] = hi;
    mac_lo[last] = lo;
    return(max);
}

// IP header helpers.  hdr is raw IPv4 header bytes.
fn net_ip_version(u8* hdr) -> u32 {
    return(((u32)hdr[0] >> 4) & 0x0f);
}

fn net_ip_hlen(u8* hdr) -> u32 {
    return(((u32)hdr[0] & 0x0f) * 4);
}

fn net_ip_total_len(u8* hdr) -> u32 {
    return(((u32)hdr[2] << 8) | (u32)hdr[3]);
}

fn net_ip_proto(u8* hdr) -> u32 {
    return((u32)hdr[9]);
}

fn net_ip_src(u8* hdr) -> u32 {
    return(((u32)hdr[12] << 24) | ((u32)hdr[13] << 16) | ((u32)hdr[14] << 8) | (u32)hdr[15]);
}

fn net_ip_dst(u8* hdr) -> u32 {
    return(((u32)hdr[16] << 24) | ((u32)hdr[17] << 16) | ((u32)hdr[18] << 8) | (u32)hdr[19]);
}

// Returns 1 if packet is acceptable for local delivery.
fn net_ip_accept(u8* hdr, u32 len, u32 local_ip) -> u32 {
    if (len < 20) { return(0); }
    if (net_ip_version(hdr) != 4) { return(0); }
    u32 hlen = net_ip_hlen(hdr);
    if (hlen < 20) { return(0); }
    if (hlen > len) { return(0); }
    u32 total = net_ip_total_len(hdr);
    if (total < hlen) { return(0); }
    if (total > len) { return(0); }
    if (net_checksum_bytes(hdr, hlen) != 0) { return(0); }
    u32 dst = net_ip_dst(hdr);
    if (local_ip == 0) { return(1); }
    if (dst == local_ip) { return(1); }
    if (dst == 0xffffffff) { return(1); }
    if ((dst & 0xffff0000) == 0xa9fe0000) { return(1); }
    return(0);
}

fn net_icmp_is_echo_request(u8* pkt, u32 len) -> u32 {
    if (len < 8) { return(0); }
    if (pkt[0] == 8) { return(1); }
    return(0);
}

fn net_icmp_is_echo_reply(u8* pkt, u32 len, u32 id, u32 seq) -> u32 {
    if (len < 8) { return(0); }
    if (pkt[0] != 0) { return(0); }
    u32 pid = ((u32)pkt[4] << 8) | (u32)pkt[5];
    u32 pseq = ((u32)pkt[6] << 8) | (u32)pkt[7];
    if (pid == (id & 0xffff) && pseq == (seq & 0xffff)) { return(1); }
    return(0);
}

fn net_checksum_ok(u8* data, u32 len) -> u32 {
    if (net_checksum_bytes(data, len) == 0) { return(1); }
    return(0);
}

// ARP helpers on raw 28-byte ARP packet (network byte order fields).
fn net_arp_get_op(u8* pkt, u32 len) -> u32 {
    if (len < 28) { return(0); }
    return(((u32)pkt[6] << 8) | (u32)pkt[7]);
}

fn net_arp_get_spa(u8* pkt, u32 len) -> u32 {
    if (len < 28) { return(0); }
    return(((u32)pkt[14] << 24) | ((u32)pkt[15] << 16) | ((u32)pkt[16] << 8) | (u32)pkt[17]);
}

fn net_arp_get_tpa(u8* pkt, u32 len) -> u32 {
    if (len < 28) { return(0); }
    return(((u32)pkt[24] << 24) | ((u32)pkt[25] << 16) | ((u32)pkt[26] << 8) | (u32)pkt[27]);
}

fn net_arp_is_valid(u8* pkt, u32 len) -> u32 {
    if (len < 28) { return(0); }
    u32 htype = ((u32)pkt[0] << 8) | (u32)pkt[1];
    u32 ptype = ((u32)pkt[2] << 8) | (u32)pkt[3];
    if (htype != 1) { return(0); }
    if (ptype != 0x0800) { return(0); }
    if (pkt[4] != 6) { return(0); }
    if (pkt[5] != 4) { return(0); }
    u32 op = net_arp_get_op(pkt, len);
    if (op == 1) { return(1); }
    if (op == 2) { return(1); }
    return(0);
}

fn net_arp_build(u8* pkt, u32 op, u8* sha, u32 spa, u8* tha, u32 tpa) -> u32 {
    pkt[0] = 0; pkt[1] = 1;
    pkt[2] = 0x08; pkt[3] = 0x00;
    pkt[4] = 6; pkt[5] = 4;
    pkt[6] = (u8)((op >> 8) & 0xff); pkt[7] = (u8)(op & 0xff);
    for (u32 i = 0; i < 6; i++) { pkt[8 + i] = sha[i]; }
    pkt[14] = (u8)((spa >> 24) & 0xff);
    pkt[15] = (u8)((spa >> 16) & 0xff);
    pkt[16] = (u8)((spa >> 8) & 0xff);
    pkt[17] = (u8)(spa & 0xff);
    for (u32 i = 0; i < 6; i++) { pkt[18 + i] = tha[i]; }
    pkt[24] = (u8)((tpa >> 24) & 0xff);
    pkt[25] = (u8)((tpa >> 16) & 0xff);
    pkt[26] = (u8)((tpa >> 8) & 0xff);
    pkt[27] = (u8)(tpa & 0xff);
    return(28);
}

fn net_dhcp_opt_u8(u8* opt, u32 off, u32 code, u32 val) -> u32 {
    opt[off] = (u8)(code & 0xff);
    opt[off + 1] = 1;
    opt[off + 2] = (u8)(val & 0xff);
    return(off + 3);
}

fn net_dhcp_opt_u16(u8* opt, u32 off, u32 code, u32 val) -> u32 {
    opt[off] = (u8)(code & 0xff);
    opt[off + 1] = 2;
    opt[off + 2] = (u8)((val >> 8) & 0xff);
    opt[off + 3] = (u8)(val & 0xff);
    return(off + 4);
}

fn net_dhcp_opt_u32(u8* opt, u32 off, u32 code, u32 val) -> u32 {
    opt[off] = (u8)(code & 0xff);
    opt[off + 1] = 4;
    opt[off + 2] = (u8)((val >> 24) & 0xff);
    opt[off + 3] = (u8)((val >> 16) & 0xff);
    opt[off + 4] = (u8)((val >> 8) & 0xff);
    opt[off + 5] = (u8)(val & 0xff);
    return(off + 6);
}

fn net_dhcp_opt_end(u8* opt, u32 off) -> u32 {
    opt[off] = 255;
    return(off + 1);
}

fn net_dhcp_init(u8* pkt, u32 xid, u8* mac) -> u32 {
    for (u32 i = 0; i < 548; i++) { pkt[i] = 0; }
    pkt[0] = 1;
    pkt[1] = 1;
    pkt[2] = 6;
    pkt[3] = 0;
    pkt[4] = (u8)((xid >> 24) & 0xff);
    pkt[5] = (u8)((xid >> 16) & 0xff);
    pkt[6] = (u8)((xid >> 8) & 0xff);
    pkt[7] = (u8)(xid & 0xff);
    pkt[10] = 0x80; pkt[11] = 0x00;
    for (u32 i = 0; i < 6; i++) { pkt[28 + i] = mac[i]; }
    pkt[236] = 0x63; pkt[237] = 0x82; pkt[238] = 0x53; pkt[239] = 0x63;
    return(240);
}

fn net_dhcp_build_discover(u8* pkt, u32 xid, u8* mac) -> u32 {
    u32 off = net_dhcp_init(pkt, xid, mac);
    off = net_dhcp_opt_u8(pkt, off, 53, 1);
    off = net_dhcp_opt_u16(pkt, off, 57, 0x0240);
    pkt[off] = 61; pkt[off+1] = 7; pkt[off+2] = 1;
    for (u32 i = 0; i < 6; i++) { pkt[off+3+i] = mac[i]; }
    off = off + 9;
    pkt[off] = 55; pkt[off+1] = 4; pkt[off+2] = 1; pkt[off+3] = 3; pkt[off+4] = 6; pkt[off+5] = 15;
    off = off + 6;
    off = net_dhcp_opt_end(pkt, off);
    return(548);
}

fn net_dhcp_build_request(u8* pkt, u32 xid, u8* mac, u32 requested_ip, u32 server_ip) -> u32 {
    u32 off = net_dhcp_init(pkt, xid, mac);
    off = net_dhcp_opt_u8(pkt, off, 53, 3);
    off = net_dhcp_opt_u32(pkt, off, 50, requested_ip);
    off = net_dhcp_opt_u32(pkt, off, 54, server_ip);
    off = net_dhcp_opt_u16(pkt, off, 57, 0x0240);
    pkt[off] = 61; pkt[off+1] = 7; pkt[off+2] = 1;
    for (u32 i = 0; i < 6; i++) { pkt[off+3+i] = mac[i]; }
    off = off + 9;
    off = net_dhcp_opt_end(pkt, off);
    return(548);
}

// ICMP echo builder.  pkt must have room for 8 + payload_len bytes.
fn net_icmp_build_echo(u8* pkt, u32 type, u32 id, u32 seq, u8* payload, u32 payload_len) -> u32 {
    pkt[0] = (u8)(type & 0xff);
    pkt[1] = 0;
    pkt[2] = 0; pkt[3] = 0;
    pkt[4] = (u8)((id >> 8) & 0xff);
    pkt[5] = (u8)(id & 0xff);
    pkt[6] = (u8)((seq >> 8) & 0xff);
    pkt[7] = (u8)(seq & 0xff);
    for (u32 i = 0; i < payload_len; i++) { pkt[8 + i] = payload[i]; }
    u32 len = 8 + payload_len;
    u32 csum = net_checksum_bytes(pkt, len);
    pkt[2] = (u8)((csum >> 8) & 0xff);
    pkt[3] = (u8)(csum & 0xff);
    return(len);
}

// IPv4 header builder.  Writes 20-byte header, checksum computed over header.
fn net_ip_build_header(u8* pkt, u32 total_len, u32 id, u32 ttl, u32 proto, u32 src, u32 dst) -> u32 {
    pkt[0] = 0x45;
    pkt[1] = 0;
    pkt[2] = (u8)((total_len >> 8) & 0xff);
    pkt[3] = (u8)(total_len & 0xff);
    pkt[4] = (u8)((id >> 8) & 0xff);
    pkt[5] = (u8)(id & 0xff);
    pkt[6] = 0; pkt[7] = 0;
    pkt[8] = (u8)(ttl & 0xff);
    pkt[9] = (u8)(proto & 0xff);
    pkt[10] = 0; pkt[11] = 0;
    pkt[12] = (u8)((src >> 24) & 0xff);
    pkt[13] = (u8)((src >> 16) & 0xff);
    pkt[14] = (u8)((src >> 8) & 0xff);
    pkt[15] = (u8)(src & 0xff);
    pkt[16] = (u8)((dst >> 24) & 0xff);
    pkt[17] = (u8)((dst >> 16) & 0xff);
    pkt[18] = (u8)((dst >> 8) & 0xff);
    pkt[19] = (u8)(dst & 0xff);
    u32 csum = net_checksum_bytes(pkt, 20);
    pkt[10] = (u8)((csum >> 8) & 0xff);
    pkt[11] = (u8)(csum & 0xff);
    return(20);
}

// Pseudo-header checksum for TCP/UDP: src,dst,zero,proto,len16.
fn net_transport_checksum(u32 src, u32 dst, u32 proto, u8* seg, u32 seg_len) -> u32 {
    u32 sum = 0;
    sum = sum + ((src >> 16) & 0xffff) + (src & 0xffff);
    sum = sum + ((dst >> 16) & 0xffff) + (dst & 0xffff);
    sum = sum + proto;
    sum = sum + seg_len;
    sum = net_checksum_add_bytes(sum, seg, seg_len);
    return(net_checksum_finish(sum));
}

// TCP helpers.  All operate on raw header bytes or scalar state.

fn net_tcp_get_src_port(u8* hdr) -> u32 { return(((u32)hdr[0] << 8) | (u32)hdr[1]); }
fn net_tcp_get_dst_port(u8* hdr) -> u32 { return(((u32)hdr[2] << 8) | (u32)hdr[3]); }
fn net_tcp_get_seq(u8* hdr) -> u32 {
    return(((u32)hdr[4] << 24) | ((u32)hdr[5] << 16) | ((u32)hdr[6] << 8) | (u32)hdr[7]);
}
fn net_tcp_get_ack(u8* hdr) -> u32 {
    return(((u32)hdr[8] << 24) | ((u32)hdr[9] << 16) | ((u32)hdr[10] << 8) | (u32)hdr[11]);
}
fn net_tcp_get_data_off(u8* hdr) -> u32 { return((((u32)hdr[12] >> 4) & 0x0f) * 4); }
fn net_tcp_get_flags(u8* hdr) -> u32 { return((u32)hdr[13] & 0x3f); }
fn net_tcp_get_window(u8* hdr) -> u32 { return(((u32)hdr[14] << 8) | (u32)hdr[15]); }

fn net_tcp_has_flag(u32 flags, u32 bit) -> u32 {
    if ((flags & bit) != 0) { return(1); }
    return(0);
}

// Build TCP header.  checksum left 0 for caller to fill after pseudo-header.
fn net_tcp_build_header(u8* hdr, u32 src_port, u32 dst_port, u32 seq, u32 ack,
                        u32 flags, u32 window) -> u32 {
    hdr[0] = (u8)((src_port >> 8) & 0xff); hdr[1] = (u8)(src_port & 0xff);
    hdr[2] = (u8)((dst_port >> 8) & 0xff); hdr[3] = (u8)(dst_port & 0xff);
    hdr[4] = (u8)((seq >> 24) & 0xff); hdr[5] = (u8)((seq >> 16) & 0xff);
    hdr[6] = (u8)((seq >> 8) & 0xff); hdr[7] = (u8)(seq & 0xff);
    hdr[8] = (u8)((ack >> 24) & 0xff); hdr[9] = (u8)((ack >> 16) & 0xff);
    hdr[10] = (u8)((ack >> 8) & 0xff); hdr[11] = (u8)(ack & 0xff);
    hdr[12] = 0x50;
    hdr[13] = (u8)(flags & 0x3f);
    hdr[14] = (u8)((window >> 8) & 0xff); hdr[15] = (u8)(window & 0xff);
    hdr[16] = 0; hdr[17] = 0;
    hdr[18] = 0; hdr[19] = 0;
    return(20);
}

// State transition decision.  Returns action code:
// 0=drop, 1=send_synack, 2=established, 3=send_ack, 4=send_finack_close,
// 5=close_wait_ack, 6=fin_wait2, 7=closed, 8=accept_synrcvd, 9=send_rst
fn net_tcp_input_action(u32 state, u32 flags, u32 has_payload) -> u32 {
    u32 syn = net_tcp_has_flag(flags, 0x02);
    u32 ack = net_tcp_has_flag(flags, 0x10);
    u32 fin = net_tcp_has_flag(flags, 0x01);
    u32 rst = net_tcp_has_flag(flags, 0x04);

    if (rst != 0) { return(7); }

    if (state == 1) {
        if (syn != 0 && ack == 0) { return(1); }
        return(0);
    }
    if (state == 2) {
        if (syn != 0 && ack != 0) { return(3); }
        return(0);
    }
    if (state == 3) {
        if (ack != 0) { return(8); }
        return(0);
    }
    if (state == 4) {
        if (fin != 0) { return(5); }
        if (has_payload != 0) { return(3); }
        if (ack != 0) { return(0); }
        return(0);
    }
    if (state == 5) {
        if (ack != 0) { return(6); }
        return(0);
    }
    if (state == 6) {
        if (fin != 0) { return(4); }
        return(0);
    }
    if (state == 8) {
        if (ack != 0) { return(7); }
        return(0);
    }
    if (state == 9) {
        if (ack != 0) { return(7); }
        return(0);
    }
    return(0);
}

// UDP header builder. Returns 8.
fn net_udp_build_header(u8* hdr, u32 src_port, u32 dst_port, u32 len) -> u32 {
    hdr[0] = (u8)((src_port >> 8) & 0xff); hdr[1] = (u8)(src_port & 0xff);
    hdr[2] = (u8)((dst_port >> 8) & 0xff); hdr[3] = (u8)(dst_port & 0xff);
    hdr[4] = (u8)((len >> 8) & 0xff); hdr[5] = (u8)(len & 0xff);
    hdr[6] = 0; hdr[7] = 0;
    return(8);
}

fn net_udp_get_src_port(u8* hdr) -> u32 { return(((u32)hdr[0] << 8) | (u32)hdr[1]); }
fn net_udp_get_dst_port(u8* hdr) -> u32 { return(((u32)hdr[2] << 8) | (u32)hdr[3]); }
fn net_udp_get_len(u8* hdr) -> u32 { return(((u32)hdr[4] << 8) | (u32)hdr[5]); }

fn net_dns_build_query_header(u8* hdr, u32 id) -> u32 {
    hdr[0] = (u8)((id >> 8) & 0xff); hdr[1] = (u8)(id & 0xff);
    hdr[2] = 0x01; hdr[3] = 0x00;
    hdr[4] = 0x00; hdr[5] = 0x01;
    hdr[6] = 0; hdr[7] = 0; hdr[8] = 0; hdr[9] = 0; hdr[10] = 0; hdr[11] = 0;
    return(12);
}

fn net_ip_checksum_ok(u8* hdr, u32 hlen) -> u32 {
    if (net_checksum_bytes(hdr, hlen) == 0) { return(1); }
    return(0);
}

fn net_tcp_checksum_ok(u32 src, u32 dst, u8* seg, u32 seg_len) -> u32 {
    if (net_transport_checksum(src, dst, 6, seg, seg_len) == 0) { return(1); }
    return(0);
}

fn net_udp_checksum_ok(u32 src, u32 dst, u8* seg, u32 seg_len) -> u32 {
    u32 csum = ((u32)seg[6] << 8) | (u32)seg[7];
    if (csum == 0) { return(1); }
    if (net_transport_checksum(src, dst, 17, seg, seg_len) == 0) { return(1); }
    return(0);
}
