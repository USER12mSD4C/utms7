sc.false

// JSONL dataset reader skeleton. Key detection and streaming are in C shim
// for simplicity and to avoid fragile string parsing in Wand MVP.

extern fn uz_puts(u8* s) -> i32;
extern fn uz_open_rd(u8* path) -> i32;
extern fn uz_close(i32 fd) -> i32;
extern fn uz_read_line(i32 fd, u8* buf, i32 max) -> i32;

struct UzDataset {
    i32 fd;
    u32 line_no;
    u32 flags;
}

fn uz_ds_open(UzDataset* ds, u8* path) -> i32 {
    i32 fd = uz_open_rd(path);
    if (fd < 0) { return(fd); }
    ds.fd = fd;
    ds.line_no = 0;
    ds.flags = 0;
    return(0);
}

fn uz_ds_close(UzDataset* ds) -> u32 {
    if (ds.fd >= 0) { uz_close(ds.fd); ds.fd = -1; }
    return(0);
}

// Returns bytes read, 0 on EOF, <0 on error. Caller parses JSON line.
fn uz_ds_next_line(UzDataset* ds, u8* buf, i32 max) -> i32 {
    if (ds.fd < 0) { return(-1); }
    i32 n = uz_read_line(ds.fd, buf, max);
    if (n > 0) { ds.line_no = ds.line_no + 1; }
    return(n);
}
