#include "../lib/libc.h"
#include "stack/net.h"
#include "stack/dhcp.h"
#include "stack/icmp.h"

#ifndef EEXIST
#define EEXIST 17
#endif

static void write_resolv(u32 dns) {
    if (!dns) return;
    int md = mkdir("/etc", 0755);
    if (md < 0 && errno != EEXIST) {
        /* keep quiet on normal EEXIST; avoid spamming console */
    }
    int fd = open("/etc/resolv.conf", O_WRONLY | O_CREAT | O_TRUNC);
    if (fd >= 0) {
        char buf[64];
        int n = snprintf(buf, sizeof(buf), "nameserver %u.%u.%u.%u\n",
            (dns >> 24) & 0xFF, (dns >> 16) & 0xFF, (dns >> 8) & 0xFF, dns & 0xFF);
        if (n > 0) write(fd, buf, n);
        close(fd);
    }
    fd = open("/etc/net.status", O_WRONLY | O_CREAT | O_TRUNC);
    if (fd >= 0) {
        char buf[128]; int n;
        u32 ip=net_get_ip(), mask=net_get_netmask(), gw=net_get_gateway();
        n = snprintf(buf,sizeof(buf),"ip=%u.%u.%u.%u\n",(ip>>24)&0xFF,(ip>>16)&0xFF,(ip>>8)&0xFF,ip&0xFF); write(fd,buf,n);
        n = snprintf(buf,sizeof(buf),"mask=%u.%u.%u.%u\n",(mask>>24)&0xFF,(mask>>16)&0xFF,(mask>>8)&0xFF,mask&0xFF); write(fd,buf,n);
        n = snprintf(buf,sizeof(buf),"gw=%u.%u.%u.%u\n",(gw>>24)&0xFF,(gw>>16)&0xFF,(gw>>8)&0xFF,gw&0xFF); write(fd,buf,n);
        n = snprintf(buf,sizeof(buf),"dns=%u.%u.%u.%u\n",(dns>>24)&0xFF,(dns>>16)&0xFF,(dns>>8)&0xFF,dns&0xFF); write(fd,buf,n);
        close(fd);
    }
}

static void apply_static(void) {
    net_set_ip(0x0A00020F);
    net_set_netmask(0xFFFFFF00);
    net_set_gateway(0x0A000202);
    net_set_dns(0x08080808);
    write_resolv(0x08080808);
    (void)0;
}

int main(void) {
    if (net_init("/dev/net/eth0") != 0) {
        return 1;
    }

    int fd = net_get_fd();
    if (fd < 0) {
        return 1;
    }

    int dhcp_ok = 0;
    for (int attempt = 0; attempt < 3 && !dhcp_ok; attempt++) {
        if (dhcp_request() == 0) {
            dhcp_ok = 1;
            u32 dns = net_get_dns();
            write_resolv(dns ? dns : 0x08080808);
        } else {
            syscall(uSYS_sleep, 1000, 0, 0, 0, 0, 0);
        }
    }
    if (!dhcp_ok) {
        apply_static();
    }

    u8 buf[2048];
    unsigned int last_renew = getticks();
    unsigned int renew_ms = 60000; /* simple periodic renew attempt */
    while (1) {
        int len = read(fd, buf, sizeof(buf));
        if (len > 0) {
            net_handle_packet(buf, len);
        } else {
            syscall(uSYS_sleep, 50, 0, 0, 0, 0, 0);
        }
        unsigned int now = getticks();
        if (dhcp_ok && (now - last_renew) > renew_ms) {
            last_renew = now;
            if (dhcp_request() == 0) {
                u32 dns = net_get_dns();
                write_resolv(dns ? dns : 0x08080808);
            }
        }
    }
    return 0;
}
