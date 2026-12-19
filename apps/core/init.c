// apps/init.c
#include "../../lib/libc.h"
#include "version.h"

/* Bounded waitpid: poll WNOHANG up to timeout_ms (10ms steps), then
 * SIGKILL the child and reap. Prevents a wedged helper child (mount
 * applet, tar unpacker) from blocking PID 1 forever before the
 * shell launches - observed on T420 after netdev init. */
static int wait_bounded_status = 0;
static void wait_bounded(int pid, int timeout_ms) {
    int waited = 0;
    while (waited < timeout_ms) {
        int st;
        int r = waitpid(pid, &st, 1);
        if (r == pid) { wait_bounded_status = st; return; }
        if (r < 0) return;
        struct timespec ts = {0, 10000000};
        syscall(35, (long)&ts, 0, 0, 0, 0, 0);
        waited += 10;
        if ((waited % 5000) == 0) { printf("[init] still waiting pid=%d (%d ms)\n", pid, waited); fflush(stdout); }
    }
    printf("[init] timeout waiting pid=%d, SIGKILL\n", pid); fflush(stdout);
    syscall(62, pid, 9, 0, 0, 0, 0); /* kill(pid, SIGKILL) */
    /* Bounded reap: if the child wedges in an uninterruptible kernel
     * path it may never die; abandon the zombie rather than hang
     * PID 1 (and with it the shell) forever. */
    for (int i = 0; i < 500; i++) {
        int st;
        int r = waitpid(pid, &st, 1);
        if (r == pid) { wait_bounded_status = st; return; }
        if (r < 0) return;
        struct timespec ts = {0, 10000000};
        syscall(35, (long)&ts, 0, 0, 0, 0, 0);
    }
    printf("[init] pid=%d abandoned (wedged child) \n", pid); fflush(stdout);
}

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
    /* Extra libs for real dynamically-linked Linux binaries (bash etc.):
     * symlink any present in /modules into /lib64 like libc above. */
    {
        const char* libs[]={"libreadline.so.8","libtinfo.so.6","libtinfow.so.6","libncursesw.so.6","libncurses.so.6","libpython3.14.so.1.0","libpython3.13.so.1.0","libpython3.12.so.1.0","libpython3.11.so.1.0","libm.so.6","libsqlite3.so.0",0};
        for(int li=0;libs[li];li++){
            char dst[64]; dst[0]='/';dst[1]='l';dst[2]='i';dst[3]='b';dst[4]='6';dst[5]='4';dst[6]='/'; int j=0; while(libs[li][j] && j<50){dst[7+j]=libs[li][j]; j++;} dst[7+j]=0;
            struct stat st; if(stat(dst,&st)==0) continue;
            char src[80]; src[0]='/';src[1]='m';src[2]='o';src[3]='d';src[4]='u';src[5]='l';src[6]='e';src[7]='s';src[8]='/'; j=0; while(libs[li][j] && j<60){src[9+j]=libs[li][j]; j++;} src[9+j]=0;
            if(stat(src,&st)==0) symlink(src,dst);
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
        char *envp[]={(char*)"PATH=/bin:/usr/bin:/sbin",(char*)"HOME=/root",(char*)"TERM=xterm-256color",(char*)"LD_LIBRARY_PATH=/lib64:/lib",(char*)"USER=root",(char*)"LOGNAME=root",(char*)"SHELL=/bin/sfsh",(char*)"HOSTNAME=utms7",0};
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
    printf("[init] forking netd\n"); fflush(stdout);
    int netd_pid = fork();
    printf("[init] netd fork returned pid=%d\n", netd_pid); fflush(stdout);
    if (netd_pid == 0) {
        char *netd_argv[] = { "/bin/netd", NULL };
        char *netd_envp[] = {(char*)"PATH=/bin:/usr/bin:/sbin",(char*)"HOME=/root",(char*)"TERM=xterm-256color",0};
        execve("/bin/netd", netd_argv, netd_envp);
        _exit(127);
    }

    /* Late-boot diagnostics dump (visible on screen even if the
     * shell never launches): display mode + i915 state. */
    {
        const char* diagfiles[] = { "/proc/i915_diag", "/proc/fb", 0 };
        for (int df = 0; diagfiles[df]; df++) {
            char dbuf[2048];
            printf("[init] diag opening %s\n", diagfiles[df]); fflush(stdout);
            int dfd = open(diagfiles[df], 0);
            printf("[init] diag opened %s fd=%d, reading\n", diagfiles[df], dfd); fflush(stdout);
            if (dfd >= 0) {
                int dn = read(dfd, dbuf, sizeof(dbuf) - 1);
                printf("[init] diag read %s n=%d\n", diagfiles[df], dn); fflush(stdout);
                close(dfd);
                if (dn > 0) { dbuf[dn] = 0; printf("[init] %s: %s\n", diagfiles[df], dbuf); fflush(stdout); }
            }
        }
        printf("[init] launching shell\n"); fflush(stdout);
    }

    printf("[init] x11 block start\n"); fflush(stdout);
    /* Wayland-only session: run wlcomp + a Wayland client with no Xorg, so
     * they own the single DRM/KMS master instead of competing with Xorg.
     * Enabled by a /wayland-only marker on the rootfs. */
    {
        struct stat mst;
        int wayland_only = (stat("/wayland-only", &mst) == 0);
        if (!wayland_only) {
            /* also accept /xorg/wayland-only on the Xorg data disk (mount it
             * the same proven way the X11 block does; try sda then sdb) */
            mkdir("/xorg", 0755);
            const char* wdev = "/dev/sda";
            if (stat(wdev, &mst) != 0) { wdev = "/dev/sdb"; }
            if (stat(wdev, &mst) == 0) {
                int mp = fork();
                if (mp == 0) {
                    char* av[] = { "/bin/udisk", "mount", wdev, "/xorg", NULL };
                    char* ev[] = { "PATH=/bin:/usr/bin:/sbin", NULL };
                    execve("/bin/udisk", av, ev);
                    _exit(127);
                } else if (mp > 0) { wait_bounded(mp, 10000); }
                if (stat("/xorg/wayland-only", &mst) == 0) { wayland_only = 1; }
                else {
                    /* not the wayland disk on this device: try the other */
                    syscall(1002, (long)"/xorg", 0, 0, 0, 0, 0);
                    const char* wdev2 = "/dev/sdb";
                    if (stat(wdev2, &mst) == 0) {
                        int mp2 = fork();
                        if (mp2 == 0) {
                            char* av2[] = { "/bin/udisk", "mount", wdev2, "/xorg", NULL };
                            char* ev2[] = { "PATH=/bin:/usr/bin:/sbin", NULL };
                            execve("/bin/udisk", av2, ev2);
                            _exit(127);
                        } else if (mp2 > 0) { wait_bounded(mp2, 10000); }
                        if (stat("/xorg/wayland-only", &mst) == 0) { wayland_only = 1; }
                        else { syscall(1002, (long)"/xorg", 0, 0, 0, 0, 0); }
                    }
                }
            }
        }
        if (wayland_only) {
            printf("[init] wayland-only session (no Xorg)\n"); fflush(stdout);
            int wcp2 = fork();
            if (wcp2 == 0) {
                int wl = open("/tmp/wlcomp.log", 1|64|512, 0644);
                if (wl >= 0) { dup2(wl, 1); dup2(wl, 2); close(wl); }
                char* av[] = { "/modules/wlcomp.bin", NULL };
                char* ev[] = { "PATH=/bin:/usr/bin", NULL };
                execve(av[0], av, ev);
                _exit(127);
            }
            int wlp2 = -1;
            if (stat("/bin/wlclient", &mst) == 0) {
                wlp2 = fork();
                if (wlp2 == 0) {
                    int cl = open("/tmp/wlclient.log", 1|64|512, 0644);
                    if (cl >= 0) { dup2(cl, 1); dup2(cl, 2); close(cl); }
                    char* av2[] = { "/bin/wlclient", NULL };
                    char* ev2[] = { "WAYLAND_DISPLAY=/tmp/wayland-0", "PATH=/bin:/usr/bin",
                                    "HOME=/root", "LD_LIBRARY_PATH=/lib:/lib64:/usr/lib64", NULL };
                    execve(av2[0], av2, ev2);
                    _exit(127);
                }
            } else if (stat("/xorg/bin/wlclient", &mst) == 0) {
                wlp2 = fork();
                if (wlp2 == 0) {
                    int cl = open("/tmp/wlclient.log", 1|64|512, 0644);
                    if (cl >= 0) { dup2(cl, 1); dup2(cl, 2); close(cl); }
                    char* av2[] = { "/xorg/bin/wlclient", NULL };
                    char* ev2[] = { "WAYLAND_DISPLAY=/tmp/wayland-0", "LD_LIBRARY_PATH=/xorg/lib:/lib64:/lib",
                                    "PATH=/xorg/bin:/bin", "HOME=/root", NULL };
                    execve(av2[0], av2, ev2);
                    _exit(127);
                }
            }
            printf("[init] wayland-only: wlcomp pid=%d wlclient pid=%d\n", wcp2, wlp2); fflush(stdout);
            goto x11_done;
        }
    }
    /* X11 session: start the X server, a window manager and a client
     * when an Xorg tree is available (already at /xorg or on a disk). */
    {
        mkdir("/xorg", 0755);
        mkdir("/tmp/.X11-unix", 0777);
        struct stat xst;
        int xlog = -1;
        if (stat("/xorg/bin/Xorg", &xst) != 0) {
            /* ONLY removable-stick candidates (sdb and sdc families): never auto-mount
             * the internal disk (sda*) at /xorg. On the T420 the mount loop
             * wedged on the internal disk's ext4 (mount+sync of a foreign
             * filesystem), so the shell never launched. A mount that does
             * not contain the Xorg tree is unmounted immediately. */
            const char* devs[] = { "/dev/sdb2", "/dev/sdb", "/dev/sdb1", "/dev/sdc2", "/dev/sdc", "/dev/sdc1" };
            for (int di = 0; di < 6; di++) {
                struct stat dst;
                if (stat(devs[di], &dst) != 0) continue;
                printf("[init] /xorg: trying %s\n", devs[di]); fflush(stdout);
                int mp = fork();
                if (mp == 0) {
                    char *av[] = { "/bin/udisk", "mount", (char*)devs[di], "/xorg", NULL };
                    char *ev[] = { "PATH=/bin:/usr/bin:/sbin", NULL };
                    execve("/bin/udisk", av, ev);
                    _exit(127);
                } else if (mp > 0) { wait_bounded(mp, 10000); }
                if (stat("/xorg/bin/Xorg", &xst) == 0) { printf("[init] /xorg: Xorg tree found on %s\n", devs[di]); fflush(stdout); break; }
                printf("[init] /xorg: %s is not the Xorg disk, unmounting\n", devs[di]); fflush(stdout);
                syscall(1002, (long)"/xorg", 0, 0, 0, 0, 0);
            }
            /* No stick mounted: unpack the Xorg tree from the RAM-resident
             * tar module (ESP module2 xorg.tar installed to /modules). */
            if (stat("/xorg/bin/Xorg", &xst) != 0 && stat("/modules/xorg.tar", &xst) == 0) {
                printf("[init] /xorg: mount loop done, trying tar module\n"); fflush(stdout);
                printf("[init] /xorg: unpacking xorg.tar module\n"); fflush(stdout);
                int tp = fork();
                if (tp == 0) {
                    int tlog = open("/tmp/tar.log", 1|64|512, 0644);
                    if (tlog >= 0) { dup2(tlog, 1); dup2(tlog, 2); close(tlog); }
                    printf("[init] tar child execing busybox tar\n");
                    char *av[] = { "tar", "-xf", "/modules/xorg.tar", "-C", "/xorg", NULL };
                    char *ev[] = { "PATH=/bin:/usr/bin:/sbin", NULL };
                    execve("/bin/tar", av, ev);
                    _exit(127);
                } else if (tp > 0) {
                    wait_bounded(tp, 120000);
                    printf("[init] /xorg: tar child reaped status=%d\n", wait_bounded_status); fflush(stdout);
                    int tlf = open("/tmp/tar.log", 0);
                    if (tlf >= 0) {
                        char lb[700]; int ln = read(tlf, lb, sizeof(lb) - 1); close(tlf);
                        if (ln > 0) { lb[ln] = 0; printf("[init] tar.log: %s\n", lb); fflush(stdout); }
                    }
                }
                printf("[init] /xorg after untar: Xorg %s\n", stat("/xorg/bin/Xorg", &xst) == 0 ? "FOUND" : "missing"); fflush(stdout);
                printf("[init] /xorg: untar done\n"); fflush(stdout);
            }
            /* Last resort (QEMU harness: the xorg test disk is sda there):
             * try the internal-disk candidates ONLY after stick+tar failed,
             * with the same verify+unmount guard. On T420 the tar module
             * succeeds first, so the internal disk is never touched. */
            if (stat("/xorg/bin/Xorg", &xst) != 0) {
                const char* devs2[] = { "/dev/sda2", "/dev/sda" };
                for (int di = 0; di < 2; di++) {
                    struct stat dst;
                    if (stat(devs2[di], &dst) != 0) continue;
                    printf("[init] /xorg: trying %s (last resort)\n", devs2[di]); fflush(stdout);
                    int mp = fork();
                    if (mp == 0) {
                        char *av[] = { "/bin/udisk", "mount", (char*)devs2[di], "/xorg", NULL };
                        char *ev[] = { "PATH=/bin:/usr/bin:/sbin", NULL };
                        execve("/bin/udisk", av, ev);
                        _exit(127);
                    } else if (mp > 0) { wait_bounded(mp, 10000); }
                    if (stat("/xorg/bin/Xorg", &xst) == 0) { printf("[init] /xorg: Xorg tree found on %s\n", devs2[di]); fflush(stdout); break; }
                    printf("[init] /xorg: %s is not the Xorg disk, unmounting\n", devs2[di]); fflush(stdout);
                    syscall(1002, (long)"/xorg", 0, 0, 0, 0, 0);
                }
            }
        }
        if (stat("/xorg/bin/Xorg", &xst) == 0) {
            xlog = open("/xorg/xt.log", 1|64|512, 0644);
            if (xlog >= 0) write(xlog, "xorg tree ok\n", 13);
            mkdir("/usr/share", 0755);
            mkdir("/usr/share/X11", 0755);
            symlink("/xorg/usr/share/xkeyboard-config-2", "/usr/share/X11/xkb");
            mkdir("/usr/bin", 0755);
            symlink("/xorg/bin/xkbcomp", "/usr/bin/xkbcomp");
            mkdir("/var/cache", 0755);
            mkdir("/var/cache/fontconfig", 0755);
            symlink("/xorg/usr/share/fonts", "/usr/share/fonts");
            symlink("/xorg/usr/share/terminfo", "/usr/share/terminfo");
            symlink("/xorg/etc/fonts", "/etc/fonts");
            {
                struct stat pst;
                int sr = stat("/xorg/etc/fonts/fonts.conf", &pst);
                int fo = open("/xorg/etc/fonts/fonts.conf", 0);
                printf("XT: fonts stat=%d open=%d\n", sr, fo);
                if (fo >= 0) close(fo);
                sr = stat("/etc/fonts/fonts.conf", &pst);
                fo = open("/etc/fonts/fonts.conf", 0);
                printf("XT: /etc/fonts stat=%d open=%d\n", sr, fo);
                if (fo >= 0) close(fo);
            }

            /* Bridge kernel input devices into the inputtest drivers. */
            int hp = fork();
            if (hp == 0) {
                char* av[] = { "/modules/xinputd.bin", NULL };
                char* ev[] = { "PATH=/bin:/usr/bin:/sbin", NULL };
                execve(av[0], av, ev);
                _exit(127);
            }

            int xp = fork();
            if (xp == 0) {
                char *av[] = { "/xorg/bin/Xorg", ":0", "-config", "/xorg/xorg.conf",
                               "-modulepath", "/xorg/modules", "-logfile", "/xorg/X.log",
                               "-noreset", "-novtswitch", "-sharevts", NULL };
                char *ev[] = { "PATH=/xorg/bin:/bin:/usr/bin:/sbin", "HOME=/root",
                               "LD_LIBRARY_PATH=/xorg/lib:/lib64:/lib",
                               "LD_PRELOAD=/xorg/libmalloclog.so", NULL };
                int efd = open("/xorg/xerr", 1|64|512, 0644);
                if (efd >= 0) { dup2(efd, 2); close(efd); }
                int ofd = open("/xorg/xout", 1|64|512, 0644);
                if (ofd >= 0) { dup2(ofd, 1); close(ofd); }
                execve("/xorg/bin/Xorg", av, ev);
                _exit(127);
            } else if (xp > 0) {
                int seen = 0;
                for (int wi = 0; wi < 200 && !seen; wi++) {
                    int wst = 0;
                    if (waitpid(xp, &wst, 1) == xp) break;
                    { struct timespec nst = {0, 50000000}; syscall(35, (long)&nst, 0, 0, 0, 0, 0); }
                    if (stat("/tmp/.X11-unix/X0", &xst) == 0) {
                        /* socket file exists at bind(); only proceed once the
                         * server is actually listening (connect succeeds) */
                        long cs = syscall(41, 1, 1, 0, 0, 0, 0);
                        if (cs >= 0) {
                            struct { unsigned short fam; char path[108]; } un;
                            un.fam = 1;
                            for (int pi = 0; pi < 108; pi++) un.path[pi] = 0;
                            const char *sp = "/tmp/.X11-unix/X0";
                            for (int pi = 0; sp[pi] && pi < 107; pi++) un.path[pi] = sp[pi];
                            if (syscall(42, cs, (long)&un, sizeof(un), 0, 0, 0) == 0) seen = 1;
                            syscall(3, cs, 0, 0, 0, 0, 0); /* close */
                        }
                    }
                }
                if (xlog >= 0) { if (seen) write(xlog, "sock up\n", 8); else write(xlog, "no sock\n", 8); }
                /* DEBUG: timerfd probe -- unconditional like epolltest. */
                if (stat("/xorg/bin/timerfdtest", &xst) == 0) {
                    int tf = fork();
                    if (tf == 0) {
                        int tl = open("/xorg/timerfd.log", 1|64|512, 0644);
                        if (tl >= 0) { dup2(tl, 1); dup2(tl, 2); close(tl); }
                        char* av[] = { "/xorg/bin/timerfdtest", NULL };
                        char* tev[] = { "PATH=/bin:/usr/bin", NULL };
                        execve(av[0], av, tev);
                        _exit(127);
                    }
                }
                /* DEBUG: epoll readiness probe -- unconditional so E10/E11
                 * (FS + abstract bind/listen/connect) give kernel verdicts
                 * even while the Xorg socket is down. */
                if (stat("/xorg/bin/epolltest", &xst) == 0) {
                    int ef = fork();
                    if (ef == 0) {
                        int el = open("/xorg/epoll.log", 1|64|512, 0644);
                        if (el >= 0) { dup2(el, 1); dup2(el, 2); close(el); }
                        char* av[] = { "/xorg/bin/epolltest", NULL };
                        char* eev[] = { "PATH=/bin:/usr/bin", NULL };
                        execve(av[0], av, eev);
                        _exit(127);
                    }
                }
                if (seen) {
                    char *xenv[] = { "DISPLAY=:0", "PATH=/xorg/bin:/bin:/usr/bin", "HOME=/root",
                                     "LD_LIBRARY_PATH=/xorg/lib:/lib64:/lib",
                                     "LD_PRELOAD=/xorg/libchk.so", "TERM=xterm",
                                     "FONTCONFIG_FILE=/xorg/etc/fonts/fonts.conf",
                                     "FONTCONFIG_PATH=/xorg/etc/fonts", NULL };
                    /* DEBUG: fontconfig alone, no X */
                    if (stat("/xorg/bin/fc-list", &xst) == 0) {
                        int ff = fork();
                        if (ff == 0) {
                            int fl = open("/xorg/fc.log", 1|64|512, 0644);
                            if (fl >= 0) { dup2(fl, 1); dup2(fl, 2); close(fl); }
                            char* av[] = { "/xorg/bin/fc-list", NULL };
                            execve(av[0], av, xenv);
                            _exit(127);
                        } else if (ff > 0) {
                            int fst = 0; waitpid(ff, &fst, 0);
                            if (xlog >= 0) { char lb[48]; int ln = snprintf(lb, sizeof(lb), "fc-list st=%d\n", fst); write(xlog, lb, ln); }
                        }
                    }
                    /* DEBUG: pointer position poller */
                    if (stat("/xorg/bin/xwatch", &xst) == 0) {
                        int xf = fork();
                        if (xf == 0) {
                            int xl = open("/xorg/xwatch.log", 1|64|512, 0644);
                            if (xl >= 0) { dup2(xl, 1); dup2(xl, 2); close(xl); }
                            char* av[] = { "/xorg/bin/xwatch", NULL };
                            execve(av[0], av, xenv);
                            _exit(127);
                        }
                    }
                    /* DEBUG: font file read integrity */
                    {
                        const char* fps[] = { "/usr/share/fonts/truetype/DejaVuSansMono.ttf",
                                              "/usr/share/fonts/truetype/JetBrainsMonoNLNerdFontMono-Regular.ttf" };
                        for (int fi = 0; fi < 2; fi++) {
                            int f = open(fps[fi], 0);
                            if (f < 0) continue;
                            u8 fb[4096]; u32 sum = 0; u64 total = 0; long n;
                            while ((n = read(f, fb, 4096)) > 0) {
                                for (long i = 0; i < n; i++) sum = sum * 131 + fb[i];
                                total += n;
                            }
                            close(f);
                            if (xlog >= 0) { char lb[96]; int ln = snprintf(lb, sizeof(lb), "font%d len=%d sum=%x\n", fi, (int)total, sum); write(xlog, lb, ln); }
                        }
                    }
                    int wpid = -1, mpid = -1, tpid = -1;
                    if (stat("/xorg/bin/dwm", &xst) == 0) {
                        int wf = fork();
                        if (wf == 0) {
                            int wl = open("/xorg/wm.log", 1|64|512, 0644);
                            if (wl >= 0) { dup2(wl, 1); dup2(wl, 2); close(wl); }
                            char* av[] = { "/xorg/bin/dwm", NULL };
                            execve(av[0], av, xenv);
                            _exit(127);
                        }
                        wpid = wf;
                    }
                    if (stat("/xorg/bin/xmessage", &xst) == 0) {
                        int mf = fork();
                        if (mf == 0) {
                            char* av[] = { "/xorg/bin/xmessage", "-geometry", "320x140", "UTMS7 X11 session", NULL };
                            execve(av[0], av, xenv);
                            _exit(127);
                        }
                        mpid = mf;
                    }
                    /* DEBUG: Xft probe */
                    if (stat("/xorg/bin/xterm", &xst) == 0) {
                        int tf = fork();
                        if (tf == 0) {
                            int tl = open("/xorg/xterm.log", 1|64|512, 0644);
                            if (tl >= 0) { dup2(tl, 1); dup2(tl, 2); close(tl); }
                            char* av[] = { "/xorg/bin/xterm", "-fa", "Mono", "-geometry", "40x10", "-e", "/bin/sleep", "5", NULL };
                            /* DEBUG: credspy traces xterm's setgid failure */
                            char* xtev[] = { "DISPLAY=:0", "PATH=/xorg/bin:/bin:/usr/bin", "HOME=/root",
                                             "LD_LIBRARY_PATH=/xorg/lib:/lib64:/lib",
                                             "LD_PRELOAD=/xorg/libchk.so:/xorg/credspy.so", "TERM=xterm",
                                             "FONTCONFIG_FILE=/xorg/etc/fonts/fonts.conf",
                                             "FONTCONFIG_PATH=/xorg/etc/fonts", NULL };
                            execve(av[0], av, xtev);
                            _exit(127);
                        }
                        tpid = tf;
                    }
                    /* DEBUG: Xft step probe */
                    int fpid = -1;
                    if (stat("/xorg/bin/xftprobe", &xst) == 0) {
                        int pf = fork();
                        if (pf == 0) {
                            int pl = open("/xorg/xft.log", 1|64|512, 0644);
                            if (pl >= 0) { dup2(pl, 1); dup2(pl, 2); close(pl); }
                            char* av[] = { "/xorg/bin/xftprobe", NULL };
                            /* DEBUG: xspy traces connect/read failures */
                            char* xftev[] = { "DISPLAY=:0", "PATH=/xorg/bin:/bin:/usr/bin", "HOME=/root",
                                              "LD_LIBRARY_PATH=/xorg/lib:/lib64:/lib",
                                              "LD_PRELOAD=/xorg/libchk.so:/xorg/xspy.so", "TERM=xterm",
                                              "FONTCONFIG_FILE=/xorg/etc/fonts/fonts.conf",
                                              "FONTCONFIG_PATH=/xorg/etc/fonts", NULL };
                            execve(av[0], av, xftev);
                            _exit(127);
                        }
                        fpid = pf;
                    }
                    /* DEBUG: pointer drag client */
                    if (stat("/xorg/bin/dragtest", &xst) == 0) {
                        int df = fork();
                        if (df == 0) {
                            int dl = open("/xorg/drag.log", 1|64|512, 0644);
                            if (dl >= 0) { dup2(dl, 1); dup2(dl, 2); close(dl); }
                            char* av[] = { "/xorg/bin/dragtest", NULL };
                            execve(av[0], av, xenv);
                            _exit(127);
                        }
                    }
                    /* Wayland session runs in the separate wayland-only mode (no concurrent
                     * Xorg: single DRM/KMS master). */
                    int wcp = -1;
                    int wlp = -1;
                    /* One-shot protocol check, logged for diagnostics. */
                    int cf = fork();
                    if (cf == 0) {
                        int of = open("/xorg/xset.log", 1|64|512, 0644);
                        if (of >= 0) { dup2(of, 1); dup2(of, 2); close(of); }
                        char* av[] = { "/xorg/bin/xset", "q", NULL };
                        execve(av[0], av, xenv);
                        _exit(127);
                    } else if (cf > 0) {
                        /* bounded wait: a hung xset (dead Xorg) must not stall
                         * the rest of the session bring-up */
                        int cst = 0;
                        int done = 0;
                        for (int wi2 = 0; wi2 < 300 && !done; wi2++) {
                            if (waitpid(cf, &cst, 1) == cf) done = 1;
                            else { volatile u64 d2 = 0; for (d2 = 0; d2 < 2000000ULL; d2++) { } }
                        }
                        if (xlog >= 0) { char lb[56]; int ln = snprintf(lb, sizeof(lb), "xset st=%d done=%d\n", cst, done); write(xlog, lb, ln); }
                    }
                    /* DEBUG: give clients a few seconds, then report liveness */
                    {
                        int slp = fork();
                        if (slp == 0) { char* av[] = { "/bin/sleep", "3", NULL }; char* ev[] = { "PATH=/bin:/usr/bin", NULL }; execve("/bin/sleep", av, ev); _exit(127); }
                        else if (slp > 0) { int sst = 0; waitpid(slp, &sst, 0); }
                        int st1 = 0, st2 = 0, st3 = 0, st4 = 0;
                        int w1 = wpid > 0 ? waitpid(wpid, &st1, 1) : -2;
                        int m1 = mpid > 0 ? waitpid(mpid, &st2, 1) : -2;
                        int t1 = tpid > 0 ? waitpid(tpid, &st3, 1) : -2;
                        int f1 = fpid > 0 ? waitpid(fpid, &st4, 1) : -2;
                        int st5 = 0, st6 = 0;
                        int wl1 = wlp > 0 ? waitpid(wlp, &st5, 1) : -2;
                        int wl2 = wcp > 0 ? waitpid(wcp, &st6, 1) : -2;
                        if (xlog >= 0) { char lb[192]; int ln = snprintf(lb, sizeof(lb), "XT: dwm=%d st=%d xmsg=%d st=%d xterm=%d st=%d xft=%d st=%d wlc=%d st=%d wls=%d st=%d\n", w1, st1, m1, st2, t1, st3, f1, st4, wl1, st5, wl2, st6); write(xlog, lb, ln); }
                        printf("XT: dwm=%d st=%d xmsg=%d st=%d xterm=%d st=%d xft=%d st=%d wlc=%d st=%d wls=%d st=%d\n", w1, st1, m1, st2, t1, st3, f1, st4, wl1, st5, wl2, st6);
                    }
                    /* DEBUG: plain fb X server (Xvfb) on the same kernel.
                     * If the Xft glyph probe passes here the glyph bug is
                     * in the Xorg driver/config, not in the kernel. */
                    if (stat("/xorg/bin/Xvfb", &xst) == 0) {
                        int vf = fork();
                        if (vf == 0) {
                            int vl = open("/xorg/xvfb.log", 1|64|512, 0644);
                            if (vl >= 0) { dup2(vl, 1); dup2(vl, 2); close(vl); }
                            char* av[] = { "/xorg/bin/Xvfb", ":1", "-screen", "0", "1024x768x24", NULL };
                            char* ev[] = { "PATH=/xorg/bin:/bin:/usr/bin", "HOME=/root",
                                           "LD_LIBRARY_PATH=/xorg/lib:/lib64:/lib", NULL };
                            execve(av[0], av, ev);
                            _exit(127);
                        }
                        int vseen = 0;
                        for (int vi = 0; vi < 60 && !vseen; vi++) {
                            sleep(1);
                            if (stat("/tmp/.X11-unix/X1", &xst) == 0) vseen = 1;
                        }
                        if (vseen) {
                            sleep(3);
                            int qf = fork();
                            if (qf == 0) {
                                int ql = open("/xorg/xvfbprobe.log", 1|64|512, 0644);
                                if (ql >= 0) { dup2(ql, 1); dup2(ql, 2); close(ql); }
                                char* av[] = { "/xorg/bin/xset", "q", NULL };
                                char* ev[] = { "DISPLAY=:1", "PATH=/xorg/bin:/bin", "HOME=/root",
                                               "LD_LIBRARY_PATH=/xorg/lib:/lib64:/lib", NULL };
                                execve(av[0], av, ev);
                                _exit(127);
                            } else if (qf > 0) { int qst = 0; waitpid(qf, &qst, 0); }
                            int pf = fork();
                            if (pf == 0) {
                                int pl = open("/xorg/xvfbprobe.log", 1|64|512, 0644);
                                if (pl >= 0) { dup2(pl, 1); dup2(pl, 2); close(pl); }
                                char* av[] = { "/xorg/bin/xftprobe", NULL };
                                char* ev[] = { "DISPLAY=:1", "PATH=/xorg/bin:/bin", "HOME=/root",
                                               "LD_LIBRARY_PATH=/xorg/lib:/lib64:/lib", NULL };
                                execve(av[0], av, ev);
                                _exit(127);
                            } else if (pf > 0) { int pst = 0; waitpid(pf, &pst, 0); }
                        }
                    }
                }
            }
        }
        if (xlog >= 0) close(xlog);
    }
x11_done:

    while (1) {
        int pid = fork();
        printf("[init] shell fork pid=%d\n", pid); fflush(stdout);
        if (pid == 0) {
            printf("[init] child execing /bin/sfsh\n"); fflush(stdout);
            char *argv[] = { "/bin/sfsh", NULL };
            char *envp[] = {(char*)"PATH=/bin:/usr/bin:/sbin",(char*)"HOME=/root",(char*)"TERM=xterm-256color",(char*)"LD_LIBRARY_PATH=/lib64:/lib",(char*)"WAND_LIB_PATH=/libw",(char*)"USER=root",(char*)"LOGNAME=root",(char*)"SHELL=/bin/sfsh",(char*)"HOSTNAME=utms7",0};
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
