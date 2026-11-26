#include "../../lib/libc.h"
#include "stack/net.h"
#include "stack/dhcp.h"
#include "stack/icmp.h"
#include "stack/arp.h"

static void out(const char* s) { write(1, s, strlen(s)); }
static void put_num(long v) {
    char buf[24]; int i = 0;
    if (v == 0) { out("0"); return; }
    if (v < 0) { out("-"); v = -v; }
    while (v > 0) { buf[i++] = '0' + (v % 10); v /= 10; }
    while (i-- > 0) write(1, &buf[i], 1);
}
static void put_ip(u32 ip) {
    put_num((ip>>24)&0xff); out(".");
    put_num((ip>>16)&0xff); out(".");
    put_num((ip>>8)&0xff); out(".");
    put_num(ip&0xff);
}

static void poll_net(int ms) {
    int fd = net_get_fd();
    u8 buf[2048];
    int loops = ms / 10;
    if (loops < 1) loops = 1;
    for (int i = 0; i < loops; i++) {
        int len = read(fd, buf, sizeof(buf));
        if (len > 0) net_handle_packet(buf, len);
        syscall(uSYS_sleep, 10, 0, 0, 0, 0, 0);
    }
}


int main(int argc, char** argv) {
    (void)argc; (void)argv;
    int fails = 0;
    out("nettest: start\n");

    if (net_init("/dev/net/eth0") != 0) {
        out("nettest: net_init failed\n");
        out("nettest: FAILED (1 failures)\n");
        return 1;
    }
    {
        u8 m[6]={0};
        int r = ioctl(net_get_fd(), 0x4E01, m);
        out("nettest: ioctl_mac ret="); put_num(r); out(" mac=");
        for (int i=0;i<6;i++){ char h[3]; h[0]="0123456789abcdef"[m[i]>>4]; h[1]="0123456789abcdef"[m[i]&15]; h[2]=0; out(h); if(i<5) out(":"); }
        out("\n");
        u8 *gm = net_get_mac();
        out("nettest: net_mac=");
        for (int i=0;i<6;i++){ char h[3]; h[0]="0123456789abcdef"[gm[i]>>4]; h[1]="0123456789abcdef"[gm[i]&15]; h[2]=0; out(h); if(i<5) out(":"); }
        out("\n");
    }
    {
        int fd = net_get_fd();
        u8 buf[2048];
        int got = 0;
        for (int i=0; i<200; i++) {
            int len = read(fd, buf, sizeof(buf));
            if (len > 0) { got++; if (got <= 3) { out("nettest: rx len="); put_num(len); out("\n"); } }
            syscall(uSYS_sleep, 10, 0, 0, 0, 0, 0);
        }
        out("nettest: rx_pre="); put_num(got); out("\n");
    }

    out("nettest: dhcp...\n");
    int dhcp = dhcp_request();
    u32 ip = net_get_ip();
    u32 gw = net_get_gateway();
    if (dhcp == 0 && ip != 0) {
        out("nettest: dhcp ok ip="); put_ip(ip); out(" gw="); put_ip(gw); out("\n");
    } else {
        out("nettest: dhcp failed, static fallback\n");
        net_set_ip(0x0A00020F);
        net_set_netmask(0xFFFFFF00);
        net_set_gateway(0x0A000202);
        ip = net_get_ip(); gw = net_get_gateway();
    }
    if (ip == 0) { out("nettest: no ip\n"); fails++; }

    out("nettest: arp gateway...\n");
    u8 mac[6];
    int arp_ok = -1;
    if (gw != 0) {
        for (int i = 0; i < 50 && arp_ok != 0; i++) {
            if (arp_cache_lookup(gw, mac) == 0) { arp_ok = 0; break; }
            arp_send_request(gw, net_get_mac(), ip);
            poll_net(100);
            if (arp_cache_lookup(gw, mac) == 0) { arp_ok = 0; break; }
        }
    }
    if (arp_ok == 0) out("nettest: arp ok\n");
    else { out("nettest: arp miss\n"); fails++; }

    out("nettest: ping gateway...\n");
    int ping_ok = -1;
    if (gw != 0) {
        for (int i = 0; i < 4 && ping_ok != 0; i++) {
            icmp_clear_ping_received();
            icmp_set_ping_target(gw);
            icmp_send_request(gw, 0x1234, (u16)(i + 1));
            for (int w = 0; w < 300; w++) {
                poll_net(10);
                if (icmp_get_ping_received()) { ping_ok = 0; break; }
            }
        }
    }
    if (ping_ok == 0) out("nettest: ping ok\n");
    else { out("nettest: ping failed\n"); fails++; }

    out("nettest: ");
    if (fails == 0) { out("PASSED (0 failures)\n"); return 0; }
    out("FAILED ("); put_num(fails); out(" failures)\n");
    return 1;
}
