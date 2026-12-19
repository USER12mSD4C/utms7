sc.false

// sendfile copy loop, implemented in Wand (no new C logic).
// Copies up to count bytes from in_vnode (starting at in_off) to out_vnode
// (starting at out_off), or to the console when out_console != 0
// (out_vnode ignored; stdout/stderr have no file vnode).  Returns the
// number of bytes written.  Mirrors the previous syscall.c loop so
// file-to-file behaviour is unchanged; console sendfile now works too.

u8 sf_buf[512];

extern fn vfs_read(u64 nd, u64 bp, u64 sz, u64 of) -> i32;
extern fn vfs_write(u64 nd, u64 bp, u64 sz, u64 of) -> i32;
extern fn print_char(u8 c) -> i32;

export fn utms_sendfile_copy(u64 in_vnode, u64 out_vnode, u8 out_console, u64 in_off, u64 out_off, u64 count) -> u64 {
    u64 off = in_off;
    u64 ooff = out_off;
    u64 left = count;
    u64 written = 0;
    while (left > 0) {
        u64 chunk = left;
        if (chunk > 512) { chunk = 512; }
        i64 r = vfs_read(in_vnode, sf_buf, chunk, off);
        if (r <= 0) { break; }
        if (out_console != 0) {
            u64 i = 0;
            while (i < (u64)r) {
                print_char(sf_buf[i]);
                i = i + 1;
                written = written + 1;
            }
            off = off + (u64)r;
            left = left - (u64)r;
        } else {
            i64 w = vfs_write(out_vnode, sf_buf, (u64)r, ooff);
            if (w <= 0) { break; }
            written = written + (u64)w;
            ooff = ooff + (u64)w;
            off = off + (u64)r;
            left = left - (u64)r;
            if ((u64)w < (u64)r) { break; }
        }
        if ((u64)r < chunk) { break; }
    }
    return written;
}