sc.false

extern fn uz_puts(u8* s) -> i32;
extern fn disk_create_table(u8* dev, i32 gpt) -> i32;
extern fn partition_create(u8* dev, u64 size_mb, i32 ptype) -> i32;
extern fn partition_format(u8* dev, u8* fstype) -> i32;
extern fn partition_mount(u8* dev, u8* point) -> i32;
extern fn mkdir(u8* path, i32 mode) -> i32;
extern fn open(u8* path, i32 flags, i32 mode) -> i32;
extern fn read(i32 fd, u8* buf, u64 n) -> i64;
extern fn write(i32 fd, u8* buf, u64 n) -> i64;
extern fn close(i32 fd) -> i32;
extern fn opendir(u8* path) -> u64;
extern fn readdir(u64 dir) -> u64;
extern fn closedir(u64 dir) -> i32;
extern fn strcmp(u8* a, u8* b) -> i32;
extern fn strlen(u8* s) -> u64;
extern fn uz_fmt2(u8* buf, u64 n, u8* fmt, u8* a, u8* b) -> i32;
extern fn uz_write_grub_cfg(i32 fd) -> i32;

const O_RDONLY = 0;
const O_WRONLY = 1;
const O_CREAT = 64;
const O_TRUNC = 512;

struct DirEnt64 { u64 d_ino; u64 d_off; u16 d_reclen; u8 d_type; u8 name0; }

fn ok(u8* s) -> u32 { uz_puts("[OK] "); uz_puts(s); uz_puts("\n"); return(0); }
fn bad(u8* s) -> u32 { uz_puts("[BAD] "); uz_puts(s); uz_puts("\n"); return(1); }

fn copy_file(u8* src, u8* dst) -> i32 {
    i32 in_fd = open(src, O_RDONLY, 0);
    if (in_fd < 0) { uz_puts("copy: open src failed: "); uz_puts(src); uz_puts("\n"); return(-1); }
    i32 out_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out_fd < 0) { close(in_fd); uz_puts("copy: open dst failed: "); uz_puts(dst); uz_puts("\n"); return(-1); }
    u8 buf[4096];
    for (;;) {
        i64 n = read(in_fd, buf, 4096);
        if (n <= 0) { break; }
        i64 w = write(out_fd, buf, (u64)n);
        if (w != n) { close(in_fd); close(out_fd); return(-1); }
    }
    close(in_fd); close(out_fd);
    return(0);
}

fn copy_dir_files(u8* src_dir, u8* dst_dir) -> i32 {
    u64 d = opendir(src_dir);
    if (d == 0) { uz_puts("opendir failed: "); uz_puts(src_dir); uz_puts("\n"); return(-1); }
    for (;;) {
        u64 e = readdir(d);
        if (e == 0) { break; }
        u8* name = (u8*)(e + 19);
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) { continue; }
        u8 src[512]; u8 dst[512];
        uz_fmt2(src, 512, "%s/%s", src_dir, name);
        uz_fmt2(dst, 512, "%s/%s", dst_dir, name);
        copy_file(src, dst);
    }
    closedir(d);
    return(0);
}

export fn install_run(i32 argc, u64 argv_ptr) -> i32 {
    uz_puts("UTMS7 installer (Wand)\n");
    uz_puts("usage: install <disk>  e.g. install /dev/sda\n");
    if (argc < 2) { return(1); }
    u64* argv = (u64*)argv_ptr;
    u8* disk = (u8*)argv[1];
    uz_puts("target disk: "); uz_puts(disk); uz_puts("\n");

    if (disk_create_table(disk, 1) != 0) { bad("gpt"); return(1); } ok("gpt");
    // ESP: 512MB FAT32
    if (partition_create(disk, 512, 2) != 0) { bad("create esp"); return(1); } ok("create esp");
    // Root: rest UFS
    if (partition_create(disk, 999999, 1) != 0) { bad("create root"); return(1); } ok("create root");

    u8 esp[64]; u8 root[64];
    uz_fmt2(esp, 64, "%s1", disk, "");
    uz_fmt2(root, 64, "%s2", disk, "");

    if (partition_format(esp, "fat32") != 0) { bad("mkfs esp"); return(1); } ok("mkfs esp");
    if (partition_format(root, "ufs") != 0) { bad("mkfs root"); return(1); } ok("mkfs root");

    mkdir("/mnt", 0755); mkdir("/esp", 0755);
    if (partition_mount(root, "/mnt") != 0) { bad("mount root"); return(1); } ok("mount root");
    if (partition_mount(esp, "/esp") != 0) { bad("mount esp"); return(1); } ok("mount esp");

    mkdir("/mnt/bin", 0755); mkdir("/mnt/dev", 0755); mkdir("/mnt/tmp", 0755); mkdir("/mnt/etc", 0755);
    mkdir("/mnt/boot", 0755); mkdir("/mnt/modules", 0755);
    mkdir("/esp/boot", 0755); mkdir("/esp/boot/grub", 0755);

    // Copy modules from VFS root (ISO modules are exposed) into /mnt/bin and /esp/modules
    mkdir("/esp/modules", 0755);
    copy_dir_files("/", "/mnt/bin");
    copy_dir_files("/", "/esp/modules");

    // kernel.bin is packaged as a module by UTMS ISO build
    if (copy_file("/kernel.bin", "/esp/boot/kernel.bin") != 0) {
        if (copy_file("/modules/kernel.bin", "/esp/boot/kernel.bin") != 0) {
            uz_puts("[WARN] kernel.bin not found in VFS; copy manually to /esp/boot/kernel.bin\n");
        } else { ok("kernel.bin"); }
    } else { ok("kernel.bin"); }

    i32 fd = open("/esp/boot/grub/grub.cfg", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        uz_write_grub_cfg(fd);
        close(fd);
        ok("grub.cfg");
    } else {
        bad("grub.cfg");
    }

    uz_puts("NOTE: GRUB bootloader must be installed to ESP for UEFI boot (host/firmware step).\n");
    uz_puts("install: filesystem layout prepared\n");
    return(0);
}
