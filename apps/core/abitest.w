sc.false

// Linux ABI test suite (pure Wand test payload).
// Covers: mmap/mprotect/munmap variants, epoll, futex, clone, basic signals.
// Uses the Linux x86_64 UAPI layouts directly, not the kernel's C structs.

extern fn syscall(u64 num, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) -> i64;
extern fn write(i32 fd, u8* buf, u64 n) -> i64;
extern fn read(i32 fd, u8* buf, u64 n) -> i64;
extern fn pthread_create(u64 thread, u64 attr, u64 start, u64 arg) -> i32;
extern fn pthread_join(u64 thread, u64 retval) -> i32;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;

const SYS_read = 0;
const SYS_open = 2;
const SYS_close = 3;
const SYS_mmap = 9;
const SYS_mprotect = 10;
const SYS_munmap = 11;
const SYS_poll = 7;
const SYS_lseek = 8;
const SYS_brk = 12;
const SYS_rt_sigaction = 13;
const SYS_dup = 32;
const SYS_dup2 = 33;
const SYS_nanosleep = 35;
const SYS_pipe = 22;
const SYS_sched_yield = 24;
const SYS_getpid = 39;
const SYS_clone = 56;
const SYS_exit = 60;
const SYS_kill = 62;
const SYS_futex = 202;
const SYS_epoll_ctl = 233;
const SYS_tgkill = 234;
const SYS_gettid = 186;
const SYS_epoll_pwait = 281;
const SYS_epoll_create1 = 291;
const SYS_getdents64 = 217;
const SYS_clock_gettime = 228;
const SYS_getrandom = 318;
const SYS_memfd_create = 319;
const SYS_statx = 332;

const PROT_READ = 1;
const PROT_WRITE = 2;
const MAP_SHARED = 1;
const MAP_PRIVATE = 2;
const MAP_FIXED = 0x10;
const MAP_ANONYMOUS = 0x20;

const EPOLLIN = 1;
const EPOLL_CTL_ADD = 1;
const EPOLL_CTL_DEL = 2;
const EPOLL_CTL_MOD = 3;

const FUTEX_WAIT = 0;
const FUTEX_WAKE = 1;

const CLONE_VM = 0x100;
const CLONE_FS = 0x200;
const CLONE_FILES = 0x400;
const CLONE_SIGHAND = 0x800;
const CLONE_THREAD = 0x10000;
const CLONE_SYSVSEM = 0x40000;

i32[2] tpf;
u8[64] tbuf;
u8[64] tbuf2;
u8[256] stxbuf;
u8[16] tsbuf;

u32 failures = 0;
u64 pt_tid = 0;
u64 pt_value = 0;
u32 futex_word = 0;
u32 futex_woken = 0;
u64 sig_flag = 0;
u64 sig_seen = 0;

fn on_sig(u64 signum) -> u64 {
    sig_seen = signum;
    sig_flag = 1;
    return(0);
}

fn sig_restorer() -> u64 {
    syscall(15, 0, 0, 0, 0, 0, 0);
    syscall(60, 127, 0, 0, 0, 0, 0);
    return(0);
}

fn puts(u8* s) -> u64 {
    u32 n = 0;
    while (s[n] != 0) { n = n + 1; }
    write(1, s, (u64)n);
    return(0);
}

fn ok(u8* what) -> u64 { puts("PASS "); puts(what); puts("\n"); return(0); }

fn bad(u8* what) -> u64 {
    puts("FAIL "); puts(what); puts("\n");
    failures = failures + 1;
    return(0);
}

fn check(u32 cond, u8* what) -> u64 {
    if (cond != 0) { return(ok(what)); }
    return(bad(what));
}

fn st32(u8* b, u64 off, u32 v) -> u64 {
    b[off] = (u8)(v & 0xFF);
    b[off + 1] = (u8)((v >> 8) & 0xFF);
    b[off + 2] = (u8)((v >> 16) & 0xFF);
    b[off + 3] = (u8)((v >> 24) & 0xFF);
    return(off + 4);
}

fn ld32(u8* b, u64 off) -> u32 {
    u32 v = (u32)b[off];
    v = v | ((u32)b[off + 1] << 8);
    v = v | ((u32)b[off + 2] << 16);
    v = v | ((u32)b[off + 3] << 24);
    return(v);
}

fn st64(u8* b, u64 off, u64 v) -> u64 {
    st32(b, off, (u32)(v & 0xFFFFFFFF));
    st32(b, off + 4, (u32)(v >> 32));
    return(off + 8);
}

fn ld64(u8* b, u64 off) -> u64 {
    u64 lo = (u64)ld32(b, off);
    u64 hi = (u64)ld32(b, off + 4);
    return(lo | (hi << 32));
}

