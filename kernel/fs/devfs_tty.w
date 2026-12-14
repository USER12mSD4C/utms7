sc.false

extern fn print(u64 s) -> u64;
extern fn keyboard_data_ready() -> i32;
extern fn vt_active() -> u32;
extern fn devfs_node_private(u64 node) -> u64;
extern fn sched_signal_current(i32 sig) -> i32;
extern fn keyboard_getc() -> u8;
extern fn sched_yield() -> u64;
extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;
extern fn devfs_register_node(u64 path, u32 type, u64 ops, u64 priv) -> u64;
extern fn outb(u16 port, u8 val) -> u64;

u64[20] tty_ops;
u8[8] tty_name;
u8[8] p_tty;
u8[8] p_console;
u8[256] wbuf;
// Per-VT input stash: 6 rings of 256 bytes (offsets 0..1535), then
// head u32[6] at 1536 and tail u32[6] at 1560.
u8[2048] vt_stash;
u32 serial_in = 0;
u32 utf8_need = 0;

// Only deliver well-formed UTF-8 to the line editor. Raw scancodes or a
// noisy UART otherwise reach the shell as invalid bytes and it errors on
// every read.
fn utf8_accept(u8 c) -> i32 {
    if (utf8_need == 0) {
        if (c < 0x80) { return(1); }
        if (c >= 0xC2 && c <= 0xDF) { utf8_need = 1; return(1); }
        if (c >= 0xE0 && c <= 0xEF) { utf8_need = 2; return(1); }
        if (c >= 0xF0 && c <= 0xF4) { utf8_need = 3; return(1); }
        return(0);
    }
    if (c >= 0x80 && c <= 0xBF) { utf8_need = utf8_need - 1; return(1); }
    utf8_need = 0;
    return(0);
}

// A UART is only trusted if its scratch register holds a written pattern.
// Without this, a machine with a floating 0x3F8 port fed garbage bytes into
// the shell as invalid UTF-8.
fn serial_probe() -> u64 {
    outb(0x3FF, 0x5A);
    if (inb(0x3FF) == 0x5A) { serial_in = 1; }
    return(0);
}

// Drain as much input as is available into one read.  Returning a single
// byte per call made the 16-byte UART FIFO overflow while the shell redrew
// the line, dropping characters from typed commands.
fn vt_of(u64 node) -> u32 {
    u64 priv = devfs_node_private(node);
    if (priv > 5) { return(vt_active()); }
    return((u32)priv);
}

fn stash_push(u32 vt, u8 c) -> u64 {
    u64 base = (u64)vt_stash;
    u32 head = mem_load_u32(base + 1536 + (u64)vt * 4);
    u32 tail = mem_load_u32(base + 1560 + (u64)vt * 4);
    u32 next = (head + 1) % 256;
    if (next == tail) { return(0); }
    mem_store_u8(base + (u64)vt * 256 + (u64)head, c);
    mem_store_u32(base + 1536 + (u64)vt * 4, next);
    return(1);
}

fn stash_pop(u32 vt) -> i32 {
    u64 base = (u64)vt_stash;
    u32 head = mem_load_u32(base + 1536 + (u64)vt * 4);
    u32 tail = mem_load_u32(base + 1560 + (u64)vt * 4);
    if (head == tail) { return(0 - 1); }
    u32 c = (u32)mem_load_u8(base + (u64)vt * 256 + (u64)tail);
    mem_store_u32(base + 1560 + (u64)vt * 4, (tail + 1) % 256);
    return((i32)c);
}

fn deliver_or_stash(u32 vt, u8 c, u64 buf, u64 got) -> u64 {
    if (vt == vt_active()) {
        mem_store_u8(buf + got, c);
        return(got + 1);
    }
    stash_push(vt_active(), c);
    return(got);
}

export fn tty_read(u64 n, u64 buf, u64 size, u64 off) -> i32 {
    n=n; off=off;
    if (size == 0) { return(0); }
    u32 vt = vt_of(n);
    u64 got = 0;
    while (1) {
        if (got >= size) { return((i32)got); }
        i32 stashed = stash_pop(vt);
        if (stashed >= 0) {
            mem_store_u8(buf + got, (u8)stashed);
            got = got + 1;
            continue;
        }
        if (keyboard_data_ready() != 0) {
            u8 c = keyboard_getc();
            if (c != 0 && utf8_accept(c) != 0) {
                got = deliver_or_stash(vt, c, buf, got);
                continue;
            }
        }
        if (serial_in != 0) {
            u8 lsr = inb(0x3FD);
            if ((lsr & 1) != 0) {
                u8 sc = inb(0x3F8);
                // discard overrun/parity/framing/break garbage
                if (sc != 0 && (lsr & 0x1E) == 0) {
                    if (sc == 3) { print((u64)"^C\n"); sched_signal_current(2); continue; }
                    if (sc == 26) { print((u64)"^Z\n"); sched_signal_current(20); continue; }
                    if (utf8_accept(sc) != 0) {
                        if (sc == 13) { sc = 10; }
                        got = deliver_or_stash(vt, sc, buf, got);
                        continue;
                    }
                }
            }
        }
        if (got > 0) { return((i32)got); }
        sched_yield();
    }
}

export fn tty_write(u64 n, u64 buf, u64 size, u64 off) -> i32 {
    n=n; off=off;
    u64 left = size;
    u64 p = buf;
    while (left > 0) {
        u64 c = left;
        if (c > 255) { c = 255; }
        for (u64 i = 0; i < c; i++) { mem_store_u8((u64)wbuf + i, mem_load_u8(p + i)); }
        mem_store_u8((u64)wbuf + c, 0);
        print((u64)wbuf);
        p = p + c;
        left = left - c;
    }
    return((i32)size);
}

fn sb(u64 base, u64 i, u8 c) -> u64 { mem_store_u8(base + i, c); return(0); }

fn init_ops(u64 ops, u64 name, u64 read, u64 write) -> u64 {
    for (u64 i = 0; i < 20; i++) { mem_store_u64(ops + i*8, 0); }
    mem_store_u64(ops, name);
    mem_store_u64(ops + 80, read);
    mem_store_u64(ops + 88, write);
    return(0);
}

export fn devfs_register_tty() -> u64 {
    sb((u64)tty_name,0,'t'); sb((u64)tty_name,1,'t'); sb((u64)tty_name,2,'y'); sb((u64)tty_name,3,0);
    sb((u64)p_tty,0,'t'); sb((u64)p_tty,1,'t'); sb((u64)p_tty,2,'y'); sb((u64)p_tty,3,0);
    sb((u64)p_console,0,'c'); sb((u64)p_console,1,'o'); sb((u64)p_console,2,'n'); sb((u64)p_console,3,'s'); sb((u64)p_console,4,'o'); sb((u64)p_console,5,'l'); sb((u64)p_console,6,'e'); sb((u64)p_console,7,0);
    init_ops((u64)tty_ops, (u64)tty_name, (u64)tty_read, (u64)tty_write);
    serial_probe();
    devfs_register_node("tty", 1, (u64)tty_ops, 255);
    devfs_register_node("console", 1, (u64)tty_ops, 255);
    devfs_register_node("tty0", 1, (u64)tty_ops, 0);
    devfs_register_node("tty1", 1, (u64)tty_ops, 1);
    devfs_register_node("tty2", 1, (u64)tty_ops, 2);
    devfs_register_node("tty3", 1, (u64)tty_ops, 3);
    devfs_register_node("tty4", 1, (u64)tty_ops, 4);
    devfs_register_node("tty5", 1, (u64)tty_ops, 5);
    return(0);
}
