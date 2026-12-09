sc.false

// OOM killer test, pure Wand.
// A child holds a large address space while the parent keeps allocating
// incompressible pages.  The kernel must kill the child (the biggest
// victim) instead of freezing, and the parent must survive to see it.

extern fn syscall(u64 num, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) -> i64;
extern fn write(i32 fd, u8* buf, u64 n) -> i64;

const CHILD_BYTES = 16777216;
const CHUNK = 1048576;
const MAX_CHUNKS = 256;

const SYS_MMAP = 9;
const SYS_NANOSLEEP = 35;
const SYS_FORK = 57;
const SYS_WAIT4 = 61;

i32[1] wst;
u64[2] ts;
u64 rng = 0x9E3779B97F4A7C15;

fn rnd() -> u64 {
    rng = rng ^ (rng << 13);
    rng = rng ^ (rng >> 7);
    rng = rng ^ (rng << 17);
    return(rng);
}

fn fill(u8* p, u64 n) -> u64 {
    for (u64 i = 0; i < n; i = i + 8) {
        u64 v = rnd();
        p[i] = (u8)(v & 0xFF);
        p[i + 1] = (u8)((v >> 8) & 0xFF);
        p[i + 2] = (u8)((v >> 16) & 0xFF);
        p[i + 3] = (u8)((v >> 24) & 0xFF);
        p[i + 4] = (u8)((v >> 32) & 0xFF);
        p[i + 5] = (u8)((v >> 40) & 0xFF);
        p[i + 6] = (u8)((v >> 48) & 0xFF);
        p[i + 7] = (u8)((v >> 56) & 0xFF);
    }
    return(0);
}

fn fail(u8* what) -> i32 {
    write(1, "OOMTEST FAIL: ", 14);
    u32 n = 0;
    while (what[n] != 0) { n = n + 1; }
    write(1, what, n);
    write(1, "\n", 1);
    return(1);
}

fn child_run() -> i32 {
    i64 m = syscall(SYS_MMAP, 0, CHILD_BYTES, 3, 0x22, 0, 0);
    if (m < 0) { return(fail("child mmap")); }
    fill((u8*)m, CHILD_BYTES);
    ts[0] = 0; ts[1] = 100000000;
    while (1 == 1) { syscall(SYS_NANOSLEEP, (u64)ts, 0, 0, 0, 0, 0); }
    return(0);
}

export fn main(i32 argc, u64 argv) -> i32 {
    argc = argc; argv = argv;

    i64 pid = syscall(SYS_FORK, 0, 0, 0, 0, 0, 0);
    if (pid == 0) { return(child_run()); }
    if (pid < 0) { return(fail("fork")); }

    u64 total = 0;
    for (u32 c = 0; c < MAX_CHUNKS; c = c + 1) {
        i64 m = syscall(SYS_MMAP, 0, CHUNK, 3, 0x22, 0, 0);
        if (m < 0) { return(fail("parent mmap")); }
        fill((u8*)m, CHUNK);
        total = total + CHUNK;

        i64 w = syscall(SYS_WAIT4, (u64)pid, (u64)wst, 1, 0, 0, 0);
        if (w == pid) {
            u32 code = ((u32)wst[0] >> 8) & 0xFF;
            if (code == 137) {
                write(1, "OOMTEST PASS\n", 13);
                return(0);
            }
            return(fail("child status"));
        }
    }
    return(fail("no oom"));
}
