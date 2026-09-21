#include "../lib/libc.h"
#include "stack/net.h"
#include "stack/dhcp.h"
#include "stack/icmp.h"

int main(void) {
    printf("[NETD]: Starting network daemon...\n");

    if (net_init("/dev/net/eth0") != 0) {
        printf("[NETD]: Failed to initialize network stack\n");
        return 1;
    }

    int fd = net_get_fd();
    if (fd < 0) {
        printf("[NETD]: Failed to get network fd\n");
        return 1;
    }

    printf("[NETD]: Requesting DHCP...\n");
    if (dhcp_request() == 0) {
        u32 ip = net_get_ip();
        u32 gw = net_get_gateway();
        printf("[NETD]: IP=%d.%d.%d.%d GW=%d.%d.%d.%d\n",
            (ip >> 24) & 0xFF, (ip >> 16) & 0xFF,
            (ip >> 8) & 0xFF, ip & 0xFF,
            (gw >> 24) & 0xFF, (gw >> 16) & 0xFF,
            (gw >> 8) & 0xFF, gw & 0xFF);
    } else {
        printf("[NETD]: DHCP failed, using static IP 10.0.2.15\n");
        net_set_ip(0x0A00020F);
        net_set_netmask(0xFFFFFF00);
        net_set_gateway(0x0A000202);
    }

    printf("[NETD]: Listening for packets...\n");

    syscall(320, 2000, 0, 0, 0, 0, 0);

    u8 buf[2048];
    while (1) {
        int len = read(fd, buf, sizeof(buf));
        if (len > 0) {
            net_handle_packet(buf, len);
        }
        syscall(320, 100, 0, 0, 0, 0, 0);
    }

    return 0;
}
