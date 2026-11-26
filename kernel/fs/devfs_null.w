sc.false

extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;
extern fn memset(u64 dst, i32 c, u64 n) -> u64;
extern fn devfs_register_node(u64 path, u32 type, u64 ops, u64 priv) -> u64;

u32 rng_state;
u64[20] null_ops;
u64[20] zero_ops;
u64[20] urandom_ops;
u8[8] null_name;
u8[8] zero_name;
u8[8] urandom_name;
u8[8] p_null;
u8[8] p_zero;
u8[8] p_urandom;
u8[8] p_random;

export fn dev_null_read(u64 n, u64 buf, u64 size, u64 off) -> i32 { n=n; buf=buf; size=size; off=off; return(0); }
export fn dev_null_write(u64 n, u64 buf, u64 size, u64 off) -> i32 { n=n; buf=buf; off=off; return((i32)size); }
export fn dev_zero_read(u64 n, u64 buf, u64 size, u64 off) -> i32 { n=n; off=off; memset(buf, 0, size); return((i32)size); }
export fn dev_zero_write(u64 n, u64 buf, u64 size, u64 off) -> i32 { n=n; buf=buf; off=off; return((i32)size); }
export fn dev_urandom_read(u64 n, u64 buf, u64 size, u64 off) -> i32 {
    n=n; off=off;
    if (rng_state == 0) { rng_state = 2463534242; }
    for (u64 i = 0; i < size; i++) {
        u32 s = rng_state;
        s = s ^ (s << 13);
        s = s ^ (s >> 17);
        s = s ^ (s << 5);
        rng_state = s;
        mem_store_u8(buf + i, (u8)s);
    }
    return((i32)size);
}
export fn dev_urandom_write(u64 n, u64 buf, u64 size, u64 off) -> i32 { n=n; buf=buf; off=off; return((i32)size); }

fn sb(u64 base, u64 i, u8 c) -> u64 { mem_store_u8(base + i, c); return(0); }

fn init_ops(u64 ops, u64 name, u64 read, u64 write) -> u64 {
    for (u64 i = 0; i < 20; i++) { mem_store_u64(ops + i*8, 0); }
    mem_store_u64(ops, name);
    mem_store_u64(ops + 72, read);
    mem_store_u64(ops + 80, write);
    return(0);
}

export fn devfs_register_basic_devices() -> u64 {
    sb((u64)null_name,0,'n'); sb((u64)null_name,1,'u'); sb((u64)null_name,2,'l'); sb((u64)null_name,3,'l'); sb((u64)null_name,4,0);
    sb((u64)zero_name,0,'z'); sb((u64)zero_name,1,'e'); sb((u64)zero_name,2,'r'); sb((u64)zero_name,3,'o'); sb((u64)zero_name,4,0);
    sb((u64)urandom_name,0,'u'); sb((u64)urandom_name,1,'r'); sb((u64)urandom_name,2,'a'); sb((u64)urandom_name,3,'n'); sb((u64)urandom_name,4,'d'); sb((u64)urandom_name,5,'o'); sb((u64)urandom_name,6,'m'); sb((u64)urandom_name,7,0);
    sb((u64)p_null,0,'n'); sb((u64)p_null,1,'u'); sb((u64)p_null,2,'l'); sb((u64)p_null,3,'l'); sb((u64)p_null,4,0);
    sb((u64)p_zero,0,'z'); sb((u64)p_zero,1,'e'); sb((u64)p_zero,2,'r'); sb((u64)p_zero,3,'o'); sb((u64)p_zero,4,0);
    sb((u64)p_urandom,0,'u'); sb((u64)p_urandom,1,'r'); sb((u64)p_urandom,2,'a'); sb((u64)p_urandom,3,'n'); sb((u64)p_urandom,4,'d'); sb((u64)p_urandom,5,'o'); sb((u64)p_urandom,6,'m'); sb((u64)p_urandom,7,0);
    sb((u64)p_random,0,'r'); sb((u64)p_random,1,'a'); sb((u64)p_random,2,'n'); sb((u64)p_random,3,'d'); sb((u64)p_random,4,'o'); sb((u64)p_random,5,'m'); sb((u64)p_random,6,0);

    init_ops((u64)null_ops, (u64)null_name, (u64)dev_null_read, (u64)dev_null_write);
    init_ops((u64)zero_ops, (u64)zero_name, (u64)dev_zero_read, (u64)dev_zero_write);
    init_ops((u64)urandom_ops, (u64)urandom_name, (u64)dev_urandom_read, (u64)dev_urandom_write);

    devfs_register_node((u64)p_null, 1, (u64)null_ops, 0);
    devfs_register_node((u64)p_zero, 1, (u64)zero_ops, 0);
    devfs_register_node((u64)p_urandom, 1, (u64)urandom_ops, 0);
    devfs_register_node((u64)p_random, 1, (u64)urandom_ops, 0);
    return(0);
}