fn map_anon(u64 len) -> u64 {
    i64 r = syscall(SYS_mmap, 0, len, (u64)(PROT_READ | PROT_WRITE), (u64)(MAP_PRIVATE | MAP_ANONYMOUS), 0xFFFFFFFFFFFFFFFF, 0);
    if (r < 0) { return(0); }
    return((u64)r);
}

fn test_mmap() -> u64 {
    u64 p = map_anon(65536);
    if (p == 0) { return(bad("mmap anon")); }
    u8* b = (u8*)p;
    b[0] = 0xAB; b[4095] = 0xCD; b[4096] = 0xEF; b[65535] = 0x12;
    check(b[0] == 0xAB && b[4095] == 0xCD && b[4096] == 0xEF && b[65535] == 0x12, "mmap anon rw");
    u64 r = (u64)syscall(SYS_mprotect, p, 65536, (u64)PROT_READ, 0, 0, 0);
    check(r == 0, "mprotect ro");
    r = (u64)syscall(SYS_mprotect, p, 65536, (u64)(PROT_READ | PROT_WRITE), 0, 0, 0);
    check(r == 0, "mprotect rw");
    r = (u64)syscall(SYS_munmap, p, 65536, 0, 0, 0, 0);
    check(r == 0, "munmap");

    u64 q = map_anon(32768);
    if (q == 0) { return(bad("mmap fixed base")); }
    syscall(SYS_munmap, q, 32768, 0, 0, 0, 0);
    i64 r2 = syscall(SYS_mmap, q, 32768, (u64)(PROT_READ | PROT_WRITE), (u64)(MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED), 0xFFFFFFFFFFFFFFFF, 0);
    check((u64)r2 == q, "mmap MAP_FIXED address");
    if ((u64)r2 == q) {
        u8* qb = (u8*)q;
        qb[0] = 0x5A; qb[32767] = 0xA5;
        check(qb[0] == 0x5A && qb[32767] == 0xA5, "mmap MAP_FIXED rw");
        syscall(SYS_munmap, q, 32768, 0, 0, 0, 0);
    }

    // file-backed mmap of an existing ELF, compare with read()
    i64 fd = syscall(SYS_open, (u64)"/modules/fdpass.bin", 0, 0, 0, 0, 0);
    if (fd >= 0) {
        i64 mp = syscall(SYS_mmap, 0, 4096, (u64)PROT_READ, (u64)MAP_PRIVATE, (u64)fd, 0);
        check(mp > 0, "mmap file");
        if (mp > 0) {
            u8* mb = (u8*)mp;
            check(mb[0] == 0x7F && mb[1] == 'E' && mb[2] == 'L' && mb[3] == 'F', "mmap file ELF magic");
            syscall(SYS_munmap, (u64)mp, 4096, 0, 0, 0, 0);
        }
        syscall(SYS_close, (u64)fd, 0, 0, 0, 0, 0);
    } else {
        bad("open for mmap");
    }
    return(0);
}

fn test_epoll() -> u64 {
    i64 ep = syscall(SYS_epoll_create1, 0, 0, 0, 0, 0, 0);
    if (ep < 0) { return(bad("epoll_create1")); }
    i32[2] pfd;
    if (syscall(SYS_pipe, (u64)pfd, 0, 0, 0, 0, 0) != 0) { return(bad("pipe")); }

    // Linux x86_64 struct epoll_event is packed: u32 events, u64 data.
    u8[32] ev;
    u8[32] out;
    st32(ev, 0, (u32)EPOLLIN);
    st64(ev, 4, (u64)pfd[0]);
    check((u32)syscall(SYS_epoll_ctl, (u64)ep, (u64)EPOLL_CTL_ADD, (u64)pfd[0], (u64)ev, 0, 0) == 0, "epoll ADD");

    write(pfd[1], "x", 1);
    i64 n = syscall(SYS_epoll_pwait, (u64)ep, (u64)out, 1, 1000, 0, 0);
    check(n == 1, "epoll_wait ready");
    if (n == 1) {
        check((ld32(out, 0) & (u32)EPOLLIN) != 0, "epoll events EPOLLIN");
        check(ld64(out, 4) == (u64)pfd[0], "epoll data");
    }
    st32(ev, 0, (u32)EPOLLIN);
    check((u32)syscall(SYS_epoll_ctl, (u64)ep, (u64)EPOLL_CTL_DEL, (u64)pfd[0], (u64)ev, 0, 0) == 0, "epoll DEL");
    n = syscall(SYS_epoll_pwait, (u64)ep, (u64)out, 1, 0, 0, 0);
    check(n == 0, "epoll_wait timeout empty");
    syscall(SYS_close, (u64)pfd[0], 0, 0, 0, 0, 0);
    syscall(SYS_close, (u64)pfd[1], 0, 0, 0, 0, 0);
    syscall(SYS_close, (u64)ep, 0, 0, 0, 0, 0);
    return(0);
}

