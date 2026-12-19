sc.false

// utms-gpuinfo - print GPU / connector / framebuffer / panel info.
// Reads kernel sysfs/proc directly (PCI IDs, DRM connectors, /proc/fb,
// /proc/i915_diag, DMI).  Pure Wand user program.

extern fn syscall(u64 num, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) -> i64;
extern fn opendir(u64 name) -> u64;
extern fn readdir(u64 dirp) -> u64;
extern fn closedir(u64 dirp) -> i32;

// UTMS7 syscall numbers (include/syscall.h): read=0, write=1, open=2.
// Directory listing uses libc opendir/readdir (getdents64=217 internally).

u8[4096] dbuf;
u8[512] pathbuf;
u8[256] fbuf;
u8[64] numbuf;

fn puts(u8* s) -> u64 {
    u64 n = 0;
    while (s[n] != 0) { n = n + 1; }
    return syscall(1, 1, (u64)s, n, 0, 0, 0);
}

fn nl() -> u64 {
    return syscall(1, 1, (u64)"\n", 1, 0, 0, 0);
}

fn putnum(u64 v) -> u64 {
    u64 i = 0;
    if (v == 0) { numbuf[0] = 48; syscall(1, 1, (u64)numbuf, 1, 0, 0, 0); return 0; }
    while (v > 0) {
        numbuf[i] = (u8)(48 + (v % 10));
        v = v / 10;
        i = i + 1;
    }
    while (i > 0) {
        i = i - 1;
        syscall(1, 1, (u64)(numbuf + i), 1, 0, 0, 0);
    }
    return 0;
}

fn puthex(u64 v) -> u64 {
    puts("0x");
    u64 i = 0;
    if (v == 0) { syscall(1, 1, (u64)"0", 1, 0, 0, 0); return 0; }
    while (v > 0) {
        u64 d = v & 0xF;
        u8 c;
        if (d < 10) { c = (u8)(48 + d); } else { c = (u8)(87 + d); }
        numbuf[i] = c;
        i = i + 1;
        v = v >> 4;
    }
    while (i > 0) {
        i = i - 1;
        syscall(1, 1, (u64)(numbuf + i), 1, 0, 0, 0);
    }
    return 0;
}

fn build_path(u8* prefix, u8* name) -> u64 {
    u64 i = 0;
    while (prefix[i] != 0 && i < 200) { pathbuf[i] = prefix[i]; i = i + 1; }
    pathbuf[i] = '/';
    i = i + 1;
    u64 j = 0;
    while (name[j] != 0 && i < 250) { pathbuf[i] = name[j]; i = i + 1; j = j + 1; }
    pathbuf[i] = 0;
    return i;
}

fn read_file(u64 path, u64 max) -> i64 {
    i64 fd = syscall(2, path, 0, 0, 0, 0, 0); // open O_RDONLY
    if (fd < 0) { return -1; }
    i64 total = 0;
    while (total < (i64)max) {
        i64 r = syscall(0, fd, (u64)fbuf + total, (u64)(max - total), 0, 0, 0);
        if (r <= 0) { break; }
        total = total + r;
    }
    syscall(3, fd, 0, 0, 0, 0, 0);
    return total;
}

fn print_file(u64 path) -> i64 {
    i64 n = read_file(path, 255);
    if (n <= 0) { return n; }
    fbuf[n] = 0;
    syscall(1, 1, (u64)fbuf, (u64)n, 0, 0, 0);
    return n;
}

fn print_path(u64 path, u8* label) -> i64 {
    puts(label);
    puts(": ");
    i64 n = print_file(path);
    if (n <= 0) { puts("<missing>"); }
    nl();
    return n;
}

fn read_u32(u64 path) -> u64 {
    i64 n = read_file(path, 63);
    if (n <= 0) { return 0; }
    fbuf[n] = 0;
    u64 v = 0;
    i64 i = 0;
    if (fbuf[0] == '0' && (fbuf[1] == 'x' || fbuf[1] == 'X')) { i = 2; }
    while (i < n) {
        u8 c = fbuf[i];
        u64 d;
        if (c >= 48 && c <= 57) { d = (u64)(c - 48); }
        else if (c >= 97 && c <= 102) { d = (u64)(c - 87); }
        else if (c >= 65 && c <= 70) { d = (u64)(c - 55); }
        else { i = i + 1; continue; }
        v = (v << 4) | d;
        i = i + 1;
    }
    return v;
}

fn gpu_label(u64 ven, u64 dev) -> u64 {
    if (ven == 0x1002) {
        if (dev == 0x67DF) { puts(" [AMD Polaris10 / RX570]"); return 1; }
        if (dev == 0x15D8) { puts(" [AMD Vega 7 / Renoir]"); return 1; }
    }
    if (ven == 0x10de) {
        if (dev == 0x1C82 || dev == 0x1C83 || dev == 0x1C8C) { puts(" [NVIDIA GP107]"); return 1; }
        if (dev == 0x1B82) { puts(" [NVIDIA GP102 / GTX 1080 Ti class]"); return 1; }
        if (dev == 0x2F04) { puts(" [NVIDIA GB205 / RTX 5070 class]"); return 1; }
    }
    if (ven == 0x8086) { puts(" [Intel i915]"); return 1; }
    return 0;
}

