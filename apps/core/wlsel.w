sc.false

// /bin/wlsel — Wayland-only session selector (Wand).
// exit 0: /xorg mounted and /xorg/wayland-only present -> init runs Wayland-only
// exit 1: not Wayland-only -> init falls through to X11
// Per "everything new on Wand", the wayland trigger mount/detect loop lives
// here rather than in init.c. Disk order: rootfs marker, removable sdb/sdc
// first, internal sda last resort (avoids wedging the T420 internal disk).
extern fn syscall(u64 num, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) -> i64;
extern fn fork() -> i32;
extern fn execve(u64 path, u64 argv, u64 envp) -> i32;
extern fn waitpid(i32 pid, u64 status, u64 options) -> i32;
extern fn _exit(i32 code) -> u64;
extern fn write(i32 fd, u8* buf, u64 n) -> i64;
extern fn kill(i32 pid, i32 sig) -> i32;

const SYS_statx = 332;
const SYS_sched_yield = 24;
const AT_FDCWD = 0xFFFFFFFFFFFFFF9C;
const U_SYS_UMOUNT = 1002;

u8[256] stxbuf;
u64[8] av;
u64[4] envp;
i32 wstatus = 0;

fn exists(u64 path) -> u64 {
    i64 r = syscall(SYS_statx, AT_FDCWD, path, 0, 0x7FF, (u64)stxbuf, 0);
    if (r == 0) { return(1); }
    return(0);
}

fn try_dev(u64 devstr) -> u64 {
    mem_store_u64((u64)av, (u64)"/bin/udisk");
    mem_store_u64((u64)av + 8, (u64)"mount");
    mem_store_u64((u64)av + 16, devstr);
    mem_store_u64((u64)av + 24, (u64)"/xorg");
    mem_store_u64((u64)av + 32, 0);
    mem_store_u64((u64)envp, (u64)"PATH=/bin:/usr/bin:/sbin");
    mem_store_u64((u64)envp + 8, 0);
    i32 pid = fork();
    if (pid == 0) {
        execve((u64)"/bin/udisk", (u64)av, (u64)envp);
        _exit(127);
    }
    if (pid < 0) { return(0); }
    i32 wr = waitpid(pid, (u64)wstatus*adr, 1);
    u64 spins = 0;
    while (wr == 0 && spins < 30000) {
        syscall(SYS_sched_yield, 0, 0, 0, 0, 0, 0);
        wr = waitpid(pid, (u64)wstatus*adr, 1);
        spins = spins + 1;
    }
    if (wr == 0) { kill(pid, 9); waitpid(pid, (u64)wstatus*adr, 0); }
    if (exists((u64)"/xorg/wayland-only") == 1) { return(1); } // leave /xorg mounted
    syscall(U_SYS_UMOUNT, (u64)"/xorg", 0, 0, 0, 0, 0);
    return(0);
}

export fn main(i32 argc, u64 argv) -> i32 {
    if (exists((u64)"/wayland-only") == 1) { return(0); }
    if (try_dev((u64)"/dev/sdb2") == 1) { return(0); }
    if (try_dev((u64)"/dev/sdb") == 1) { return(0); }
    if (try_dev((u64)"/dev/sdb1") == 1) { return(0); }
    if (try_dev((u64)"/dev/sdc2") == 1) { return(0); }
    if (try_dev((u64)"/dev/sdc") == 1) { return(0); }
    if (try_dev((u64)"/dev/sdc1") == 1) { return(0); }
    if (try_dev((u64)"/dev/sda") == 1) { return(0); } // last resort
    return(1);
}