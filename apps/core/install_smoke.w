sc.false
extern fn uz_puts(u8* s) -> i32;
extern fn disk_create_table(u8* dev, i32 gpt) -> i32;
extern fn partition_create(u8* dev, u64 size_mb, i32 ptype) -> i32;
extern fn partition_format(u8* dev, u8* fstype) -> i32;
extern fn partition_mount(u8* dev, u8* point) -> i32;
extern fn mkdir(u8* path, i32 mode) -> i32;
extern fn open(u8* path, i32 flags, i32 mode) -> i32;
extern fn close(i32 fd) -> i32;
extern fn opendir(u8* path) -> u64;
extern fn readdir(u64 dir) -> u64;
extern fn closedir(u64 dir) -> i32;
extern fn strcmp(u8* a, u8* b) -> i32;
extern fn strlen(u8* s) -> u64;
extern fn write(i32 fd, u8* buf, u64 n) -> i64;
extern fn read(i32 fd, u8* buf, u64 n) -> i64;

const O_RDONLY=0; const O_WRONLY=1; const O_CREAT=64; const O_TRUNC=512;
struct DirEnt64 { u64 d_ino; u64 d_off; u16 d_reclen; u8 d_type; u8 name0; }
fn ok(u8* s)->u32{uz_puts("[OK] ");uz_puts(s);uz_puts("\n");return(0);}
fn bad(u8* s)->u32{uz_puts("[BAD] ");uz_puts(s);uz_puts("\n");return(1);}
export fn install_smoke_run() -> i32 {
    uz_puts("INSTALLSMOKE start\n");
    if (disk_create_table("/dev/sda",1)!=0){bad("gpt");return(1);} ok("gpt");
    if (partition_create("/dev/sda",64,2)!=0){bad("esp");return(1);} ok("esp");
    if (partition_create("/dev/sda",999999,1)!=0){bad("root");return(1);} ok("root");
    if (partition_format("/dev/sda1","fat32")!=0){bad("mkfs esp");return(1);} ok("mkfs esp");
    if (partition_format("/dev/sda2","ufs")!=0){bad("mkfs ufs");return(1);} ok("mkfs ufs");
    mkdir("/mnt",0755); mkdir("/esp",0755);
    if (partition_mount("/dev/sda2","/mnt")!=0){bad("mount root");return(1);} ok("mount root");
    if (partition_mount("/dev/sda1","/esp")!=0){bad("mount esp");return(1);} ok("mount esp");
    mkdir("/esp/boot",0755); mkdir("/esp/boot/grub",0755); mkdir("/mnt/bin",0755);
    i32 fd=open("/esp/boot/grub/grub.cfg",O_WRONLY|O_CREAT|O_TRUNC,0644);
    if(fd<0){bad("grub");return(1);}
    u8* cfg="set timeout=5\nmenuentry \"UTMS7\" {\n  multiboot2 /boot/kernel.bin\n  boot\n}\n";
    write(fd,cfg,strlen(cfg)); close(fd); ok("grub.cfg");
    fd=open("/esp/boot/grub/grub.cfg",O_RDONLY,0);
    if(fd<0){bad("grub read");return(1);} u8 gbuf[16]; for(i32 gi=0;gi<16;gi++){gbuf[gi]=0;} read(fd,gbuf,15); close(fd); uz_puts("GRUB:"); uz_puts(gbuf); uz_puts("\n"); ok("grub read");
    fd=open("/mnt/bin/hello.txt",O_WRONLY|O_CREAT|O_TRUNC,0644);
    if(fd<0){bad("root write");return(1);} write(fd,"rootok\n",7); close(fd); ok("root write");
    u64 d=opendir("/esp/boot/grub"); if(d==0){bad("opendir");return(1);}
    u32 seen=0; for(;;){u64 e=readdir(d); if(e==0){break;} u8* name=(u8*)(e+19); uz_puts("ENT:"); uz_puts(name); uz_puts("\n");
        if(strcmp(name,"grub.cfg")==0){seen=1;} if(strcmp(name,"GRUB.CFG")==0){seen=1;} }
    closedir(d);
    if(seen==0){bad("grub seen");return(1);} ok("grub seen");
    uz_puts("INSTALLSMOKE PASS\n");
    return(0);
}