fn list_pci() -> i64 {
    u64 dir = opendir((u64)"/sys/bus/pci/devices");
    if (dir == 0) { puts("PCI: <unavailable>\n"); return -1; }
    u64 gpus = 0;
    u64 entries = 0;
    u64 ent = readdir(dir);
    while (ent != 0) {
        u8* p = (u8*)ent;
        u16 reclen = p[16] | ((u64)p[17] << 8);
        u8* name = p + 19;
        if (reclen >= 20 && name[0] != '.' && name[0] != 0) {
            build_path("/sys/bus/pci/devices", name);
            u64 slash = 0;
            while (pathbuf[slash] != 0) { slash = slash + 1; }
            pathbuf[slash] = '/'; pathbuf[slash + 1] = 'v'; pathbuf[slash + 2] = 'e';
            pathbuf[slash + 3] = 'n'; pathbuf[slash + 4] = 'd'; pathbuf[slash + 5] = 'o';
            pathbuf[slash + 6] = 'r'; pathbuf[slash + 7] = 0;
            u64 ven = read_u32((u64)pathbuf);
            build_path("/sys/bus/pci/devices", name);
            slash = 0;
            while (pathbuf[slash] != 0) { slash = slash + 1; }
            pathbuf[slash] = '/'; pathbuf[slash + 1] = 'd'; pathbuf[slash + 2] = 'e';
            pathbuf[slash + 3] = 'v'; pathbuf[slash + 4] = 'i'; pathbuf[slash + 5] = 'c';
            pathbuf[slash + 6] = 'e'; pathbuf[slash + 7] = 0;
            u64 dev = read_u32((u64)pathbuf);
            entries = entries + 1;
            if (ven == 0 && dev == 0) {
                build_path("/sys/bus/pci/devices", name);
                slash = 0;
                while (pathbuf[slash] != 0) { slash = slash + 1; }
                pathbuf[slash] = '/'; pathbuf[slash + 1] = 'c'; pathbuf[slash + 2] = 'o';
                pathbuf[slash + 3] = 'n'; pathbuf[slash + 4] = 'f'; pathbuf[slash + 5] = 'i';
                pathbuf[slash + 6] = 'g'; pathbuf[slash + 7] = 0;
                i64 cn = read_file(pathbuf, 64);
                if (cn >= 8) {
                    ven = (u64)fbuf[2] | ((u64)fbuf[3] << 8);
                    dev = (u64)fbuf[0] | ((u64)fbuf[1] << 8);
                    puts(" (config)");
                }
            }
            puts("PCI ");
            puts(name);
            puts(" vendor=");
            puthex(ven);
            puts(" device=");
            puthex(dev);
            if (gpu_label(ven, dev)) { gpus = gpus + 1; }
            nl();
        }
        ent = readdir(dir);
    }
    closedir(dir);
    puts("PCI entries: ");
    putnum(entries);
    nl();
    if (gpus == 0) { puts("GPU: <none found>\n"); }
    return gpus;
}

fn list_drm() -> u64 {
    u64 connected = 0;
    u64 dir = opendir((u64)"/sys/class/drm");
    if (dir == 0) { puts("DRM: <unavailable>\n"); return 0; }
    u64 ent = readdir(dir);
    while (ent != 0) {
        u8* p = (u8*)ent;
        u16 reclen = p[16] | ((u64)p[17] << 8);
        u8 dtype = p[18];
        u8* name = p + 19;
        if (reclen < 20) { break; }
        if (name[0] != '.' && name[0] != 0) {
            if (name[0] == 'c' && name[1] == 'a' && name[2] == 'r' && name[3] == 'd'
                && name[4] == '0' && name[5] == '-') {
                build_path("/sys/class/drm", name);
                u64 slash = 0;
                while (pathbuf[slash] != 0) { slash = slash + 1; }
                pathbuf[slash] = '/'; pathbuf[slash + 1] = 's'; pathbuf[slash + 2] = 't';
                pathbuf[slash + 3] = 'a'; pathbuf[slash + 4] = 't'; pathbuf[slash + 5] = 'u';
                pathbuf[slash + 6] = 0;
                i64 k = read_file(pathbuf, 63);
                if (k > 0) {
                    fbuf[k] = 0;
                    puts("connector ");
                    puts(name);
                    puts(": ");
                    syscall(1, 1, (u64)fbuf, (u64)k, 0, 0, 0);
                    nl();
                    if (fbuf[0] == 'c' && fbuf[1] == 'o' && fbuf[2] == 'n' && fbuf[3] == 'n'
                        && fbuf[4] == 'e' && fbuf[5] == 'c' && fbuf[6] == 't' && fbuf[7] == 'e'
                        && fbuf[8] == 'd') { connected = connected + 1; }
                }
            }
        }
        ent = readdir(dir);
    }
    closedir(dir);
    return connected;
}

export fn main(i32 argc, u64 argv) -> i32 {
    (void)argc; (void)argv;
    puts("UTMS7 GPU/PANEL INFO\n");
    puts("== PCI devices (sysfs; class attr not exposed) ==\n");
    u64 gpus = list_pci();
    puts("\n== DRM ==\n");
    puts("cards/connectors:\n");
    u64 conn = list_drm();
    puts("\n== framebuffer (/proc/fb) ==\n");
    print_file((u64)"/proc/fb");
    nl();
    puts("\n== driver/fb diag (/proc/i915_diag) ==\n");
    print_file((u64)"/proc/i915_diag");
    nl();
    puts("\n== DMI ==\n");
    print_path((u64)"/sys/class/dmi/id/sys_vendor", "sys_vendor");
    print_path((u64)"/sys/class/dmi/id/product_name", "product_name");
    print_path((u64)"/sys/class/dmi/id/board_name", "board_name");
    puts("\n== panel summary ==\n");
    if (conn > 0) { puts("panel: connected DRM connector present\n"); }
    else if (gpus > 0) { puts("panel: GPU PCI device present, no DRM connector bound (BIOS scanout / no modeset)\n"); }
    else { puts("panel: unknown (no GPU PCI device / no DRM connector)\n"); }
    return 0;
}