fn futex_waiter(u64 arg) -> u64 {
    arg = arg;
    syscall(SYS_futex, (u64)futex_word*adr, (u64)FUTEX_WAIT, 0, 0, 0, 0);
    futex_woken = 1;
    syscall(SYS_exit, 0, 0, 0, 0, 0, 0);
    return(0);
}

fn test_futex() -> u64 {
    futex_word = 0;
    // value mismatch must not block
    i64 r = syscall(SYS_futex, (u64)futex_word*adr, (u64)FUTEX_WAIT, 12345, 0, 0, 0);
    check(r == 0, "futex wait mismatch");
    r = syscall(SYS_futex, (u64)futex_word*adr, (u64)FUTEX_WAKE, 1, 0, 0, 0);
    check(r == 1, "futex wake no waiters");

    // real block/wake on a shared word in a cloned thread
    u64 stack = map_anon(65536);
    if (stack == 0) { return(bad("futex stack mmap")); }
    futex_word = 0;
    futex_woken = 0;
    // The child resumes at the libc syscall wrapper's `ret` with the new
    // stack. Put the thread entry address at the top so that ret enters it.
    u64 sp = stack + 65536 - 16;
    mem_store_u64(sp, (u64)futex_waiter);
    u64 flags = (u64)(CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM);
    i64 tid = syscall(SYS_clone, flags, sp, 0, 0, 0, 0);
    if (tid < 0) { return(bad("clone thread")); }
    u64 i = 0;
    while (i < 100) { syscall(SYS_sched_yield, 0, 0, 0, 0, 0, 0); i = i + 1; }
    futex_word = 1;
    syscall(SYS_futex, (u64)futex_word*adr, (u64)FUTEX_WAKE, 1, 0, 0, 0);
    i = 0;
    while (i < 1000 && futex_woken == 0) { syscall(SYS_sched_yield, 0, 0, 0, 0, 0, 0); i = i + 1; }
    check(futex_woken == 1, "futex wake thread");
    return(0);
}

fn test_signal() -> u64 {
    u8[32] act;
    u64 i = 0;
    while (i < 32) { act[i] = 0; i = i + 1; }
    // The shell's fork wrapper may leave all signals blocked; start clean.
    u8[8] zmask;
    st64(zmask, 0, 0);
    syscall(14, 2, (u64)zmask, 0, 8, 0, 0);
    st64(act, 0, 1); // SIG_IGN
    i64 r = syscall(SYS_rt_sigaction, 10, (u64)act, 0, 8, 0, 0); // SIGUSR1
    check(r == 0, "rt_sigaction");
    i64 pid = syscall(SYS_getpid, 0, 0, 0, 0, 0, 0);
    i64 tid = syscall(SYS_gettid, 0, 0, 0, 0, 0, 0);
    r = syscall(SYS_tgkill, (u64)pid, (u64)tid, 10, 0, 0, 0);
    check(r == 0, "tgkill");
    check(1, "signal SIG_IGN survived");

    // real handler delivery + rt_sigreturn
    i = 0;
    while (i < 32) { act[i] = 0; i = i + 1; }
    st64(act, 0, (u64)on_sig);
    st64(act, 8, 0x04000000); // SA_RESTORER
    st64(act, 16, (u64)sig_restorer);
    st64(act, 24, 0);
    r = syscall(SYS_rt_sigaction, 10, (u64)act, 0, 8, 0, 0);
    check(r == 0, "rt_sigaction handler");
    sig_flag = 0;
    sig_seen = 0;
    r = syscall(SYS_tgkill, (u64)pid, (u64)tid, 10, 0, 0, 0);
    check(r == 0, "tgkill handler");
    check(sig_flag == 1, "signal handler ran");
    check(sig_seen == 10, "signal handler arg");
    return(0);
}

