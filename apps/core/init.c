// apps/init.c
#include "../../lib/libc.h"

int main(void) {
    /* stage dynamic loader/libs for Linux binaries */
    mkdir("/lib64",0755); mkdir("/lib",0755); mkdir("/bin",0755); mkdir("/modules",0755);
    {
        const char* mods[]={"/ld-linux-x86-64.so.2","/modules/ld-linux-x86-64.so.2","/ld-linux.so.2","/modules/ld-linux.so.2","/ld-linux-x86-64.so.2.bin","/modules/ld-linux-x86-64.so.2.bin",0};
        int f=-1; for(int i=0;mods[i]&&!((f=open(mods[i],0,0))>=0);i++);
        if(f>=0){char buf[4096]; int o=open("/lib64/ld-linux-x86-64.so.2",1|64|512,0755); int tot=0,r; if(o>=0){while((r=read(f,buf,4096))>0){write(o,buf,r);tot+=r;} close(o);} close(f);}
    }
    {
        const char* mods[]={"/libc.so.6","/modules/libc.so.6",0};
        int f=-1; for(int i=0;mods[i]&&!((f=open(mods[i],0,0))>=0);i++);
        if(f>=0){char buf[4096]; int o=open("/lib64/libc.so.6",1|64|512,0755); int tot=0,r; if(o>=0){while((r=read(f,buf,4096))>0){write(o,buf,r);tot+=r;} close(o);} close(f);}
    }
    {
        const char* mods[]={"/libgcc_s.so.1","/modules/libgcc_s.so.1","/libgcc_s.so.1.bin","/modules/libgcc_s.so.1.bin",0};
        int f=-1; for(int i=0;mods[i]&&!((f=open(mods[i],0,0))>=0);i++);
        if(f>=0){char buf[4096]; int o=open("/lib64/libgcc_s.so.1",1|64|512,0755); int tot=0,r; if(o>=0){while((r=read(f,buf,4096))>0){write(o,buf,r);tot+=r;} close(o);} close(f);}
    }
    {
        const char* mods[]={"/hello_dyn.bin","/modules/hello_dyn.bin",0};
        int f=-1; for(int i=0;mods[i]&&!((f=open(mods[i],0,0))>=0);i++);
        if(f>=0){char buf[4096]; int o=open("/bin/hello_dyn",1|64|512,0755); if(o>=0){int r; while((r=read(f,buf,4096))>0) write(o,buf,r); close(o);} close(f);}
    }

    {
        int chk=open("/bin/wand2c",0,0);
        if(chk>=0){ close(chk); }
        else {
            const char* mods[]={"/wand2c.bin","/modules/wand2c.bin","/wand2c",0};
            int f=-1; for(int i=0;mods[i]&&!((f=open(mods[i],0,0))>=0);i++);
            if(f>=0){char buf[4096]; int o=open("/bin/wand2c",1|64|512,0755); int tot=0,r; if(o>=0){while((r=read(f,buf,4096))>0){write(o,buf,r);tot+=r;} close(o);} close(f);}
        }
    }
    mkdir("/tmp",0755);
    mkdir("/root",0755);
    mkdir("/libw",0755); mkdir("/libw/ulibw.86",0755);
    /* install wand2c ulibw from modules if present (legacy fallback) */
    {
        const char* names[]={"syscall_constants.wh","syscall_structs.wh","syscall.wh","syscall.w","string.wh","string.w","mem.wh","mem.w","io.wh","io.w","fileio.wh","fileio.w","process.wh","process.w","std.wh","std.w","args.wh","args.w","path.wh","path.w","dir.wh","dir.w","time.wh","time.w","README.md",0};
        for(int i=0;names[i];i++){
            char src[128], dst[128]; src[0]=0; dst[0]=0;
            const char* pre="/modules/libw/ulibw.86/"; const char* pre2="/libw/ulibw.86/";
            int p=0; while(pre[p]){src[p]=pre[p];p++;} int j=0; while(names[i][j]){src[p++]=names[i][j++];} src[p]=0;
            p=0; while(pre2[p]){dst[p]=pre2[p];p++;} j=0; while(names[i][j]){dst[p++]=names[i][j++];} dst[p]=0;
            int f=open(src,0,0); if(f>=0){ char buf[1024]; int o=open(dst,1|64|512,0644); if(o>=0){int r; while((r=read(f,buf,1024))>0) write(o,buf,r); close(o);} close(f); }
        }
    }
    /* install busybox from module/ISO path */
    {
        struct stat stbb;
        if (stat("/bin/busybox",&stbb)!=0) {
            const char* srcs[]={"/modules/busybox","/busybox","/modules/busybox.bin","/busybox.bin",0};
            for(int i=0;srcs[i];i++){
                int f=open(srcs[i],0,0);
                if(f>=0){
                    char buf[4096]; int o=open("/bin/busybox",1|64|512,0755); int tot=0,r;
                    if(o>=0){ while((r=read(f,buf,4096))>0){ write(o,buf,r); tot+=r; } close(o); }
                    close(f);
                    break;
                }
            }
        }
    }
    /* install sfc coreutils from ISO module dir */
    {
        const char* cmds[]={"sfsh","ls","cat","cp","mv","rm","mkdir","rmdir","touch","ln","chmod","chown","stat","pwd","echo","head","tail","wc","tr","cut","sort","uniq","seq","env","date","uname","whoami","id","basename","dirname","readlink","realpath","sleep","true","false","mktemp","tee","find","grep","printf","du","df","dmesg","clear",0};
        int sfc_ok=0;
        for(int i=0;cmds[i];i++){
            char src[128], src2[128], dst[64]; int p=0;
            const char* pre="/modules/sfc/"; while(pre[p]){src[p]=pre[p];p++;}
            int j=0; while(cmds[i][j]) src[p++]=cmds[i][j++]; src[p]=0;
            p=0; const char* pre2="/sfc/"; while(pre2[p]){src2[p]=pre2[p];p++;}
            j=0; while(cmds[i][j]) src2[p++]=cmds[i][j++]; src2[p]=0;
            dst[0]='/';dst[1]='b';dst[2]='i';dst[3]='n';dst[4]='/'; j=0; while(cmds[i][j] && j<50){dst[5+j]=cmds[i][j];j++;} dst[5+j]=0;
            struct stat st; if(stat(dst,&st)==0) continue;
            int f=open(src,0,0);
            const char* used=src;
            if(f<0){ f=open(src2,0,0); used=src2; }
            if(f>=0){ char buf[4096]; int o=open(dst,1|64|512,0755); if(o>=0){ int r; while((r=read(f,buf,4096))>0) write(o,buf,r); close(o); sfc_ok++; } close(f); }
        }
    }
    /* install busybox applets as fallback */
    {
        int bb=open("/bin/busybox",0,0);
        if(bb>=0){ close(bb);
            const char* applets[]={
                "ls","cat","cp","mv","rm","mkdir","rmdir","touch","ln","chmod","chown",
                "echo","printf","grep","sed","awk","find","xargs","head","tail","wc","sort","uniq","tee",
                "less","more","vi","sh","ash","pwd","env","test","[","true","false",
                "uname","ps","kill","sleep","date","du","df","mount","umount","hexdump","od","stat",
                "tar","gzip","gunzip","xz","unxz","wget","ping","ifconfig","ip","netstat","nslookup","telnet",
                "clear","reset","stty","dmesg","hostname","id","whoami","which","basename","dirname",
                "cut","tr","strings","diff","patch","expr","seq","yes","mktemp","readlink","realpath",0};
            for(int i=0;applets[i];i++){
                char dst[64]; dst[0]='/';dst[1]='b';dst[2]='i';dst[3]='n';dst[4]='/'; int j=0; while(applets[i][j] && j<50){dst[5+j]=applets[i][j]; j++;} dst[5+j]=0;
                struct stat st; if(stat(dst,&st)==0) continue;
                symlink("/bin/busybox",dst);
            }
            {struct stat st; if(stat("/bin/vim",&st)!=0) symlink("/bin/busybox","/bin/vim");}
        }
    }
    /* default env for wand2c */
    setenv("WAND_LIB_PATH","/libw",1);
    setenv("PATH","/bin:/usr/bin:/sbin",1);












    fs_register("ufs");
    set_color(0x0A, 0x00);
    printf("OK\n");
    set_color(0x07, 0x00);

    /* Stage CRinit if provided as module */
    {
        struct stat st;
        if (stat("/bin/crinit",&st)!=0) {
            const char* srcs[]={"/modules/crinit","/crinit","/modules/crinit.bin","/crinit.bin",0};
            for(int i=0;srcs[i];i++){ int f=open(srcs[i],0,0); if(f>=0){ char buf[4096]; int o=open("/bin/crinit",1|64|512,0755); if(o>=0){int r,tot=0; while((r=read(f,buf,4096))>0){write(o,buf,r);tot+=r;} close(o);} close(f); break; } }
        }
        if (stat("/bin/crinit",&st)==0) {
        }
    }

    /* SFC smoke: test direct commands then shell */
    {
        struct stat st;
    }
    {
        char *envp[]={(char*)"PATH=/bin:/usr/bin:/sbin",(char*)"HOME=/root",(char*)"TERM=linux",(char*)"LD_LIBRARY_PATH=/lib64:/lib",0};
        int pid=fork();
        if(pid==0){ char*av[]={(char*)"/bin/echo",(char*)"SFC_ECHO_OK",0}; execve(av[0],av,envp); _exit(127);} 
        else if(pid>0){ int st; waitpid(pid,&st,0); }
        pid=fork();
        if(pid==0){ char*av[]={(char*)"/bin/ls",(char*)"/bin",0}; execve(av[0],av,envp); _exit(127);} 
        else if(pid>0){ int st; waitpid(pid,&st,0); }
    }
    while (1) {
        int netd_pid = fork();
        if (netd_pid == 0) {
            char *netd_argv[] = { "/bin/netd", NULL };
            execve("/bin/netd", netd_argv, NULL);
            _exit(-1);
        }
        int pid = fork();
        if (pid == 0) {
            char *argv[] = { "/bin/sfsh", NULL };
            char *envp[] = {(char*)"PATH=/bin:/usr/bin:/sbin",(char*)"HOME=/root",(char*)"TERM=linux",(char*)"LD_LIBRARY_PATH=/lib64:/lib",(char*)"WAND_LIB_PATH=/libw",0};
            int eret = execve("/bin/sfsh", argv, envp);
            set_color(0x0C, 0x00);
            printf("Failed to execute /bin/sfsh (ret=%d)\n", eret);
            _exit(-1);
        } else if (pid > 0) {
            int status;
            waitpid(pid, &status, 0);
            set_color(0x0C, 0x00);
            printf("Shell exited with status %d, restarting in 2 seconds...\n", status);
            sleep(2);
        } else {
            set_color(0x0C, 0x00);
            printf("Fork failed, retrying in 5 seconds...\n");
            sleep(5);
        }
    }
    return 0;
}
