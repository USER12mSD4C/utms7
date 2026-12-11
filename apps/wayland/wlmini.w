sc.false

// Minimal Wayland wire-protocol bring-up test, pure Wand.
// Exercises: AF_UNIX socketpair, wl_display requests (get_registry, sync),
// server events (wl_callback.done, wl_display.delete_id), string encoding.

extern fn syscall(u64 num, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) -> i64;
extern fn write(i32 fd, u8* buf, u64 n) -> i64;
extern fn read(i32 fd, u8* buf, u64 n) -> i64;
extern fn close(i32 fd) -> i32;

u8[512] cbuf;
u8[512] sbuf;
i32[2] pair;

fn put_u32(u8* b, u32 off, u32 v) -> u32 {
    b[off] = (u8)(v & 0xFF);
    b[off + 1] = (u8)((v >> 8) & 0xFF);
    b[off + 2] = (u8)((v >> 16) & 0xFF);
    b[off + 3] = (u8)((v >> 24) & 0xFF);
    return(off + 4);
}

fn get_u32(u8* b, u32 off) -> u32 {
    u32 v = (u32)b[off];
    v = v | ((u32)b[off + 1] << 8);
    v = v | ((u32)b[off + 2] << 16);
    v = v | ((u32)b[off + 3] << 24);
    return(v);
}

fn hdr(u8* b, u32 obj, u32 size, u32 op) -> u32 {
    u32 off = put_u32(b, 0, obj);
    // Wayland header: u32 object; u16 opcode; u16 size (incl. header).
    off = put_u32(b, off, op | (size << 16));
    return(off);
}

fn msg_size(u8* b) -> u32 {
    return(get_u32(b, 4) >> 16);
}

fn msg_op(u8* b) -> u32 {
    return(get_u32(b, 4) & 0xFFFF);
}

fn put_string(u8* b, u32 off, u8* s) -> u32 {
    u32 n = 0;
    while (s[n] != 0) { n = n + 1; }
    u32 len = n + 1;
    off = put_u32(b, off, len);
    u32 i = 0;
    while (i < len) { b[off + i] = s[i]; i = i + 1; }
    while ((i & 3) != 0) { b[off + i] = 0; i = i + 1; }
    return(off + i);
}

fn fail(u8* what) -> i32 {
    write(1, "WLMINI FAIL: ", 13);
    u32 n = 0;
    while (what[n] != 0) { n = n + 1; }
    write(1, what, n);
    write(1, "\n", 1);
    return(1);
}

u8[4] hx;

fn dump16(u8* b) -> u32 {
    u8* d = "0123456789abcdef";
    u32 i = 0;
    while (i < 16) {
        hx[0] = d[(b[i] >> 4) & 0xF];
        hx[1] = d[b[i] & 0xF];
        hx[2] = ' ';
        hx[3] = 0;
        write(1, hx, 3);
        i = i + 1;
    }
    write(1, "\n", 1);
    return(0);
}

fn dump_pair() -> u32 {
    write(1, "pair=", 5);
    dump16((u8*)pair);
    return(0);
}

export fn main(i32 argc, u64 argv) -> i32 {
    argc = argc; argv = argv;
    i64 r = syscall(53, 1, 1, 0, (u64)pair, 0, 0);
    if (r < 0) { return(fail("socketpair")); }
    i32 a = pair[0];
    i32 b = pair[1];

    // --- client -> server: wl_display.get_registry(new_id=2) ---
    u32 off = hdr(cbuf, 1, 12, 1);
    off = put_u32(cbuf, off, 2);
    dump16(cbuf);
    if (write(a, cbuf, off) != (i64)off) { return(fail("write get_registry")); }
    i64 n = read(b, sbuf, 512);
    if (n != 12) { return(fail("read get_registry size")); }
    if (get_u32(sbuf, 0) != 1) { dump_pair(); dump16(sbuf); return(fail("obj get_registry")); }
    if (msg_op(sbuf) != 1) { return(fail("op get_registry")); }
    if (get_u32(sbuf, 8) != 2) { return(fail("new_id get_registry")); }

    // --- client -> server: wl_display.sync(new_id=3) ---
    off = hdr(cbuf, 1, 12, 0);
    off = put_u32(cbuf, off, 3);
    if (write(a, cbuf, off) != (i64)off) { return(fail("write sync")); }
    n = read(b, sbuf, 512);
    if (n != 12) { return(fail("read sync size")); }
    if (msg_op(sbuf) != 0) { return(fail("op sync")); }
    if (get_u32(sbuf, 8) != 3) { return(fail("new_id sync")); }

    // --- server -> client: wl_callback.done(serial=7) ---
    off = hdr(cbuf, 3, 12, 0);
    off = put_u32(cbuf, off, 7);
    if (write(b, cbuf, off) != (i64)off) { return(fail("write done")); }
    n = read(a, sbuf, 512);
    if (n != 12) { return(fail("read done size")); }
    if (get_u32(sbuf, 0) != 3) { return(fail("obj done")); }
    if (get_u32(sbuf, 8) != 7) { return(fail("serial done")); }

    // --- server -> client: wl_display.delete_id(3) ---
    off = hdr(cbuf, 1, 12, 1);
    off = put_u32(cbuf, off, 3);
    if (write(b, cbuf, off) != (i64)off) { return(fail("write delete_id")); }
    n = read(a, sbuf, 512);
    if (n != 12) { return(fail("read delete_id size")); }
    if (get_u32(sbuf, 0) != 1) { return(fail("obj delete_id")); }
    if (msg_op(sbuf) != 1) { return(fail("op delete_id")); }
    if (get_u32(sbuf, 8) != 3) { return(fail("arg delete_id")); }

    // --- string encoding: wl_registry.global(name=1, iface, version=1) ---
    off = hdr(cbuf, 2, 0, 0);
    off = put_u32(cbuf, off, 1);
    off = put_string(cbuf, off, "wl_compositor");
    off = put_u32(cbuf, off, 1);
    put_u32(cbuf, 4, 0 | (off << 16));
    if (write(b, cbuf, off) != (i64)off) { return(fail("write global")); }
    n = read(a, sbuf, 512);
    if (n != (i64)off) { return(fail("read global size")); }
    if (get_u32(sbuf, 0) != 2) { return(fail("obj global")); }
    if (get_u32(sbuf, 8) != 1) { return(fail("name global")); }
    u32 slen = get_u32(sbuf, 12);
    if (slen != 14) { return(fail("string len")); }
    if (sbuf[16] != 'w') { return(fail("string data")); }

    close(a);
    close(b);
    write(1, "WLMINI PASS\n", 12);
    return(0);
}
