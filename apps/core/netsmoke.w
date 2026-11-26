sc.false
extern fn uz_puts(u8* s) -> i32;
extern fn uz_netsmoke() -> i32;
export fn netsmoke_run() -> i32 { return(uz_netsmoke()); }
