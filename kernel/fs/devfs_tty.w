sc.false

extern fn print(u64 s) -> u64;
extern fn keyboard_data_ready() -> i32;
extern fn keyboard_getc() -> u8;
extern fn sched_yield() -> u64;
extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;
extern fn devfs_register_node(u64 path, u32 type, u64 ops, u64 priv) -> u64;
extern fn inb(u16 port) -> u8;

u64[20] tty_ops;
u8[8] tty_name;
u8[8] p_tty;
u8[8] p_console;
u8[256] wbuf;

export fn tty_read(u64 n, u64 buf, u64 size, u64 off) -> i32 {
    n=n; off=off;
    if (size == 0) { return(0); }
    while (keyboard_data_ready() == 0) {
        if ((inb(0x3FD) & 1) != 0) {
            u8 sc = inb(0x3F8);
            if (sc == 13) { sc = 10; }
            mem_store_u8(buf, sc);
            return(1);
        }
        sched_yield();
    }
    u8 c = keyboard_getc();
    if (c == 0) { return(0); }
    mem_store_u8(buf, c);
    return(1);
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
    mem_store_u64(ops + 72, read);
    mem_store_u64(ops + 80, write);
    return(0);
}

export fn devfs_register_tty() -> u64 {
    sb((u64)tty_name,0,'t'); sb((u64)tty_name,1,'t'); sb((u64)tty_name,2,'y'); sb((u64)tty_name,3,0);
    sb((u64)p_tty,0,'t'); sb((u64)p_tty,1,'t'); sb((u64)p_tty,2,'y'); sb((u64)p_tty,3,0);
    sb((u64)p_console,0,'c'); sb((u64)p_console,1,'o'); sb((u64)p_console,2,'n'); sb((u64)p_console,3,'s'); sb((u64)p_console,4,'o'); sb((u64)p_console,5,'l'); sb((u64)p_console,6,'e'); sb((u64)p_console,7,0);
    init_ops((u64)tty_ops, (u64)tty_name, (u64)tty_read, (u64)tty_write);
    devfs_register_node("tty", 1, (u64)tty_ops, 0);
    devfs_register_node("console", 1, (u64)tty_ops, 0);
    return(0);
}
