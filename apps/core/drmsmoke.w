sc.false
extern fn uz_puts(u8* s) -> i32;
extern fn uz_drmsmoke() -> i32;
export fn drmsmoke_run() -> i32 { return(uz_drmsmoke()); }
