#include "../lib/libc.h"
#include "stack/net.h"

static void print_ip(const char* name, u32 ip) {
    printf("%s%u.%u.%u.%u\n", name, (ip>>24)&0xFF,(ip>>16)&0xFF,(ip>>8)&0xFF,ip&0xFF);
}

static int read_status_ip(const char* key, u32* out){
    int fd=open("/etc/net.status",0); if(fd<0) return 0;
    char buf[256]; int n=read(fd,buf,sizeof(buf)-1); close(fd); if(n<=0) return 0; buf[n]=0;
    char* p=strstr(buf,key); if(!p) return 0; p+=strlen(key);
    unsigned a,b,c,d; if(sscanf(p,"%u.%u.%u.%u",&a,&b,&c,&d)==4){*out=(a<<24)|(b<<16)|(c<<8)|d; return 1;} return 0;
}
int main(int argc, char** argv) {
    (void)argc; (void)argv;
    u32 ip=net_get_ip(), mask=net_get_netmask(), gw=net_get_gateway(), dns=net_get_dns();
    if (!net_is_ready() || ip==0) {
        read_status_ip("ip=", &ip); read_status_ip("mask=", &mask); read_status_ip("gw=", &gw); read_status_ip("dns=", &dns);
    }
    u8* mac = net_get_mac();
    printf("eth0: mac=%02x:%02x:%02x:%02x:%02x:%02x\n", mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
    print_ip("  ip=", ip); print_ip("  mask=", mask); print_ip("  gw=", gw); print_ip("  dns=", dns);
    return 0;
}
