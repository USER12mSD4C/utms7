#include "../../lib/libc.h"
extern int netsmoke_run(void);
int uz_puts(const char* s){ write(1,s,strlen(s)); return 0; }
static int file_has(const char* path, const char* needle){
    int fd=open(path,0); if(fd<0) return 0; char buf[512]; int n=read(fd,buf,sizeof(buf)-1); close(fd);
    if(n<=0) return 0; buf[n]=0; return strstr(buf,needle)!=0;
}
int uz_netsmoke(void){
    printf("NETSMOKE start\n");
    mkdir("/bin",0755); mkdir("/etc",0755);
    int staged=0;
    const char* mods[]={"/netd","/netd.bin","/modules/netd.bin","/modules/netd","/bin/netd",0};
    for(int i=0;mods[i];i++){ int f=open(mods[i],0); if(f>=0){ printf("netd src=%s\n",mods[i]); char b[4096]; int o=open("/bin/netd",1|64|512,0755); printf("netd dst fd=%d\n",o); if(o>=0){int rr; while((rr=read(f,b,sizeof(b)))>0) write(o,b,rr); close(o); staged=1;} close(f); break; } }
    printf("netd staged=%d\n",staged);
    int npid=fork();
    if(npid==0){ char* a[]={"/bin/netd",0}; execve(a[0],a,0); _exit(127); }
    printf("netd pid=%d\n",npid);
    for(int i=0;i<60;i++){
        if(file_has("/etc/net.status","ip=")) break;
        sleep(1);
    }
    int ok=1;
    if(!file_has("/etc/net.status","ip=")){ 
        printf("[BAD] net.status\n"); 
        int fd=open("/etc/net.status",0); if(fd>=0){char b[256]; int n=read(fd,b,sizeof(b)-1); if(n>0){b[n]=0; printf("status=[%s]\n",b);} close(fd);} else printf("status missing\n");
        ok=0; 
    } else { printf("net.status ok\n"); }
    if(!file_has("/etc/resolv.conf","nameserver")){ printf("[WARN] resolv missing\n"); }
    if(file_has("/etc/net.status","ip=10.0.2.15") || file_has("/etc/net.status","ip=")) printf("net.status ok\n");
    const char* tools[]={"ifconfig","ip",0};
    for(int ti=0;tools[ti];ti++){
        char dst[64]; snprintf(dst,sizeof(dst),"/bin/%s",tools[ti]);
        const char* cands[5]; char c0[64],c1[64],c2[64],c3[64];
        snprintf(c0,sizeof(c0),"/%s",tools[ti]); snprintf(c1,sizeof(c1),"/%s.bin",tools[ti]);
        snprintf(c2,sizeof(c2),"/modules/%s.bin",tools[ti]); snprintf(c3,sizeof(c3),"/modules/%s",tools[ti]);
        cands[0]=c0;cands[1]=c1;cands[2]=c2;cands[3]=c3;cands[4]=0;
        for(int j=0;cands[j];j++){ int f=open(cands[j],0); if(f>=0){ char b[4096]; int o=open(dst,1|64|512,0755); if(o>=0){int r; while((r=read(f,b,sizeof(b)))>0) write(o,b,r); close(o);} close(f); break; } }
    }
    int pid=fork();
    if(pid==0){ char* a[]={"/bin/ifconfig",0}; execve(a[0],a,0); _exit(127);} 
    else if(pid>0){ int st; waitpid(pid,&st,0); printf("ifconfig=%d\n",st); }
    pid=fork();
    if(pid==0){ char* a[]={"/bin/ip","route",0}; execve(a[0],a,0); _exit(127);} 
    else if(pid>0){ int st; waitpid(pid,&st,0); printf("iproute=%d\n",st); }
    if(ok){ printf("NETSMOKE PASS\n"); return 0; }
    printf("NETSMOKE FAIL\n"); return 1;
}
int main(void){ return netsmoke_run(); }
