#include "../../lib/libc.h"
int main(void){
    int fd = open("/tmp/ufs_smoke.txt", O_CREAT|O_WRONLY|O_TRUNC, 0644);
    if(fd<0){ printf("open fail %d\n",fd); return 1; }
    const char* msg="ufs-ok\n";
    int w=write(fd,msg,7);
    close(fd);
    fd=open("/tmp/ufs_smoke.txt", O_RDONLY, 0);
    char buf[16]={0};
    int r=read(fd,buf,15); close(fd);
    printf("w=%d r=%d buf=%s\n", w,r,buf);
    if(r!=7) return 2;
    if(strncmp(buf,msg,7)!=0) return 3;
    mkdir("/tmp/ufsdir",0755);
    int fd2=open("/tmp/ufsdir/a.txt", O_CREAT|O_WRONLY|O_TRUNC,0644);
    write(fd2,"A",1); close(fd2);
    int rc=unlink("/tmp/ufsdir/a.txt");
    printf("unlink=%d\n", rc);
    syscall(SYS_sync,0,0,0,0,0,0);
    printf("UFS_SMOKE_OK\n");
    return 0;
}
