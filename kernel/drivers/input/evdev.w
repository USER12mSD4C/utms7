sc.false

// Evdev input event ring in Wand.  The previous C shim only held the
// buffer and a vfs ops table; both live here now, following the same
// runtime-built-ops pattern as devfs_tty.w.

const EVDEV_BUF = 256;
const EVDEV_EVENT_SIZE = 24;

extern fn devfs_register_node(u64 path, u32 type, u64 ops, u64 priv) -> u64;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn mem_store_u16(u64 addr, u16 val) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;
extern fn mem_store_i32(u64 addr, i32 val) -> u64;
extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;

u8[6144] ev_ring;
u32 ev_head;
u32 ev_tail;
u64 ev_seq;
u64[20] ev_ops;
u8[8] ev_name;

fn sb(u64 base, u64 i, u8 c) -> u64 { mem_store_u8(base + i, c); return(0); }

fn init_ops(u64 ops, u64 name, u64 read, u64 write) -> u64 {
    for (u64 i = 0; i < 20; i++) { mem_store_u64(ops + i*8, 0); }
    mem_store_u64(ops, name);
    mem_store_u64(ops + 80, read);
    mem_store_u64(ops + 88, write);
    return(0);
}

export fn evdev_push_event(u16 type, u16 code, i32 value) -> u64 {
    u32 head = ev_head;
    u64 base = (u64)ev_ring + (u64)head * EVDEV_EVENT_SIZE;
    mem_store_u64(base, 0);
    mem_store_u64(base + 8, 0);
    mem_store_u16(base + 16, type);
    mem_store_u16(base + 18, code);
    mem_store_i32(base + 20, value);
    ev_head = (head + 1) % EVDEV_BUF;
    ev_tail = ev_head;
    ev_seq = ev_seq + 1;
    return(0);
}

// Per-fd cursor: `off` is the fd's byte position (sys_read advances it by
// the returned byte count), so cursor = off / 24 is this reader's absolute
// event index. Multiple concurrent readers (xinputd for Xorg, wlcomp for
// Wayland) each see the full stream instead of stealing each other's
// events from one shared tail.
fn evdev_read_events(u64 out_buf, u64 size, u64 off) -> i64 {
    u64 cursor = off / EVDEV_EVENT_SIZE;
    u64 avail = 0;
    if (ev_seq > cursor) { avail = ev_seq - cursor; }
    if (avail > EVDEV_BUF - 1) {
        // reader lagged behind the ring: skip the overwritten prefix
        cursor = ev_seq - (EVDEV_BUF - 1);
        avail = EVDEV_BUF - 1;
    }
    u64 want = size / EVDEV_EVENT_SIZE;
    if (avail > want) { avail = want; }
    u64 bytes = 0;
    u64 i = 0;
    while (i < avail) {
        u64 slot = (cursor + i) % EVDEV_BUF;
        u64 src = (u64)ev_ring + slot * EVDEV_EVENT_SIZE;
        u64 dst = out_buf + bytes;
        for (u64 k = 0; k < EVDEV_EVENT_SIZE; k++) {
            mem_store_u8(dst + k, mem_load_u8(src + k));
        }
        bytes = bytes + EVDEV_EVENT_SIZE;
        i = i + 1;
    }
    return((i64)bytes);
}

export fn evdev_read_op(u64 n, u64 buf, u64 size, u64 off) -> i32 {
    n = n;
    return((i32)evdev_read_events(buf, size, off));
}

export fn evdev_write_op(u64 n, u64 buf, u64 size, u64 off) -> i32 {
    n = n; buf = buf; size = size; off = off;
    return(-1);
}

export fn evdev_init() -> i32 {
    sb((u64)ev_name,0,'e'); sb((u64)ev_name,1,'v'); sb((u64)ev_name,2,'d');
    sb((u64)ev_name,3,'e'); sb((u64)ev_name,4,'v'); sb((u64)ev_name,5,0);
    init_ops((u64)ev_ops, (u64)ev_name, (u64)evdev_read_op, (u64)evdev_write_op);
    devfs_register_node("input/event0", 1, (u64)ev_ops, 0);
    return(0);
}
