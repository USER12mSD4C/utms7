#include "../../../lib/libc.h"
#include "dhcp.h"
#include "udp.h"
#include "net.h"
#include "string.h"
#include "endian.h"
#include "netutil.h"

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
    u32 len = net_dhcp_build_discover((u8*)&pkt, (u32)ntohl(xid), mac);
    return udp_send(0xFFFFFFFF, DHCP_CLIENT_PORT, DHCP_SERVER_PORT, (u8*)&pkt, (int)len);
}

static int dhcp_send_request(u8 *mac, u32 xid, u32 requested_ip, u32 server_ip) {
    dhcp_pkt_t pkt;
    u32 len = net_dhcp_build_request((u8*)&pkt, (u32)ntohl(xid), mac, (u32)ntohl(requested_ip), (u32)ntohl(server_ip));
    return udp_send(0xFFFFFFFF, DHCP_CLIENT_PORT, DHCP_SERVER_PORT, (u8*)&pkt, (int)len);
}

extern u32 dhcp_magic_ok(u8* pkt, u32 len);
extern u32 dhcp_get_xid(u8* pkt, u32 len);
extern u32 dhcp_get_yiaddr(u8* pkt, u32 len);
extern u32 dhcp_opt_find(u8* pkt, u32 len, u32 code, u8* out, u32 max);

static u32 be32(const u8* p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3]; }

void dhcp_handle_packet(u8 *packet, int len) {
    if (!dhcp_magic_ok(packet, (u32)len)) return;
    u32 xid = dhcp_get_xid(packet, (u32)len);
    if (xid != (u32)ntohl(dhcp_xid)) return;

    u8 v[4];
    u8 msg_type = 0;
    u32 server_ip = 0, subnet_mask = 0, gateway = 0, dns = 0;
    if (dhcp_opt_find(packet, (u32)len, 53, v, 1) == 1) msg_type = v[0];
    if (dhcp_opt_find(packet, (u32)len, 54, v, 4) == 4) server_ip = (u32)ntohl(be32(v));
    if (dhcp_opt_find(packet, (u32)len, 1, v, 4) == 4) subnet_mask = (u32)ntohl(be32(v));
    if (dhcp_opt_find(packet, (u32)len, 3, v, 4) == 4) gateway = (u32)ntohl(be32(v));
    if (dhcp_opt_find(packet, (u32)len, 6, v, 4) == 4) dns = (u32)ntohl(be32(v));

    u32 yi = dhcp_get_yiaddr(packet, (u32)len);
    u32 yi_nbo = htonl(yi);
    if (msg_type == DHCP_OFFER && yi != 0) {
        dhcp_server = server_ip;
        dhcp_send_request(net_get_mac(), dhcp_xid, yi_nbo, server_ip);
    }
    if (msg_type == DHCP_ACK && yi != 0) {
        net_set_ip(yi_nbo);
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

        int rlen = udp_recv(sock, udp_buf, sizeof(udp_buf));
        if (rlen > 0) {
            dhcp_handle_packet(udp_buf, rlen);
            if (dhcp_success) {
                return 0;
            }
        }

        syscall(uSYS_sleep, 1000, 0, 0, 0, 0, 0);
        waited++;

        if (waited == 3 || waited == 6) {
            dhcp_send_discover(mac, dhcp_xid);
        }
    }
    return -1;
}
