#include "../../../lib/libc.h"
// net/ip.c
#include "ip.h"
#include "arp.h"
#include "net.h"
#include "ethernet.h"
#include "string.h"
#include "endian.h"

#include "netutil.h"

int ip_send_packet(u32 dst_ip, u8 proto, u8 *data, int len) {
    u8 dst_mac[6];
    u32 src_ip = net_get_ip();
    u8 *src_mac = net_get_mac();
    u32 gateway = net_get_gateway();
    u32 netmask = net_get_netmask();

    if (dst_ip == 0xFFFFFFFF || dst_ip == 0) {
        memset(dst_mac, 0xFF, 6);
    } else {
        u32 target = dst_ip;
        if (netmask != 0 && (dst_ip & netmask) != (src_ip & netmask) && gateway)
            target = gateway;

        int attempts = 0;
        while (attempts < 3) {
            if (arp_cache_lookup(target, dst_mac) == 0) break;
            arp_send_request(target, src_mac, src_ip);
            for (int i = 0; i < 1000000; i++) __asm__ volatile ("pause");
            attempts++;
        }
        if (attempts >= 3) return -1;
    }

    int total = sizeof(ip_hdr_t) + len;
    u8 *pkt = malloc(total);
    if (!pkt) return -1;

    net_ip_build_header(pkt, (u32)total, 0x0100, 64, proto, src_ip, dst_ip);

    memcpy(pkt + sizeof(ip_hdr_t), data, len);
    net_eth_send(dst_mac, ETHERTYPE_IP, pkt, total);
    free(pkt);
    return len;
}

void ip_handle_packet(u8 *pkt, int len, void (*tcp)(u8*,int,u32,u32),
                      void (*udp)(u8*,int,u32,u32), void (*icmp)(u8*,int,u32,u32)) {
    u32 local_ip = net_get_ip();
    if (!net_ip_accept(pkt, (u32)len, local_ip)) return;
    ip_hdr_t *ip = (ip_hdr_t*)pkt;
    int hlen = (int)net_ip_hlen(pkt);
    u32 total = net_ip_total_len(pkt);
    int dlen = (int)total - hlen;
    u8 *data = pkt + hlen;

    switch (ip->protocol) {
        case IP_PROTO_TCP: if (tcp) tcp(data, dlen, ip->src, ip->dst); break;
        case IP_PROTO_UDP: if (udp) udp(data, dlen, ip->src, ip->dst); break;
        case IP_PROTO_ICMP: if (icmp) icmp(data, dlen, ip->src, ip->dst); break;
    }
}
