// apps/init.c
#include "../../lib/libc.h"
#include "version.h"

int main(void) {
    /* stage dynamic loader/libs for Linux binaries - symlink to avoid ramfs heap bloat */
    mkdir("/lib64",0755); mkdir("/lib",0755); mkdir("/bin",0755); mkdir("/modules",0755);
    /* Standard root hierarchy so files do not all live in /. */
    mkdir("/etc",0755); mkdir("/home",0755); mkdir("/root",0755);
    mkdir("/var",0755); mkdir("/var/log",0755); mkdir("/var/tmp",0755);
    /* Install the fetch logo for fasterfetch (every invocation falls
     * back to ascii.txt).  Symlink to the module: no ramfs copy. */
    mkdir("/etc/fasterfetch",0755);
    mkdir("/etc/fasterfetch/ascii",0755);
    {
        struct stat fst;
        if (stat("/modules/utms7-art.bin",&fst)==0 && stat("/etc/fasterfetch/ascii/ascii.txt",&fst)!=0) {
            symlink("/modules/utms7-art.bin","/etc/fasterfetch/ascii/ascii.txt");
        }
    }
    mkdir("/tmp",0755); mkdir("/run",0755);
    mkdir("/usr",0755); mkdir("/usr/bin",0755); mkdir("/usr/sbin",0755);
    mkdir("/usr/lib",0755); mkdir("/usr/share",0755);
    mkdir("/sbin",0755); mkdir("/mnt",0755); mkdir("/media",0755);
    mkdir("/opt",0755); mkdir("/srv",0755);
    mkdir("/proc",0755); mkdir("/sys",0755); mkdir("/dev",0755);
    {
        const char* mods[]={"/ld-linux-x86-64.so.2","/modules/ld-linux-x86-64.so.2","/ld-linux.so.2","/modules/ld-linux.so.2","/ld-linux-x86-64.so.2.bin","/modules/ld-linux-x86-64.so.2.bin",0};
        struct stat st; if(stat("/lib64/ld-linux-x86-64.so.2",&st)!=0){
            for(int i=0;mods[i];i++){ struct stat s; if(stat(mods[i],&s)==0){ symlink(mods[i],"/lib64/ld-linux-x86-64.so.2"); break; } }
        }
    }
    {
        const char* mods[]={"/libc.so.6","/modules/libc.so.6",0};
        struct stat st; if(stat("/lib64/libc.so.6",&st)!=0){
            for(int i=0;mods[i];i++){ struct stat s; if(stat(mods[i],&s)==0){ symlink(mods[i],"/lib64/libc.so.6"); break; } }
        }
    }
    {
        const char* mods[]={"/libgcc_s.so.1","/modules/libgcc_s.so.1","/libgcc_s.so.1.bin","/modules/libgcc_s.so.1.bin",0};
        struct stat st; if(stat("/lib64/libgcc_s.so.1",&st)!=0){
            for(int i=0;mods[i];i++){ struct stat s; if(stat(mods[i],&s)==0){ symlink(mods[i],"/lib64/libgcc_s.so.1"); break; } }
        }
    }
    {
        const char* mods[]={"/hello_dyn.bin","/modules/hello_dyn.bin",0};
        struct stat st; if(stat("/bin/hello_dyn",&st)!=0){
            for(int i=0;mods[i];i++){ struct stat s; if(stat(mods[i],&s)==0){ symlink(mods[i],"/bin/hello_dyn"); break; } }
        }
    }
    {
        struct stat st; if(stat("/bin/wand2c",&st)!=0){
            const char* mods[]={"/wand2c.bin","/modules/wand2c.bin","/wand2c",0};
            for(int i=0;mods[i];i++){ struct stat s; if(stat(mods[i],&s)==0){ symlink(mods[i],"/bin/wand2c"); break; } }
        }
    }
    mkdir("/tmp",0755);
    mkdir("/dev/shm",0755);
    mkdir("/run",0755);
    mkdir("/root",0755);
    mkdir("/etc",0755);
    mkdir("/sys",0755);
    mkdir("/sys/class",0755);
    mkdir("/sys/class/dmi",0755);
    mkdir("/sys/class/dmi/id",0755);
    mkdir("/sys/devices",0755);
    mkdir("/sys/devices/virtual",0755);
    mkdir("/sys/devices/virtual/dmi",0755);
    mkdir("/sys/devices/virtual/dmi/id",0755);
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
    /* install busybox from module/ISO path - symlink to avoid ramfs heap bloat */
    {
        struct stat stbb;
        if (stat("/bin/busybox",&stbb)!=0) {
            const char* srcs[]={"/modules/busybox","/busybox","/modules/busybox.bin","/busybox.bin",0};
            for(int i=0;srcs[i];i++){
                struct stat sst;
                if(stat(srcs[i],&sst)==0){ symlink(srcs[i],"/bin/busybox"); break; }
            }
        }
    }
    /* install sfc coreutils from ISO module dir - symlink to avoid ramfs heap bloat */
    {
        const char* cmds[]={"sfsh","ls","cat","cp","mv","rm","mkdir","rmdir","touch","ln","chmod","chown","stat","pwd","echo","head","tail","wc","tr","cut","sort","uniq","seq","env","date","uname","whoami","id","basename","dirname","readlink","realpath","sleep","true","false","mktemp","tee","find","grep","printf","du","df","dmesg","clear","fasterfetch",0};
        for(int i=0;cmds[i];i++){
            char src[128], src2[128], dst[64]; int p=0;
            const char* pre="/modules/sfc/"; while(pre[p]){src[p]=pre[p];p++;}
            int j=0; while(cmds[i][j]) src[p++]=cmds[i][j++]; src[p]=0;
            p=0; const char* pre2="/sfc/"; while(pre2[p]){src2[p]=pre2[p];p++;}
            j=0; while(cmds[i][j]) src2[p++]=cmds[i][j++]; src2[p]=0;
            dst[0]='/';dst[1]='b';dst[2]='i';dst[3]='n';dst[4]='/'; j=0; while(cmds[i][j] && j<50){dst[5+j]=cmds[i][j];j++;} dst[5+j]=0;
            struct stat st; if(stat(dst,&st)==0) continue;
            struct stat sst;
            const char* used=0;
            if(stat(src,&sst)==0) used=src;
            else if(stat(src2,&sst)==0) used=src2;
            if(used) { symlink(used,dst); }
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
    /* OS identity files for Linux-compat tools (fasterfetch, etc.) */
    {
        int f;
        f=open("/etc/os-release",1|64|512,0644);
        if(f>=0){ const char* c="NAME=\"UTMS7\"\nID=utms7\nPRETTY_NAME=\"UTMS7 " UTMS_VERSION_STRING "\"\nVERSION=\"" UTMS_VERSION_STRING "\"\nVERSION_ID=\"" UTMS_VERSION_STRING "\"\nHOME_URL=\"https://utms7.local\"\nLOGO=utms7\n"; write(f,c,strlen(c)); close(f); }
        f=open("/etc/hostname",1|64|512,0644);
        if(f>=0){ const char* c="utms7\n"; write(f,c,strlen(c)); close(f); }
        f=open("/etc/passwd",1|64|512,0644);
        if(f>=0){ const char* c="root:x:0:0:root:/root:/bin/sfsh\n"; write(f,c,strlen(c)); close(f); }
        f=open("/etc/group",1|64|512,0644);
        if(f>=0){ const char* c="root:x:0:\n"; write(f,c,strlen(c)); close(f); }
        /* minimal DMI identity for host detection */
        f=open("/sys/class/dmi/id/product_name",1|64|512,0444);
        if(f>=0){ const char* c="utms\n"; write(f,c,strlen(c)); close(f); }
        f=open("/sys/class/dmi/id/sys_vendor",1|64|512,0444);
        if(f>=0){ const char* c="\n"; write(f,c,strlen(c)); close(f); }
        f=open("/sys/class/dmi/id/board_name",1|64|512,0444);
        if(f>=0){ const char* c="\n"; write(f,c,strlen(c)); close(f); }
        /* also common alternate DMI path */
        f=open("/sys/devices/virtual/dmi/id/product_name",1|64|512,0444);
        if(f>=0){ const char* c="utms\n"; write(f,c,strlen(c)); close(f); }
        f=open("/sys/devices/virtual/dmi/id/sys_vendor",1|64|512,0444);
        if(f>=0){ const char* c="\n"; write(f,c,strlen(c)); close(f); }
        f=open("/sys/devices/virtual/dmi/id/board_name",1|64|512,0444);
        if(f>=0){ const char* c="\n"; write(f,c,strlen(c)); close(f); }
    }
    /* default env for wand2c */
    setenv("WAND_LIB_PATH","/libw",1);
    setenv("PATH","/bin:/usr/bin:/sbin",1);
    setenv("USER","root",1);
    setenv("LOGNAME","root",1);
    setenv("SHELL","/bin/sfsh",1);
    setenv("HOSTNAME","utms7",1);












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
        char *envp[]={(char*)"PATH=/bin:/usr/bin:/sbin",(char*)"HOME=/root",(char*)"TERM=linux",(char*)"LD_LIBRARY_PATH=/lib64:/lib",(char*)"USER=root",(char*)"LOGNAME=root",(char*)"SHELL=/bin/sfsh",(char*)"HOSTNAME=utms7",0};
        int pid=fork();
        if(pid==0){ char*av[]={(char*)"/bin/echo",(char*)"SFC_ECHO_OK",0}; execve(av[0],av,envp); _exit(127);} 
        else if(pid>0){ int st; waitpid(pid,&st,0); }
        pid=fork();
        if(pid==0){ char*av[]={(char*)"/bin/ls",0}; execve(av[0],av,envp); _exit(127);} 
        else if(pid>0){ int st; waitpid(pid,&st,0); }
        pid=fork();
        if(pid==0){ char*av[]={(char*)"/bin/ls",(char*)"/bin",0}; execve(av[0],av,envp); _exit(127);} 
        else if(pid>0){ int st; waitpid(pid,&st,0); }
    }
    /* Start netd once; it manages DHCP/static config and packet loop. */
    int netd_pid = fork();
    if (netd_pid == 0) {
        char *netd_argv[] = { "/bin/netd", NULL };
        char *netd_envp[] = {(char*)"PATH=/bin:/usr/bin:/sbin",(char*)"HOME=/root",(char*)"TERM=linux",0};
        execve("/bin/netd", netd_argv, netd_envp);
        _exit(127);
    }

    /* X11 session: start the X server, a window manager and a client
     * when an Xorg tree is available (already at /xorg or on a disk). */
    {
        mkdir("/xorg", 0755);
        mkdir("/tmp/.X11-unix", 0777);
        struct stat xst;
        int xlog = open("/xorg/xt.log", 1|64|512, 0644);
        if (stat("/xorg/bin/Xorg", &xst) != 0) {
            const char* devs[] = { "/dev/sdb", "/dev/sda" };
            for (int di = 0; di < 2; di++) {
                int mp = fork();
                if (mp == 0) {
                    char *av[] = { "/bin/udisk", "mount", (char*)devs[di], "/xorg", NULL };
                    char *ev[] = { "PATH=/bin:/usr/bin:/sbin", NULL };
                    execve("/bin/udisk", av, ev);
                    _exit(127);
                } else if (mp > 0) { int mst; waitpid(mp, &mst, 0); }
                if (stat("/xorg/bin/Xorg", &xst) == 0) break;
            }
        }
        if (stat("/xorg/bin/Xorg", &xst) == 0) {
            if (xlog >= 0) write(xlog, "xorg tree ok\n", 13);
            mkdir("/usr/share", 0755);
            mkdir("/usr/share/X11", 0755);
            symlink("/xorg/usr/share/xkeyboard-config-2", "/usr/share/X11/xkb");
            mkdir("/usr/bin", 0755);
            symlink("/xorg/bin/xkbcomp", "/usr/bin/xkbcomp");

            /* inputtest drivers block in accept() until a control client
             * connects; provide one per socket and keep it alive. */
            int hp = fork();
            if (hp == 0) {
                for (int k = 0; k < 2; k++) {
                    const char* sp = k == 0 ? "/tmp/it-kbd.sock" : "/tmp/it-ptr.sock";
                    for (int t = 0; t < 600; t++) {
                        int cf = (int)socket(1, 1, 0);
                        if (cf < 0) break;
                        struct { unsigned short fam; char path[108]; } sa;
                        sa.fam = 1;
                        for (int zi = 0; zi < 108; zi++) sa.path[zi] = 0;
                        int pl = 0; while (sp[pl]) { sa.path[pl] = sp[pl]; pl++; }
                        if (syscall(SYS_connect, cf, (long)&sa, (long)sizeof(sa), 0, 0, 0) == 0) break;
                        close(cf);
                        sleep(1);
                    }
                }
                while (1) sleep(3600);
            }

            int xp = fork();
            if (xp == 0) {
                char *av[] = { "/xorg/bin/Xorg", ":0", "-config", "/xorg/xorg.conf",
                               "-modulepath", "/xorg/modules", "-logfile", "/xorg/X.log",
                               "-noreset", "-novtswitch", "-sharevts", NULL };
                char *ev[] = { "PATH=/xorg/bin:/bin:/usr/bin:/sbin", "HOME=/root",
                               "LD_LIBRARY_PATH=/xorg/lib:/lib64:/lib", NULL };
                int efd = open("/xorg/xerr", 1|64|512, 0644);
                if (efd >= 0) { dup2(efd, 2); close(efd); }
                int ofd = open("/xorg/xout", 1|64|512, 0644);
                if (ofd >= 0) { dup2(ofd, 1); close(ofd); }
                execve("/xorg/bin/Xorg", av, ev);
                _exit(127);
            } else if (xp > 0) {
                int seen = 0;
                for (int wi = 0; wi < 400 && !seen; wi++) {
                    int wst = 0;
                    if (waitpid(xp, &wst, 1) == xp) break;
                    for (volatile u64 d = 0; d < 20000000ULL; d++) { }
                    if (stat("/tmp/.X11-unix/X0", &xst) == 0) seen = 1;
                }
                if (xlog >= 0) { if (seen) write(xlog, "sock up\n", 8); else write(xlog, "no sock\n", 8); }
                if (seen) {
                    char *xenv[] = { "DISPLAY=:0", "PATH=/xorg/bin:/bin:/usr/bin", "HOME=/root",
                                     "LD_LIBRARY_PATH=/xorg/lib:/lib64:/lib", NULL };
                    if (stat("/xorg/bin/dwm", &xst) == 0) {
                        int wf = fork();
                        if (wf == 0) {
                            int wl = open("/xorg/wm.log", 1|64|512, 0644);
                            if (wl >= 0) { dup2(wl, 1); dup2(wl, 2); close(wl); }
                            char* av[] = { "/xorg/bin/dwm", NULL };
                            execve(av[0], av, xenv);
                            _exit(127);
                        }
                    }
                    if (stat("/xorg/bin/xmessage", &xst) == 0) {
                        int mf = fork();
                        if (mf == 0) {
                            char* av[] = { "/xorg/bin/xmessage", "-geometry", "320x140", "UTMS7 X11 session", NULL };
                            execve(av[0], av, xenv);
                            _exit(127);
                        }
                    }
                    /* One-shot protocol check, logged for diagnostics. */
                    int cf = fork();
                    if (cf == 0) {
                        int of = open("/xorg/xset.log", 1|64|512, 0644);
                        if (of >= 0) { dup2(of, 1); dup2(of, 2); close(of); }
                        char* av[] = { "/xorg/bin/xset", "q", NULL };
                        execve(av[0], av, xenv);
                        _exit(127);
                    } else if (cf > 0) {
                        int cst = 0; waitpid(cf, &cst, 0);
                        if (xlog >= 0) { char lb[48]; int ln = snprintf(lb, sizeof(lb), "xset st=%d\n", cst); write(xlog, lb, ln); }
                    }
                }
            }
        }
        if (xlog >= 0) close(xlog);
    }

    while (1) {
        int pid = fork();
        if (pid == 0) {
            char *argv[] = { "/bin/sfsh", NULL };
            char *envp[] = {(char*)"PATH=/bin:/usr/bin:/sbin",(char*)"HOME=/root",(char*)"TERM=linux",(char*)"LD_LIBRARY_PATH=/lib64:/lib",(char*)"WAND_LIB_PATH=/libw",(char*)"USER=root",(char*)"LOGNAME=root",(char*)"SHELL=/bin/sfsh",(char*)"HOSTNAME=utms7",0};
            int eret = execve("/bin/sfsh", argv, envp);
            set_color(0x0C, 0x00);
            printf("Failed to execute /bin/sfsh (ret=%d)\n", eret);
            _exit(127);
        } else if (pid > 0) {
            int status;
            waitpid(pid, &status, 0);
            set_color(0x0C, 0x00);
            printf("Shell exited with status %d, restarting in 2 seconds...\n", status);
            {
                char fbuf[1024];
                int fd = open("/proc/last_fault", 0);
                if (fd >= 0) {
                    int n = read(fd, fbuf, sizeof(fbuf)-1);
                    if (n > 0) { fbuf[n]=0; printf("last_fault: %s\n", fbuf); }
                    close(fd);
                }
            }
            sleep(2);
        } else {
            set_color(0x0C, 0x00);
            printf("Fork failed (pid=%d), retrying in 5 seconds...\n", pid);
            {
                char fbuf[512];
                int fd=open("/proc/meminfo",0);
                if(fd>=0){int n=read(fd,fbuf,sizeof(fbuf)-1); if(n>0){fbuf[n]=0; write(1,fbuf,n);} close(fd);}
            }
            sleep(5);
        }
    }
    return 0;
}
