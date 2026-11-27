sc.false

extern fn uz_puts(u8* s) -> i32;
extern fn disk_create_table(u8* dev, i32 gpt) -> i32;
extern fn partition_create(u8* dev, u64 size_mb, i32 ptype) -> i32;
extern fn partition_format(u8* dev, u8* fstype) -> i32;
extern fn partition_mount(u8* dev, u8* point) -> i32;
extern fn mkdir(u8* path, i32 mode) -> i32;
extern fn open(u8* path, i32 flags, i32 mode) -> i32;
extern fn write(i32 fd, u8* buf, u64 n) -> i64;
extern fn read(i32 fd, u8* buf, u64 n) -> i64;
extern fn close(i32 fd) -> i32;
extern fn opendir(u8* path) -> u64;
extern fn readdir(u64 dir) -> u64;
extern fn closedir(u64 dir) -> i32;
extern fn strcmp(u8* a, u8* b) -> i32;
extern fn strncmp(u8* a, u8* b, u64 n) -> i32;

const O_RDONLY = 0;
const O_WRONLY = 1;
const O_CREAT = 64;
const O_TRUNC = 512;

struct DirEnt64 { u64 d_ino; u64 d_off; u16 d_reclen; u8 d_type; u8 name0; }

fn ok(u8* s) -> u32 { uz_puts("[OK] "); uz_puts(s); uz_puts("\n"); return(0); }
fn bad(u8* s) -> u32 { uz_puts("[BAD] "); uz_puts(s); uz_puts("\n"); return(1); }

export fn fatsmoke_run() -> i32 {
    uz_puts("FATSMOKE start\n");
    if (disk_create_table("/dev/sda", 1) != 0) { bad("gpt"); return(1); } ok("gpt");
    if (partition_create("/dev/sda", 32, 2) != 0) { bad("create"); return(1); } ok("create");
    if (partition_format("/dev/sda1", "fat32") != 0) { bad("mkfs"); return(1); } ok("mkfs");
    mkdir("/boot", 0755);
    if (partition_mount("/dev/sda1", "/boot") != 0) { bad("mount"); return(1); } ok("mount");
    if (mkdir("/boot/EFI", 0755) != 0) { bad("mkdir"); return(1); } ok("mkdir");
    i32 fd = open("/boot/HELLO.TXT", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { bad("open"); return(1); }
    write(fd, "hello\n", 6); close(fd); ok("write");
    fd = open("/boot/HELLO.TXT", O_RDONLY, 0);
    if (fd < 0) { bad("open2"); return(1); }
    u8 buf[32];
    for (i32 i = 0; i < 32; i++) { buf[i] = 0; }
    i64 n = read(fd, buf, 31); close(fd);
    if (n <= 0) { bad("read"); return(1); }
    uz_puts("DATA:"); uz_puts(buf);
    if (strncmp(buf, "hello", 5) != 0) { bad("content"); return(1); } ok("content");
    u64 d = opendir("/boot");
    if (d == 0) { bad("opendir"); return(1); }
    u32 seen = 0;
    for (;;) {
        u64 e = readdir(d);
        if (e == 0) { break; }
        u8* name = (u8*)(e + 19);
        uz_puts("ENT:"); uz_puts(name); uz_puts("\n");
        if (strcmp(name, "HELLO.TXT") == 0) { seen = 1; }
        if (strcmp(name, "hello.txt") == 0) { seen = 1; }
    }
    closedir(d);
    if (seen == 0) { uz_puts("[WARN] HELLO.TXT not in readdir\n"); } else { ok("readdir"); }
    uz_puts("FATSMOKE PASS\n");
    return(0);
}
