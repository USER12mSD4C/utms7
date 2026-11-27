sc.false

// netdev registry/state in Wand.

const MAX_NETDEV = 16;
const REC_SIZE = 72; // name[32]+ptr(8)+present(4)+pad


u8[1152] netdev_state;

export fn netdev_state_ptr() -> u64 { return((u64)netdev_state); }

extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn mem_load_u64(u64 addr) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;
extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;

fn nd_rec(u64 i) -> u64 { return(netdev_state_ptr() + i * REC_SIZE); }
fn nd_present(u64 i) -> u32 { return(mem_load_u32(nd_rec(i) + 40)); }
fn set_nd_present(u64 i, u32 v) -> u64 { mem_store_u32(nd_rec(i)+40,v); return(0); }
fn nd_name_ptr(u64 i) -> u64 { return(nd_rec(i)); }
fn nd_dev_ptr(u64 i) -> u64 { return(mem_load_u64(nd_rec(i)+32)); }
fn nd_set_dev(u64 i, u64 v) -> u64 { mem_store_u64(nd_rec(i)+32,v); return(0); }

fn nd_streq(u64 a, u64 b) -> i32 {
    for (u64 i = 0; i < 32; i++) {
        u8 ca = mem_load_u8(a+i);
        u8 cb = mem_load_u8(b+i);
        if (ca != cb) { return(0); }
        if (ca == 0) { return(1); }
    }
    return(1);
}
fn nd_strcopy(u64 dst, u64 src) -> u64 {
    for (u64 i = 0; i < 31; i++) {
        u8 c = mem_load_u8(src+i);
        mem_store_u8(dst+i,c);
        if (c == 0) { return(0); }
    }
    mem_store_u8(dst+31,0);
    return(0);
}

export fn nd_register(u64 name, u64 dev) -> i32 {
    if (name == 0) { return(-1); }
    if (dev == 0) { return(-1); }
    for (u64 i = 0; i < MAX_NETDEV; i++) {
        if (nd_present(i) != 0) {
            if (nd_streq(nd_name_ptr(i), name) != 0) { nd_set_dev(i, dev); return(0); }
        }
    }
    for (u64 i = 0; i < MAX_NETDEV; i++) {
        if (nd_present(i) == 0) {
            nd_strcopy(nd_name_ptr(i), name);
            nd_set_dev(i, dev);
            set_nd_present(i, 1);
            return(0);
        }
    }
    return(-1);
}

export fn nd_unregister(u64 dev) -> i32 {
    if (dev == 0) { return(-1); }
    for (u64 i = 0; i < MAX_NETDEV; i++) {
        if (nd_present(i) != 0) {
            if (nd_dev_ptr(i) == dev) {
                set_nd_present(i, 0);
                nd_set_dev(i, 0);
                for (u64 j = 0; j < 32; j++) { mem_store_u8(nd_name_ptr(i) + j, 0); }
                return(0);
            }
        }
    }
    return(-1);
}

export fn nd_get(u64 name) -> u64 {
    if (name == 0) { return(0); }
    for (u64 i = 0; i < MAX_NETDEV; i++) {
        if (nd_present(i) != 0) { if (nd_streq(nd_name_ptr(i), name) != 0) { return(nd_dev_ptr(i)); } }
    }
    return(0);
}

export fn nd_get_by_index(u32 index) -> u64 {
    if ((u64)index >= MAX_NETDEV) { return(0); }
    if (nd_present((u64)index) == 0) { return(0); }
    return(nd_dev_ptr((u64)index));
}

export fn nd_get_name(u32 index) -> u64 {
    if ((u64)index >= MAX_NETDEV) { return(0); }
    if (nd_present((u64)index) == 0) { return(0); }
    return(nd_name_ptr((u64)index));
}

export fn nd_count() -> u32 {
    u32 c = 0;
    for (u64 i = 0; i < MAX_NETDEV; i++) { if (nd_present(i) != 0) { c = c + 1; } }
    return(c);
}
