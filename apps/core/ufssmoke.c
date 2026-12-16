#include "../../lib/libc.h"

static int fail(const char* msg) { printf("[BAD] %s\n", msg); return 1; }
static int ok(const char* msg) { printf("[OK] %s\n", msg); return 0; }

static int file_eq(const char* path, const char* expect) {
    char buf[256]; memset(buf,0,sizeof(buf));
    int fd = open(path, O_RDONLY, 0);
    if (fd < 0) return 0;
    int n = read(fd, buf, sizeof(buf)-1);
    close(fd);
    if (n < 0) return 0;
    buf[n] = 0;
    return strcmp(buf, expect) == 0;
}

int main(void) {
    printf("UFSSMOKE start\n");
    if (mkdir("/mnt", 0755) < 0) { /* may exist */ }
    if (disk_create_table("/dev/sda", 1) != 0) return fail("gpt");
    ok("gpt");
    if (partition_create("/dev/sda", 64, 1) != 0) return fail("create");
    ok("create");
    if (partition_format("/dev/sda1", "ufs") != 0) return fail("mkfs ufs");
    ok("mkfs ufs");
    if (partition_mount("/dev/sda1", "/mnt") != 0) return fail("mount");
    ok("mount");

    if (mkdir("/mnt/dir", 0755) != 0) return fail("mkdir");
    ok("mkdir");
    int fd = open("/mnt/dir/a.txt", O_WRONLY|O_CREAT|O_TRUNC, 0644);
    if (fd < 0) return fail("create file");
    if (write(fd, "hello\n", 6) != 6) { close(fd); return fail("write"); }
    close(fd);
    ok("write");
    if (!file_eq("/mnt/dir/a.txt", "hello\n")) return fail("readback");
    ok("read");

    /* overwrite/truncate */
    fd = open("/mnt/dir/a.txt", O_WRONLY|O_CREAT|O_TRUNC, 0644);
    if (fd < 0) return fail("trunc open");
    write(fd, "bye", 3); close(fd);
    if (!file_eq("/mnt/dir/a.txt", "bye")) return fail("trunc read");
    ok("truncate");

    /* append/grow */
    fd = open("/mnt/dir/a.txt", O_WRONLY|O_APPEND, 0644);
    if (fd < 0) return fail("append open");
    write(fd, "!\n", 2); close(fd);
    if (!file_eq("/mnt/dir/a.txt", "bye!\n")) return fail("append read");
    ok("append");

    /* stat/readdir */
    struct stat st;
    if (stat("/mnt/dir/a.txt", &st) != 0) return fail("stat");
    if (st.st_size != 5) { printf("size=%llu\n",(unsigned long long)st.st_size); return fail("stat size"); }
    ok("stat");
    DIR* d = opendir("/mnt/dir");
    if (!d) return fail("opendir");
    int seen = 0;
    struct linux_dirent64* de;
    while ((de = readdir(d)) != NULL) {
        printf("ENT:%s\n", de->d_name);
        if (strcmp(de->d_name, "a.txt") == 0) seen = 1;
    }
    closedir(d);
    if (!seen) return fail("readdir");
    ok("readdir");

    /* rename */
    if (rename("/mnt/dir/a.txt", "/mnt/dir/b.txt") != 0) return fail("rename");
    if (!file_eq("/mnt/dir/b.txt", "bye!\n")) return fail("rename read");
    if (open("/mnt/dir/a.txt", O_RDONLY, 0) >= 0) return fail("old exists");
    ok("rename");

    /* unlink/rmdir */
    if (unlink("/mnt/dir/b.txt") != 0) return fail("unlink");
    ok("unlink");
    if (rmdir("/mnt/dir") != 0) return fail("rmdir");
    ok("rmdir");

    /* nested persistence test file */
    if (mkdir("/mnt/persist", 0755) != 0) return fail("mkdir persist");
    fd = open("/mnt/persist/p.txt", O_WRONLY|O_CREAT|O_TRUNC, 0644);
    if (fd < 0) return fail("persist create");
    write(fd, "persist", 7); close(fd);
    ok("persist write");
    syscall(SYS_sync,0,0,0,0,0,0);

    if (partition_umount("/mnt") != 0) return fail("umount");
    ok("umount");
    if (partition_mount("/dev/sda1", "/mnt") != 0) return fail("remount");
    ok("remount");
    if (!file_eq("/mnt/persist/p.txt", "persist")) return fail("persist read");
    ok("persist");

    printf("UFSSMOKE PASS\n");
    return 0;
}
