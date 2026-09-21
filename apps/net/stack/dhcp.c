#include "../../../lib/libc.h"
#include "dhcp.h"
#include "udp.h"
#include "net.h"
#include "string.h"
#include "endian.h"

#define DHCP_SERVER_PORT 67
#define DHCP_CLIENT_PORT 68
#define DHCP_MAGIC_COOKIE 0x63825363

#define DHCP_DISCOVER 1
#define DHCP_OFFER 2
#define DHCP_REQUEST 3
#define DHCP_ACK 5

typedef struct {
    u8 op;
    u8 htype;
    u8 hlen;
    u8 hops;
    u32 xid;
    u16 secs;
    u16 flags;
    u32 ciaddr;
    u32 yiaddr;
    u32 siaddr;
    u32 giaddr;
    u8 chaddr[16];
    u8 sname[64];
    u8 file[128];
    u32 magic;
    u8 options[308];
} __attribute__((packed)) dhcp_pkt_t;

static u32 dhcp_xid = 0;
static u32 dhcp_server = 0;
static int dhcp_success = 0;

static int dhcp_send_discover(u8 *mac, u32 xid) {
    dhcp_pkt_t pkt;
    u8 *opt;

    memset(&pkt, 0, sizeof(pkt));

    pkt.op = 1;
    pkt.htype = 1;
    pkt.hlen = 6;
    pkt.xid = xid;
    memcpy(pkt.chaddr, mac, 6);
    pkt.magic = htonl(DHCP_MAGIC_COOKIE);

    opt = pkt.options;
    *opt++ = 53;
    *opt++ = 1;
    *opt++ = DHCP_DISCOVER;

    *opt++ = 55;
    *opt++ = 4;
    *opt++ = 1;
    *opt++ = 3;
    *opt++ = 6;
    *opt++ = 15;

    *opt++ = 255;

    int ret = udp_send(0xFFFFFFFF, DHCP_CLIENT_PORT, DHCP_SERVER_PORT, (u8*)&pkt, opt - (u8*)&pkt);
    printf("DHCP DISCOVER sent: %d bytes, ret=%d\n", (int)(opt - (u8*)&pkt), ret);
    return ret;
}

static int dhcp_send_request(u8 *mac, u32 xid, u32 requested_ip, u32 server_ip) {
    dhcp_pkt_t pkt;
    u8 *opt;

    memset(&pkt, 0, sizeof(pkt));

    pkt.op = 1;
    pkt.htype = 1;
    pkt.hlen = 6;
    pkt.xid = xid;
    memcpy(pkt.chaddr, mac, 6);
    pkt.magic = htonl(DHCP_MAGIC_COOKIE);

    opt = pkt.options;
    *opt++ = 53;
    *opt++ = 1;
    *opt++ = DHCP_REQUEST;

    *opt++ = 50;
    *opt++ = 4;
    memcpy(opt, &requested_ip, 4);
    opt += 4;

    *opt++ = 54;
    *opt++ = 4;
    memcpy(opt, &server_ip, 4);
    opt += 4;

    *opt++ = 255;

    printf("DHCP REQUEST sent\n");
    return udp_send(0xFFFFFFFF, DHCP_CLIENT_PORT, DHCP_SERVER_PORT, (u8*)&pkt, opt - (u8*)&pkt);
}

void dhcp_handle_packet(u8 *packet, int len) {
    dhcp_pkt_t *pkt = (dhcp_pkt_t*)packet;

    if (len < (int)(sizeof(dhcp_pkt_t) - sizeof(pkt->options))) return;
    if (ntohl(pkt->magic) != DHCP_MAGIC_COOKIE) return;
    if (pkt->xid != dhcp_xid) return;

    u8 *opt = pkt->options;
    u8 *end = (u8*)packet + len;
    u8 msg_type = 0;
    u32 server_ip = 0;
    u32 subnet_mask = 0;
    u32 gateway = 0;
    u32 dns = 0;

    while (opt < end && *opt != 255) {
        u8 code = *opt++;
        if (opt >= end) break;
        u8 length = *opt++;
        if (opt + length > end) break;

        if (code == 53 && length == 1) msg_type = *opt;
        if (code == 54 && length == 4) memcpy(&server_ip, opt, 4);
        if (code == 1 && length == 4) memcpy(&subnet_mask, opt, 4);
        if (code == 3 && length == 4) memcpy(&gateway, opt, 4);
        if (code == 6 && length == 4) memcpy(&dns, opt, 4);

        opt += length;
    }

    if (msg_type == DHCP_OFFER && pkt->yiaddr != 0) {
        printf("DHCP OFFER received\n");
        dhcp_server = server_ip;
        dhcp_send_request(net_get_mac(), dhcp_xid, pkt->yiaddr, server_ip);
    }

    if (msg_type == DHCP_ACK && pkt->yiaddr != 0) {
        printf("DHCP ACK received\n");
        net_set_ip(pkt->yiaddr);
        if (subnet_mask) net_set_netmask(subnet_mask);
        if (gateway) net_set_gateway(gateway);
        if (dns) net_set_dns(dns);
        dhcp_success = 1;
    }
}

int dhcp_request(void) {
    int sock = udp_bind(DHCP_CLIENT_PORT);
    if (sock < 0) return -1;

    int net_fd = net_get_fd();
    if (net_fd < 0) return -1;

    u8 mac[6];
    memcpy(mac, net_get_mac(), 6);

    dhcp_success = 0;
    dhcp_xid = htonl(0x12345678);
    dhcp_send_discover(mac, dhcp_xid);

    u8 pkt_buf[2048];
    u8 udp_buf[1024];
    int waited = 0;
    int timeout = 10;

    while (waited < timeout) {
        int plen = read(net_fd, pkt_buf, sizeof(pkt_buf));
        if (plen > 0) {
            net_handle_packet(pkt_buf, plen);
        }

        int rlen = udp_recv(udp_buf, sizeof(udp_buf));
        if (rlen > 0) {
            dhcp_handle_packet(udp_buf, rlen);
            if (dhcp_success) {
                return 0;
            }
        }

        syscall(320, 1000, 0, 0, 0, 0, 0);
        waited++;

        if (waited == 3 || waited == 6) {
            dhcp_send_discover(mac, dhcp_xid);
        }
    }
    return -1;
}
