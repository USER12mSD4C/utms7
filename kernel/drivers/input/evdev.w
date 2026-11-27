sc.false

// Evdev ring buffer logic in Wand. State owned by C shim.

const EVDEV_BUF = 256;
const EVDEV_EVENT_SIZE = 24;

extern fn evdev_buf_ptr() -> u64;
extern fn evdev_head_ptr() -> u64;
extern fn evdev_tail_ptr() -> u64;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn mem_store_u16(u64 addr, u16 val) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;
extern fn mem_store_i32(u64 addr, i32 val) -> u64;
extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;

export fn evdev_push_event(u16 type, u16 code, i32 value) -> u64 {
    u64 headp = evdev_head_ptr();
    u64 tailp = evdev_tail_ptr();
    u32 head = mem_load_u32(headp);
    u32 tail = mem_load_u32(tailp);
    u32 next = (head + 1) % EVDEV_BUF;
    if (next == tail) { return(0); }
    u64 base = evdev_buf_ptr() + (u64)head * EVDEV_EVENT_SIZE;
    mem_store_u64(base, 0);
    mem_store_u64(base + 8, 0);
    mem_store_u16(base + 16, type);
    mem_store_u16(base + 18, code);
    mem_store_i32(base + 20, value);
    mem_store_u32(headp, next);
    return(0);
}

export fn evdev_read_events(u64 out_buf, u64 size) -> i64 {
    u64 headp = evdev_head_ptr();
    u64 tailp = evdev_tail_ptr();
    u32 head = mem_load_u32(headp);
    u32 tail = mem_load_u32(tailp);
    u64 bytes = 0;
    while (bytes + EVDEV_EVENT_SIZE <= size) {
        if (tail == head) { break; }
        u64 src = evdev_buf_ptr() + (u64)tail * EVDEV_EVENT_SIZE;
        u64 dst = out_buf + bytes;
        for (u64 i = 0; i < EVDEV_EVENT_SIZE; i++) {
            mem_store_u8(dst + i, mem_load_u8(src + i));
        }
        tail = (tail + 1) % EVDEV_BUF;
        bytes = bytes + EVDEV_EVENT_SIZE;
    }
    mem_store_u32(tailp, tail);
    return((i64)bytes);
}
