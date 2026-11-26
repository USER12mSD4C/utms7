#include "../../../lib/libc.h"
// net/arp.c
#include "arp.h"
#include "net.h"
#include "ethernet.h"
#include "string.h"
#include "endian.h"

#include "netutil.h"

#define ARP_CACHE_SIZE 16

static u32 arp_ips[ARP_CACHE_SIZE];
static u32 arp_mac_hi[ARP_CACHE_SIZE];
static u32 arp_mac_lo[ARP_CACHE_SIZE];
static u32 arp_count = 0;

static u32 mac_pack_hi(const u8 *mac) {
    return ((u32)mac[0] << 8) | mac[1];
}

static u32 mac_pack_lo(const u8 *mac) {
    return ((u32)mac[2] << 24) | ((u32)mac[3] << 16) | ((u32)mac[4] << 8) | mac[5];
}

static void mac_unpack(u32 hi, u32 lo, u8 *mac) {
    mac[0] = (hi >> 8) & 0xff;
    mac[1] = hi & 0xff;
    mac[2] = (lo >> 24) & 0xff;
    mac[3] = (lo >> 16) & 0xff;
    mac[4] = (lo >> 8) & 0xff;
    mac[5] = lo & 0xff;
}

void arp_cache_init(void) {
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        arp_ips[i] = 0;
        arp_mac_hi[i] = 0;
        arp_mac_lo[i] = 0;
    }
    arp_count = 0;
}

int arp_cache_lookup(u32 ip, u8 *mac) {
    u32 hi = 0, lo = 0;
    if (net_arp_lookup(arp_ips, arp_mac_hi, arp_mac_lo, arp_count, ip, &hi, &lo)) {
        mac_unpack(hi, lo, mac);
        return 0;
    }
    return -1;
}

void arp_cache_add(u32 ip, u8 *mac) {
    arp_count = net_arp_put(arp_ips, arp_mac_hi, arp_mac_lo, arp_count, ARP_CACHE_SIZE,
                            ip, mac_pack_hi(mac), mac_pack_lo(mac));
}

int arp_cache_dump(char *buf, int max_len) {
    int pos = 0;
    for (u32 i = 0; i < arp_count; i++) {
        if (arp_ips[i] == 0) continue;
        u8 mac[6];
        mac_unpack(arp_mac_hi[i], arp_mac_lo[i], mac);
        pos += snprintf(buf + pos, max_len - pos, "%d.%d.%d.%d -> ",
            (arp_ips[i] >> 24) & 0xFF,
            (arp_ips[i] >> 16) & 0xFF,
            (arp_ips[i] >> 8) & 0xFF,
            arp_ips[i] & 0xFF);
        for (int j = 0; j < 6; j++) {
            pos += snprintf(buf + pos, max_len - pos, "%02x", mac[j]);
            if (j < 5) pos += snprintf(buf + pos, max_len - pos, ":");
        }
        pos += snprintf(buf + pos, max_len - pos, "\n");
    }
    return pos;
}

void arp_send_request(u32 target_ip, u8 *src_mac, u32 src_ip) {
    u8 pkt[28];
    u8 broadcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    u8 zero_mac[6] = {0, 0, 0, 0, 0, 0};
    net_arp_build(pkt, ARP_OP_REQUEST, src_mac, src_ip, zero_mac, target_ip);
    net_eth_send(broadcast, ETHERTYPE_ARP, pkt, 28);
}

void arp_handle_packet(u8 *packet, int len) {
    if (!net_arp_is_valid(packet, (u32)len)) return;
    arp_pkt_t *arp = (arp_pkt_t*)packet;
    u32 op = net_arp_get_op(packet, (u32)len);
    u32 spa = net_arp_get_spa(packet, (u32)len);
    u32 tpa = net_arp_get_tpa(packet, (u32)len);


    if (op == ARP_OP_REQUEST && tpa == net_get_ip()) {
        u8 reply[28];
        net_arp_build(reply, ARP_OP_REPLY, net_get_mac(), net_get_ip(), arp->sha, spa);
        net_eth_send(arp->sha, ETHERTYPE_ARP, reply, 28);
    }

    arp_cache_add(spa, arp->sha);
}
