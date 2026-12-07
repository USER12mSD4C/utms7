sc.false

// SCM_RIGHTS fd-passing test, pure Wand.
// Sends the read end of a pipe over an AF_UNIX socketpair, receives it in
// another process-visible fd slot, then reads pipe data through the received fd.

extern fn syscall(u64 num, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) -> i64;
extern fn write(i32 fd, u8* buf, u64 n) -> i64;
extern fn read(i32 fd, u8* buf, u64 n) -> i64;

i32[2] pair;
i32[2] pfd;
u8[128] mh;
u8[128] mh2;
u8[32] iov;
u8[64] ctl;
u8[64] ctl2;
u8[64] rbuf;
u8[64] rbuf2;

fn st64(u8* b, u64 off, u64 v) -> u64 {
    b[off] = (u8)(v & 0xFF);
    b[off + 1] = (u8)((v >> 8) & 0xFF);
    b[off + 2] = (u8)((v >> 16) & 0xFF);
    b[off + 3] = (u8)((v >> 24) & 0xFF);
    b[off + 4] = (u8)((v >> 32) & 0xFF);
    b[off + 5] = (u8)((v >> 40) & 0xFF);
    b[off + 6] = (u8)((v >> 48) & 0xFF);
    b[off + 7] = (u8)((v >> 56) & 0xFF);
    return(off + 8);
}

fn st32(u8* b, u64 off, u32 v) -> u64 {
    b[off] = (u8)(v & 0xFF);
    b[off + 1] = (u8)((v >> 8) & 0xFF);
    b[off + 2] = (u8)((v >> 16) & 0xFF);
    b[off + 3] = (u8)((v >> 24) & 0xFF);
    return(off + 4);
}

fn ld64(u8* b, u64 off) -> u64 {
    u64 v = (u64)b[off];
    v = v | ((u64)b[off + 1] << 8);
    v = v | ((u64)b[off + 2] << 16);
    v = v | ((u64)b[off + 3] << 24);
    v = v | ((u64)b[off + 4] << 32);
    v = v | ((u64)b[off + 5] << 40);
    v = v | ((u64)b[off + 6] << 48);
    v = v | ((u64)b[off + 7] << 56);
    return(v);
}

fn ld32(u8* b, u64 off) -> u32 {
    u32 v = (u32)b[off];
    v = v | ((u32)b[off + 1] << 8);
    v = v | ((u32)b[off + 2] << 16);
    v = v | ((u32)b[off + 3] << 24);
    return(v);
}

fn fail(u8* what) -> i32 {
    write(1, "FDPASS FAIL: ", 13);
    u32 n = 0;
    while (what[n] != 0) { n = n + 1; }
    write(1, what, n);
    write(1, "\n", 1);
    return(1);
}

fn fill_msghdr(u8* m, u8* iovp, u8* ctlp, u64 ctl_len) -> u64 {
    st64(m, 0, 0);
    st32(m, 8, 0);
    st64(m, 16, (u64)iovp);
    st64(m, 24, 1);
    st64(m, 32, (u64)ctlp);
    st64(m, 40, ctl_len);
    st32(m, 48, 0);
    return(0);
}

export fn main(i32 argc, u64 argv) -> i32 {
    argc = argc; argv = argv;

    if (syscall(53, 1, 1, 0, (u64)pair, 0, 0) < 0) { return(fail("socketpair")); }
    if (syscall(22, (u64)pfd, 0, 0, 0, 0, 0) < 0) { return(fail("pipe")); }

    // sendmsg: 5 data bytes + SCM_RIGHTS with the pipe read end
    st64(iov, 0, (u64)"hello");
    st64(iov, 8, 5);
    st64(ctl, 0, 20);          // cmsg_len = sizeof(cmsghdr) + 4
    st32(ctl, 8, 1);           // SOL_SOCKET
    st32(ctl, 12, 1);          // SCM_RIGHTS
    st32(ctl, 16, (u32)pfd[0]);
    fill_msghdr(mh, iov, ctl, 20);
    i64 r = syscall(46, (u64)pair[0], (u64)mh, 0, 0, 0, 0);
    if (r != 5) { return(fail("sendmsg")); }

    // recvmsg: receive data and the passed fd
    st64(iov, 0, (u64)rbuf);
    st64(iov, 8, 5);
    fill_msghdr(mh2, iov, ctl2, 64);
    r = syscall(47, (u64)pair[1], (u64)mh2, 0, 0, 0, 0);
    if (r != 5) { return(fail("recvmsg")); }
    if (ld64(ctl2, 0) != 20) { return(fail("cmsg len")); }
    if (ld32(ctl2, 8) != 1 || ld32(ctl2, 12) != 1) { return(fail("cmsg level/type")); }
    i32 nfd = (i32)ld32(ctl2, 16);
    if (nfd < 3) { return(fail("received fd")); }
    if (rbuf[0] != 'h' || rbuf[4] != 'o') { return(fail("data")); }

    // use the received fd: write through the original pipe end, read via nfd
    if (write(pfd[1], "FDPASS", 6) != 6) { return(fail("pipe write")); }
    if (read(nfd, rbuf2, 6) != 6) { return(fail("read via passed fd")); }
    if (rbuf2[0] != 'F' || rbuf2[5] != 'S') { return(fail("passed fd data")); }

    write(1, "FDPASS PASS\n", 12);
    return(0);
}