fn test_poll_dup() -> u64 {
    if (syscall(SYS_pipe, (u64)tpf, 0, 0, 0, 0, 0) != 0) { return(bad("pipe poll")); }
    st32(tbuf, 0, (u32)tpf[0]);
    st32(tbuf, 4, 1);
    i64 r = syscall(SYS_poll, (u64)tbuf, 1, 0, 0, 0, 0);
    check(r == 0, "poll empty timeout");
    write(tpf[1], "z", 1);
    st32(tbuf, 4, 1);
    r = syscall(SYS_poll, (u64)tbuf, 1, 1000, 0, 0, 0);
    check(r == 1 && ((ld32(tbuf, 4) >> 16) & 1) != 0, "poll readable");
    i64 nfd = syscall(SYS_dup, (u64)tpf[1], 0, 0, 0, 0, 0);
    check(nfd >= 3, "dup");
    check(write((i32)nfd, "q", 1) == 1, "dup write");
    check(read(tpf[0], tbuf2, 2) == 2, "dup data");
    i64 d2 = syscall(SYS_dup2, (u64)nfd, (u64)tpf[1], 0, 0, 0, 0);
    check(d2 == (i64)tpf[1], "dup2");
    syscall(SYS_close, (u64)nfd, 0, 0, 0, 0, 0);
    syscall(SYS_close, (u64)tpf[0], 0, 0, 0, 0, 0);
    syscall(SYS_close, (u64)tpf[1], 0, 0, 0, 0, 0);
    return(0);
}

fn test_getdents() -> u64 {
    i64 fd = syscall(SYS_open, (u64)"/", 0, 0, 0, 0, 0);
    if (fd < 0) { return(bad("open / for getdents")); }
    i64 n = syscall(SYS_getdents64, (u64)fd, (u64)tbuf, 64, 0, 0, 0);
    check(n > 0, "getdents64");
    if (n > 0) { check(ld64(tbuf, 0) != 0 && tbuf[19] != 0, "getdents entry"); }
    syscall(SYS_close, (u64)fd, 0, 0, 0, 0, 0);
    return(0);
}

fn test_statx_clock() -> u64 {
    i64 r = syscall(SYS_statx, 0xFFFFFFFFFFFFFF9C, (u64)"/", 0, 0x7FF, (u64)stxbuf, 0);
    check(r == 0, "statx");
    u32 mode = ld32(stxbuf, 28);
    check((mode & 0xF000) == 0x4000, "statx dir mode");
    r = syscall(SYS_clock_gettime, 1, (u64)tsbuf, 0, 0, 0, 0);
    check(r == 0, "clock_gettime");
    check(ld64(tsbuf, 0) > 0 || ld64(tsbuf, 8) > 0, "clock time nonzero");
    st64(tsbuf, 0, 0);
    st64(tsbuf, 8, 20000000);
    r = syscall(SYS_nanosleep, (u64)tsbuf, 0, 0, 0, 0, 0);
    check(r == 0, "nanosleep");
    return(0);
}

fn test_random_memfd() -> u64 {
    i64 r = syscall(SYS_getrandom, (u64)tbuf, 16, 0, 0, 0, 0);
    check(r == 16, "getrandom");
    i64 fd = syscall(SYS_memfd_create, (u64)"abitest", 0, 0, 0, 0, 0);
    check(fd >= 3, "memfd_create");
    if (fd >= 3) {
        check(write((i32)fd, "memfd", 5) == 5, "memfd write");
        syscall(SYS_lseek, (u64)fd, 0, 0, 0, 0, 0);
        i64 n = read((i32)fd, tbuf2, 5);
        check(n == 5 && tbuf2[0] == 'm' && tbuf2[4] == 'd', "memfd read");
        syscall(SYS_close, (u64)fd, 0, 0, 0, 0, 0);
    }
    return(0);
}

fn pt_worker(u64 arg) -> u64 {
    pt_value = arg;
    return(0);
}

fn test_pthread() -> u64 {
    pt_value = 0;
    i32 r = pthread_create((u64)pt_tid*adr, 0, (u64)pt_worker, 4242);
    check(r == 0, "pthread_create");
    if (r == 0) {
        pthread_join(pt_tid, 0);
        check(pt_value == 4242, "pthread ran");
    }
    return(0);
}

fn test_brk() -> u64 {
    i64 cur = syscall(SYS_brk, 0, 0, 0, 0, 0, 0);
    check(cur > 0, "brk query");
    i64 nb = syscall(SYS_brk, (u64)cur + 4096, 0, 0, 0, 0, 0);
    check(nb >= cur, "brk grow");
    if (nb >= cur + 4096) {
        u8* p = (u8*)(u64)cur;
        p[0] = 0x5A;
        check(p[0] == 0x5A, "brk page rw");
        syscall(SYS_brk, (u64)cur, 0, 0, 0, 0, 0);
    }
    return(0);
}

export fn main(i32 argc, u64 argv) -> i32 {
    argc = argc; argv = argv;
    puts("ABITEST begin\n");
    test_mmap();
    test_epoll();
    test_futex();
    test_poll_dup();
    test_getdents();
    test_statx_clock();
    test_random_memfd();
    test_brk();
    test_pthread();
    test_signal();
    if (failures == 0) { puts("ABITEST PASS\n"); return(0); }
    puts("ABITEST FAIL\n");
    return(1);
}
