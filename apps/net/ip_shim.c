#include "../../lib/libc.h"
#include "stack/net.h"
extern int ip_main(int argc, char** argv);
static unsigned read_status_ip(const char* key){
    int fd=open("/etc/net.status",0); if(fd<0) return 0; char buf[256]; int n=read(fd,buf,sizeof(buf)-1); close(fd); if(n<=0) return 0; buf[n]=0;
    char* p=strstr(buf,key); if(!p) return 0; p+=strlen(key); unsigned a,b,c,d; if(sscanf(p,"%u.%u.%u.%u",&a,&b,&c,&d)==4) return (a<<24)|(b<<16)|(c<<8)|d; return 0;
}
int uz_puts(const char* s){ write(1,s,strlen(s)); return 0; }
int uz_print_ip(const char* name, unsigned int ip){
    if(ip==0){ const char* k=(strstr(name,"ip=")||strstr(name,"addr "))?"ip=":strstr(name,"mask=")?"mask=":(strstr(name,"gw=")||strstr(name,"via "))?"gw=":strstr(name,"dns=")?"dns=":0; if(k){ unsigned v=read_status_ip(k); if(v) ip=v; } }
    printf("%s%u.%u.%u.%u\n", name, (ip>>24)&0xFF,(ip>>16)&0xFF,(ip>>8)&0xFF,ip&0xFF); return 0; }
int uz_print_mac(unsigned char* mac){ printf("eth0: mac=%02x:%02x:%02x:%02x:%02x:%02x\n", mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]); return 0; }
int main(int argc, char** argv){ return ip_main(argc, argv); }
