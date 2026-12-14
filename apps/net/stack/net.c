#include "net.h"
#include "ethernet.h"
#include "arp.h"
#include "ip.h"
#include "tcp.h"
#include "udp.h"
#include "dhcp.h"
#include "dns.h"
#include "../../../lib/libc.h"

static u8 our_mac[6];
static u32 our_ip = 0;
static u32 our_netmask = 0;
static u32 our_gateway = 0;
static u32 our_dns = 0;
static int network_ready = 0;
static int net_fd = -1;

int netdev_get_mac(const char *dev_path, u8 *mac) {
    int fd = open(dev_path, O_RDWR);
    if (fd < 0) return -1;
    int ret = ioctl(fd, 0x4E01, mac);
    close(fd);
    return ret;
}

int net_init(const char *dev_path) {
    /* The netdev node may register after this module's init runs
     * (boot-module order); retry briefly instead of giving up. */
    for (int attempt = 0; attempt < 50; attempt++) {
        net_fd = open(dev_path, O_RDWR);
        if (net_fd >= 0) break;
        struct timespec ts = {0, 20000000};
        syscall(35, (long)&ts, 0, 0, 0, 0, 0);
    }
    if (net_fd < 0) {
        printf("Failed to open %s\n", dev_path);
        return -1;
    }

    if (ioctl(net_fd, 0x4E01, our_mac) != 0) {
        our_mac[0] = 0x52; our_mac[1] = 0x54; our_mac[2] = 0x00;
        our_mac[3] = 0x12; our_mac[4] = 0x34; our_mac[5] = 0x56;
    }

    network_ready = 1;
    arp_cache_init();
    udp_init();
    tcp_init();

    printf("Network stack initialized on %s\n", dev_path);
    return 0;
}

void net_handle_packet(u8 *packet, int len) {
    if (len < sizeof(eth_hdr_t)) return;
    eth_hdr_t *eth = (eth_hdr_t*)packet;
    u16 type = ntohs(eth->type);

    switch (type) {
        case ETHERTYPE_ARP:
            arp_handle_packet(packet + sizeof(eth_hdr_t), len - sizeof(eth_hdr_t));
            break;
        case ETHERTYPE_IP:
            ip_handle_packet(packet + sizeof(eth_hdr_t), len - sizeof(eth_hdr_t),
                           tcp_handle_packet, udp_handle_packet, icmp_handle_packet);
            break;
    }
}

void net_eth_send(u8 *dst_mac, u16 type, u8 *data, int len) {
    if (!network_ready || net_fd < 0) return;

    u8 *packet = malloc(len + sizeof(eth_hdr_t));
    if (!packet) return;

    eth_hdr_t *eth = (eth_hdr_t*)packet;
    memcpy(eth->dst, dst_mac, 6);
    memcpy(eth->src, our_mac, 6);
    eth->type = htons(type);
    memcpy(packet + sizeof(eth_hdr_t), data, len);

    write(net_fd, packet, len + sizeof(eth_hdr_t));
    free(packet);
}

u8* net_get_mac(void) { return our_mac; }
u32 net_get_ip(void) { return our_ip; }
u32 net_get_gateway(void) { return our_gateway; }
u32 net_get_netmask(void) { return our_netmask; }
void net_set_ip(u32 ip) { our_ip = ip; }
void net_set_netmask(u32 mask) { our_netmask = mask; }
void net_set_gateway(u32 gw) { our_gateway = gw; }
void net_set_dns(u32 dns) { our_dns = dns; }
u32 net_get_dns(void) { return our_dns; }
int net_is_ready(void) { return network_ready; }
int net_get_fd(void) { return net_fd; }
