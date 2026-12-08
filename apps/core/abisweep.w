sc.false

// Real-binary ABI sweep (test payload).
// Runs every tool in /modules/sfc with --help and reports non-zero exits.
// stdin/stdout/stderr of the child are /dev/null so a tool that ignores
// --help cannot block the sweep on terminal input.

extern fn fork() -> i32;
extern fn execve(u64 path, u64 argv, u64 envp) -> i32;
extern fn waitpid(i32 pid, u64 status, u64 options) -> i32;
extern fn opendir(u64 name) -> u64;
extern fn readdir(u64 dirp) -> u64;
extern fn closedir(u64 dirp) -> i32;
extern fn write(i32 fd, u8* buf, u64 n) -> i64;
extern fn _exit(i32 code) -> u64;
extern fn kill(i32 pid, i32 sig) -> i32;
extern fn syscall(u64 num, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) -> i64;
extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_load_u64(u64 addr) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;

const SYS_open = 2;
const SYS_close = 3;
const SYS_dup2 = 33;
const SYS_sched_yield = 24;

u8[512] pathbuf;
u64[3] av;
u64[2] envp;
i32 child_status = 0;
u8[24] nbuf;
u32 n_ok = 0;
u32 n_bad = 0;

fn puts(u8* s) -> u64 {
    u32 n = 0;
    while (s[n] != 0) { n = n + 1; }
    write(1, s, (u64)n);
    return(0);
}

fn putnum(u64 v) -> u64 {
    if (v == 0) { write(1, "0", 1); return(0); }
    u32 i = 0;
    while (v > 0) {
        mem_store_u8((u64)nbuf + (u64)i, (u8)(48 + (v % 10)));
        v = v / 10;
        i = i + 1;
    }
    while (i > 0) {
        i = i - 1;
        write(1, (u8*)((u64)nbuf + (u64)i), 1);
    }
    return(0);
}

fn set_path(u8* name) -> u64 {
    u32 i = 0;
    while (i < 5) {
        mem_store_u8((u64)pathbuf + (u64)i, mem_load_u8((u64)"/sfc/" + (u64)i));
        i = i + 1;
    }
    u32 j = 0;
    while (i < 500) {
        u8 c = mem_load_u8((u64)name + (u64)j);
        mem_store_u8((u64)pathbuf + (u64)i, c);
        if (c == 0) { break; }
        i = i + 1;
        j = j + 1;
    }
    return(0);
}

fn run_one(u8* name) -> u64 {
    set_path(name);
    mem_store_u64((u64)av, (u64)pathbuf);
    mem_store_u64((u64)av + 8, (u64)"--help");
    mem_store_u64((u64)av + 16, 0);
    // Same library path the shell environment uses.
    mem_store_u64((u64)envp, (u64)"LD_LIBRARY_PATH=/lib64:/lib");
    mem_store_u64((u64)envp + 8, 0);
    i32 pid = fork();
    if (pid == 0) {
        i64 fd = syscall(SYS_open, (u64)"/dev/null", 2, 0, 0, 0, 0);
        if (fd >= 0) {
            syscall(SYS_dup2, (u64)fd, 0, 0, 0, 0, 0);
            syscall(SYS_dup2, (u64)fd, 1, 0, 0, 0, 0);
            syscall(SYS_close, (u64)fd, 0, 0, 0, 0, 0);
        }
        execve((u64)pathbuf, (u64)av, (u64)envp);
        _exit(127);
        return(0);
    }
    if (pid < 0) {
        n_bad = n_bad + 1;
        puts("FAIL fork "); puts(name); puts("\n");
        return(0);
    }
    i32 wr = waitpid(pid, (u64)child_status*adr, 1);
    u64 spins = 0;
    while (wr == 0 && spins < 20000) {
        syscall(SYS_sched_yield, 0, 0, 0, 0, 0, 0);
        wr = waitpid(pid, (u64)child_status*adr, 1);
        spins = spins + 1;
    }
    if (wr == 0) {
        kill(pid, 9);
        waitpid(pid, (u64)child_status*adr, 0);
        n_bad = n_bad + 1;
        puts("FAIL "); puts(name); puts(" timeout\n");
        return(0);
    }
    if (child_status == 0) {
        n_ok = n_ok + 1;
        return(0);
    }
    n_bad = n_bad + 1;
    puts("FAIL "); puts(name); puts(" status="); putnum((u64)child_status); puts("\n");
    return(0);
}

export fn main(i32 argc, u64 argv) -> i32 {
    argc = argc; argv = argv;
    puts("ABISWEEP begin\n");
    u64 d = opendir((u64)"/sfc");
    if (d == 0) { puts("ABISWEEP no dir\n"); return(1); }
    while (1) {
        u64 ent = readdir(d);
        if (ent == 0) { break; }
        u8 dt = mem_load_u8(ent + 18);
        u8 c0 = mem_load_u8(ent + 19);
        if (c0 == '.') { continue; }
        if (dt == 4) { continue; }
        run_one((u8*)(ent + 19));
    }
    closedir(d);
    puts("ABISWEEP DONE ok="); putnum((u64)n_ok); puts(" bad="); putnum((u64)n_bad); puts("\n");
    return(0);
}
