// apps/init.c
#include "../../lib/libc.h"

int main(void) {
    printf("[INIT]: Userspace init started (PID %d)\n", getpid());
    printf("[INIT]: starting UFS...\n");
    /* stage dynamic loader/libs for Linux binaries */
    mkdir("/lib64",0755); mkdir("/lib",0755); mkdir("/bin",0755); mkdir("/modules",0755);
    {int f=open("/dev/null",0,0); printf("[INIT] /dev/null=%d\n",f); if(f>=0) close(f);}
    {int f=open("/init",0,0); printf("[INIT] /init=%d\n",f); if(f>=0) close(f);}
    {int f=open("/ld-linux.so.2",0,0); printf("[INIT] /ld=%d\n",f); if(f>=0) close(f);}
    {int f=open("/hello_dyn.bin",0,0); printf("[INIT] /hello=%d\n",f); if(f>=0) close(f);}
    {
        const char* mods[]={"/ld-linux.so.2","/modules/ld-linux.so.2",0};
        int f=-1; for(int i=0;mods[i]&&!((f=open(mods[i],0,0))>=0);i++);
        printf("[INIT] ld-mod=%d\n",f);
        if(f>=0){char buf[4096]; int o=open("/lib64/ld-linux-x86-64.so.2",1|64|512,0755); int tot=0,r; if(o>=0){while((r=read(f,buf,4096))>0){write(o,buf,r);tot+=r;} close(o);} close(f); printf("[INIT] ld-bytes=%d\n",tot);}
    }
    {
        const char* mods[]={"/libc.so.6","/modules/libc.so.6",0};
        int f=-1; for(int i=0;mods[i]&&!((f=open(mods[i],0,0))>=0);i++);
        printf("[INIT] libc-mod=%d\n",f);
        if(f>=0){char buf[4096]; int o=open("/lib64/libc.so.6",1|64|512,0755); int tot=0,r; if(o>=0){while((r=read(f,buf,4096))>0){write(o,buf,r);tot+=r;} close(o);} close(f); printf("[INIT] libc-bytes=%d\n",tot);}
    }
    {
        const char* mods[]={"/libgcc_s.so.1","/modules/libgcc_s.so.1",0};
        int f=-1; for(int i=0;mods[i]&&!((f=open(mods[i],0,0))>=0);i++);
        printf("[INIT] libgcc-mod=%d\n",f);
        if(f>=0){char buf[4096]; int o=open("/lib64/libgcc_s.so.1",1|64|512,0755); int tot=0,r; if(o>=0){while((r=read(f,buf,4096))>0){write(o,buf,r);tot+=r;} close(o);} close(f); printf("[INIT] libgcc-bytes=%d\n",tot);}
    }
    {
        const char* mods[]={"/hello_dyn.bin","/modules/hello_dyn.bin",0};
        int f=-1; for(int i=0;mods[i]&&!((f=open(mods[i],0,0))>=0);i++);
        if(f>=0){char buf[4096]; int o=open("/bin/hello_dyn",1|64|512,0755); if(o>=0){int r; while((r=read(f,buf,4096))>0) write(o,buf,r); close(o);} close(f);}
    }

    {
        int chk=open("/bin/wand2c",0,0);
        if(chk>=0){ close(chk); printf("[INIT] wand2c=installed\n"); }
        else {
            const char* mods[]={"/wand2c.bin","/modules/wand2c.bin","/wand2c",0};
            int f=-1; for(int i=0;mods[i]&&!((f=open(mods[i],0,0))>=0);i++);
            printf("[INIT] wand2c-mod=%d\n",f);
            if(f>=0){char buf[4096]; int o=open("/bin/wand2c",1|64|512,0755); int tot=0,r; if(o>=0){while((r=read(f,buf,4096))>0){write(o,buf,r);tot+=r;} close(o);} close(f); printf("[INIT] wand2c-bytes=%d\n",tot);}
        }
    }
    mkdir("/tmp",0755);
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
    /* install busybox applets */
    {
        int bb=open("/bin/busybox",0,0);
        if(bb>=0){ close(bb);
            const char* applets[]={
                "ls","cat","cp","mv","rm","mkdir","rmdir","touch","ln","chmod","chown",
                "echo","printf","grep","sed","awk","find","xargs","head","tail","wc","sort","uniq","tee",
                "less","more","vi","sh","ash","pwd","env","test","[","true","false",
                "uname","ps","kill","sleep","date","du","df","mount","umount","hexdump","od","stat",
                "tar","gzip","gunzip","xz","unxz","wget","ping","ifconfig","ip","netstat","nslookup","telnet",
                "clear","reset","stty","dmesg","uname","hostname","id","whoami","which","basename","dirname",
                "cut","tr","strings","diff","patch","expr","seq","yes","mktemp","readlink","realpath",0};
            for(int i=0;applets[i];i++){
                char dst[64]; dst[0]='/';dst[1]='b';dst[2]='i';dst[3]='n';dst[4]='/'; int j=0; while(applets[i][j] && j<50){dst[5+j]=applets[i][j]; j++;} dst[5+j]=0;
                /* skip if already exists as real file */
                struct stat st;
                if(stat(dst,&st)==0) continue;
                symlink("/bin/busybox",dst);
            }
            /* provide vim as vi alias via busybox */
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
    while (1) {
        printf("[INIT]: Starting net daemon...");
        int netd_pid = fork();
        if (netd_pid == 0) {
            char *netd_argv[] = { "/bin/netd", NULL };
            execve("/bin/netd", netd_argv, NULL);
            _exit(-1);
        }
        printf("OK\n");
        printf("[INIT]: Spawning userspace shell...");
        int pid = fork();
        if (pid == 0) {
            char *argv[] = { "/bin/sfsh", NULL };
            int eret = execve("/bin/sfsh", argv, NULL);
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
