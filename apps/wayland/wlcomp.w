sc.false

// wlcomp - minimal Wayland compositor core, pure Wand.
//
// Speaks the Wayland wire protocol on /tmp/wayland-0:
//   wl_display: sync, get_registry
//   wl_registry: global events, bind
//   wl_compositor/wl_shm/wl_seat/wl_output/xdg_wm_base: bind + basic requests
//   wl_shm_pool/wl_buffer: buffer creation over SCM_RIGHTS
//   wl_surface: attach/damage/frame/commit
// On surface commit the attached wl_shm buffer is blitted to /dev/fb0
// (row-copy, assumed 1024x768x32 at offset 0, clipped). If /dev/fb0 cannot
// be opened/mapped the compositor still runs protocol-only.

extern fn syscall(u64 num, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) -> i64;
extern fn write(i32 fd, u8* buf, u64 n) -> i64;
extern fn read(i32 fd, u8* buf, u64 n) -> i64;
extern fn close(i32 fd) -> i32;

const SOCKET = 41;
const ACCEPT = 43;
const RECVMSG = 47;
const BIND = 49;
const LISTEN = 50;
const UNLINK = 87;

const AF_UNIX = 1;
const SOCK_STREAM = 1;

// interface codes
const IF_DISPLAY = 1;
const IF_REGISTRY = 2;
const IF_CALLBACK = 3;
const IF_COMPOSITOR = 4;
const IF_SURFACE = 5;
const IF_SHM = 6;
const IF_POOL = 7;
const IF_BUFFER = 8;
const IF_SEAT = 9;
const IF_OUTPUT = 10;
const IF_XDG_WM = 11;
const IF_XDG_SURF = 12;
const IF_REGION = 13;
const IF_POINTER = 14;
const IF_KEYBOARD = 15;
const IF_XDG_TOPLEVEL = 16;
const IF_TOUCH = 17;
const IF_XDG_POS = 18;
const IF_XDG_POPUP = 19;
const IF_DMABUF = 20;
const IF_PARAMS = 21;
const IF_FEEDBACK = 22;

i32 sfd = -1;
i32 cfd = -1;
u32 serial = 1;

u8[8192] rx;
u32 rx_len = 0;
u8[4096] tmp;
u8[8192] txb;
u8[256] mh;
u8[64] iov;
u8[64] ctl;
u32 last_fd = 0;

// object table
u32[64] o_id;
u32[64] o_if;
u32 o_n = 0;

// advertised globals
u32[8] g_name;
u32[8] g_if;
u32[8] g_ver;
u32 g_n = 0;

// rendering state: shm pools, buffers, surfaces (small fixed tables)
const RTN = 16;
u32[16] pool_id;
u64[16] pool_base;
u32[16] pool_fd;
u32[16] pool_sz;
u32 pool_n = 0;
u32[16] buf_id;
u32[16] buf_pool;   // index into pool table
u32[16] buf_off;
u32[16] buf_w;
u32[16] buf_h;
u32[16] buf_stride;
u32 buf_n = 0;
// dmabuf params table (zwp_linux_dmabuf_params_v1 under construction)
u32[8] par_id;
u32[8] par_fd;
u32[8] par_stride;
u32[8] par_off;
u32 par_n = 0;

u32[16] surf_id;
u32[16] surf_buf;   // attached buffer object id, 0 = none
i32[16] surf_x;
i32[16] surf_y;
u32[16] surf_pend;   // buffer attached since last commit, awaiting release
u32 surf_n = 0;

// input state (evdev -> wl_pointer/wl_keyboard)
i32 evfd = -1;
u32 ptr_obj = 0;
u32 kbd_obj = 0;
u32 ptr_ver = 0;
u32 ptr_focus = 0;
u32 kbd_focus = 0;
i32 cur_x = 512;
i32 cur_y = 384;
i32 acc_dx = 0;
i32 acc_dy = 0;
u8[512] key_down;
u8[3] btn_downl;
u8[768] evbuf;
u8[16] pfds;

// deferred wl_surface.frame callbacks: fired on next commit of the surface
u32[32] frame_cb;
u32[32] frame_surf;
u32 frame_n = 0;

// versions chosen by the client at wl_registry.bind time, per object id
u32[16] bound_id;
u32[16] bound_ver;
u32 bound_n = 0;

u8[16] tsbuf;

u64 fb_ptr = 0;
u32 fb_w = 1024;
u32 fb_h = 768;
u32 fb_stride = 4096;

fn st16(u8* b, u32 off, u16 v) -> u32 {
    b[off] = (u8)(v & 0xFF);
    b[off + 1] = (u8)((v >> 8) & 0xFF);
    return(off + 2);
}

fn st64(u8* b, u32 off, u64 v) -> u32 {
    u32 i = 0;
    while (i < 8) { b[off + i] = (u8)((v >> (i * 8)) & 0xFF); i = i + 1; }
    return(off + 8);
}

fn ld32(u8* b, u32 off) -> u32 {
    u32 v = (u32)b[off];
    v = v | ((u32)b[off + 1] << 8);
    v = v | ((u32)b[off + 2] << 16);
    v = v | ((u32)b[off + 3] << 24);
    return(v);
}

fn put_u32(u8* b, u32 off, u32 v) -> u32 {
    b[off] = (u8)(v & 0xFF);
    b[off + 1] = (u8)((v >> 8) & 0xFF);
    b[off + 2] = (u8)((v >> 16) & 0xFF);
    b[off + 3] = (u8)((v >> 24) & 0xFF);
    return(off + 4);
}

fn put_string(u8* b, u32 off, u8* s) -> u32 {
    u32 n = 0;
    while (s[n] != 0) { n = n + 1; }
    u32 len = n + 1;
    off = put_u32(b, off, len);
    u32 i = 0;
    while (i < len) { b[off + i] = s[i]; i = i + 1; }
    while ((i & 3) != 0) { b[off + i] = 0; i = i + 1; }
    return(off + i);
}

fn msg_start(u8* b, u32 obj) -> u32 {
    u32 off = put_u32(b, 0, obj);
    off = put_u32(b, off, 0);
    return(off);
}

fn msg_finish(u8* b, u32 off, u32 op) -> u32 {
    // Wayland header: u32 object; u16 opcode; u16 size (incl. header).
    put_u32(b, 4, op | (off << 16));
    return(off);
}

fn loghex(u8* m, u32 v) -> u32 {
    u32 l = 0;
    while (m[l] != 0) { l = l + 1; }
    write(1, m, l);
    u8[8] h;
    u32 i = 0;
    while (i < 8) {
        u32 nib = (v >> ((7 - i) * 4)) & 0xF;
        if (nib < 10) { h[i] = (u8)('0' + nib); } else { h[i] = (u8)('a' + nib - 10); }
        i = i + 1;
    }
    write(1, h, 8);
    write(1, "\n", 1);
    return(0);
}

fn send_msg(u32 len) -> u32 {
    if (cfd < 0) { return(0); }
    u32 sent = 0;
    while (sent < len) {
        i64 r = write(cfd, (u8*)((u64)txb + (u64)sent), (u64)(len - sent));
        if (r <= 0) { break; }
        sent = sent + (u32)r;
    }
    return(sent);
}

fn send_event(u32 obj, u32 op, u32 len) -> u32 {
    obj = obj;
    msg_finish(txb, len, op);
    return(send_msg(len));
}

fn add_obj(u32 id, u32 ifc) -> u32 {
    u32 i = 0;
    while (i < o_n) {
        if (o_id[i] == id) { o_if[i] = ifc; return(0); }
        i = i + 1;
    }
    if (o_n < 64) { o_id[o_n] = id; o_if[o_n] = ifc; o_n = o_n + 1; }
    return(0);
}

fn lookup(u32 id) -> u32 {
    u32 i = 0;
    while (i < o_n) {
        if (o_id[i] == id) { return(o_if[i]); }
        i = i + 1;
    }
    return(0);
}

fn del_obj(u32 id) -> u32 {
    u32 i = 0;
    while (i < o_n) {
        if (o_id[i] == id) {
            u32 j = i;
            while (j + 1 < o_n) { o_id[j] = o_id[j + 1]; o_if[j] = o_if[j + 1]; j = j + 1; }
            o_n = o_n - 1;
            return(0);
        }
        i = i + 1;
    }
    return(0);
}

fn global_iface(u32 name) -> u32 {
    u32 i = 0;
    while (i < g_n) {
        if (g_name[i] == name) { return(g_if[i]); }
        i = i + 1;
    }
    return(0);
}

fn add_global(u32 name, u32 ifc, u32 ver) -> u32 {
    g_name[g_n] = name; g_if[g_n] = ifc; g_ver[g_n] = ver; g_n = g_n + 1;
    return(0);
}

fn send_globals(u32 reg) -> u32 {
    u32 i = 0;
    while (i < g_n) {
        u32 off = msg_start(txb, reg);
        off = put_u32(txb, off, g_name[i]);
        if (g_if[i] == IF_COMPOSITOR) { off = put_string(txb, off, "wl_compositor"); }
        else if (g_if[i] == IF_SHM) { off = put_string(txb, off, "wl_shm"); }
        else if (g_if[i] == IF_SEAT) { off = put_string(txb, off, "wl_seat"); }
        else if (g_if[i] == IF_OUTPUT) { off = put_string(txb, off, "wl_output"); }
        else if (g_if[i] == IF_XDG_WM) { off = put_string(txb, off, "xdg_wm_base"); }
        else if (g_if[i] == IF_DMABUF) { off = put_string(txb, off, "zwp_linux_dmabuf_v1"); }
        else { off = put_string(txb, off, "wl_unknown"); }
        off = put_u32(txb, off, g_ver[i]);
        send_event(reg, 0, off);
        i = i + 1;
    }
    return(0);
}

fn send_delete_id(u32 id) -> u32 {
    u32 off = msg_start(txb, 1);
    off = put_u32(txb, off, id);
    return(send_event(1, 1, off));
}

fn send_callback_done(u32 id) -> u32 {
    u32 off = msg_start(txb, id);
    off = put_u32(txb, off, serial);
    serial = serial + 1;
    return(send_event(id, 0, off));
}

fn send_frame_done(u32 id) -> u32 {
    // wl_callback.done for a frame carries a millisecond timestamp.
    u32 data = serial;
    serial = serial + 1;
    i64 r = syscall(228, 1, (u64)tsbuf, 0, 0, 0, 0); // clock_gettime(MONOTONIC)
    if (r == 0) {
        data = ld32(tsbuf, 0) * 1000 + ld32(tsbuf, 8) / 1000000;
    }
    u32 off = msg_start(txb, id);
    off = put_u32(txb, off, data);
    return(send_event(id, 0, off));
}

fn send_buffer_release(u32 bid) -> u32 {
    if (bid == 0) { return(0); }
    if (lookup(bid) != IF_BUFFER) { return(0); }
    u32 off = msg_start(txb, bid);
    return(send_event(bid, 0, off)); // wl_buffer.release: no args
}

fn set_bound_ver(u32 id, u32 ver) -> u32 {
    u32 i = 0;
    while (i < bound_n) {
        if (bound_id[i] == id) { bound_ver[i] = ver; return(0); }
        i = i + 1;
    }
    if (bound_n < 16) { bound_id[bound_n] = id; bound_ver[bound_n] = ver; bound_n = bound_n + 1; }
    return(0);
}

fn bound_ver_of(u32 id) -> u32 {
    u32 i = 0;
    while (i < bound_n) {
        if (bound_id[i] == id) { return(bound_ver[i]); }
        i = i + 1;
    }
    return(0);
}

// Fire (send_it=1) or drop (send_it=0) queued frame callbacks for surface
// sid, or for all surfaces when sid=0. Callbacks are removed either way.
fn serve_frames(u32 sid, u32 send_it) -> u32 {
    u32 i = 0;
    while (i < frame_n) {
        if (sid == 0 || frame_surf[i] == sid) {
            u32 cb = frame_cb[i];
            u32 j = i;
            while (j + 1 < frame_n) { frame_cb[j] = frame_cb[j + 1]; frame_surf[j] = frame_surf[j + 1]; j = j + 1; }
            frame_n = frame_n - 1;
            if (send_it != 0) { send_frame_done(cb); send_delete_id(cb); }
            del_obj(cb);
        } else {
            i = i + 1;
        }
    }
    return(0);
}

fn queue_frame(u32 sid, u32 cb) -> u32 {
    if (frame_n >= 32) {
        // queue full: fall back to firing now rather than losing the callback
        send_frame_done(cb);
        send_delete_id(cb);
        del_obj(cb);
        return(0);
    }
    frame_cb[frame_n] = cb;
    frame_surf[frame_n] = sid;
    frame_n = frame_n + 1;
    return(0);
}

fn send_xdg_surface_configure(u32 xsurf) -> u32 {
    u32 off = msg_start(txb, xsurf);
    off = put_u32(txb, off, serial);
    serial = serial + 1;
    return(send_event(xsurf, 0, off));
}

fn send_toplevel_configure(u32 top) -> u32 {
    // width=0 height=0 (client chooses), empty states array
    u32 off = msg_start(txb, top);
    off = put_u32(txb, off, 0);
    off = put_u32(txb, off, 0);
    off = put_u32(txb, off, 0);
    return(send_event(top, 0, off));
}

fn send_dmabuf_formats(u32 dmabuf) -> u32 {
    // zwp_linux_dmabuf_v1.format events: XR24 then AR24 (v3: no done)
    u32 off = msg_start(txb, dmabuf);
    off = put_u32(txb, off, 0x34325258);
    send_event(dmabuf, 0, off);
    off = msg_start(txb, dmabuf);
    off = put_u32(txb, off, 0x34325241);
    send_event(dmabuf, 0, off);
    return(0);
}

// Send the current txb in txb[0..len] with one fd attached (SCM_RIGHTS),
// mirroring the keymap send path. The caller keeps ownership of fd.
fn send_event_fd(u32 obj, u32 op, u32 len, i32 fd) -> u32 {
    obj = obj;
    msg_finish(txb, len, op);
    st64(iov, 0, (u64)txb);
    st64(iov, 8, (u64)len);
    st64(mh, 0, 0);
    st64(mh, 8, 0);
    st64(mh, 16, (u64)iov);
    st64(mh, 24, 1);
    st64(mh, 32, (u64)ctl);
    st64(mh, 40, 64);
    st64(mh, 48, 0);
    st64(ctl, 0, 20);
    put_u32(ctl, 8, 1);
    put_u32(ctl, 12, 1);
    put_u32(ctl, 16, (u32)fd);
    i64 r = syscall(46, (u64)cfd, (u64)mh, 0, 0, 0, 0);
    loghex("feedback sendmsg r=", (u32)r);
    return(0);
}

// zwp_linux_dmabuf_feedback_v1 sequence (v4): format_table (2 entries:
// XR24/AR24 at DRM_FORMAT_MOD_INVALID), main_device + one tranche for
// our render node (dev_t 226:128, encoded like makedev), then done.
// Mesa's wayland EGL opens its DRM fd from main_device; without this it
// cannot create a dri2 screen.
fn send_dmabuf_feedback(u32 fb) -> u32 {
    u32 devt_lo = ((226 << 8) | 128) & 0xFFFFFFFF;
    u8[32] tbl;
    u32 o = 0;
    // Table entry (16B): format u32, pad u32, modifier u64.
    o = put_u32(tbl, o, 0x34325258);        // XR24
    o = put_u32(tbl, o, 0);
    o = put_u32(tbl, o, 0xFFFFFFFF);        // modifier lo
    o = put_u32(tbl, o, 0x00FFFFFF);        // modifier hi (INVALID)
    o = put_u32(tbl, o, 0x34325241);        // AR24
    o = put_u32(tbl, o, 0);
    o = put_u32(tbl, o, 0xFFFFFFFF);
    o = put_u32(tbl, o, 0x00FFFFFF);
    i32 mfd = (i32)syscall(319, (u64)"wlcomp-fmt", 0, 0, 0, 0, 0);
    loghex("feedback memfd=", (u32)mfd);
    if (mfd >= 0) {
        write(mfd, tbl, 32);
        u32 off = msg_start(txb, fb);
        off = put_u32(txb, off, 32);        // format_table(fd, size)
        send_event_fd(fb, 1, off, mfd);
        close(mfd);
    }
    // main_device(op2, array dev_t)
    u32 off = msg_start(txb, fb);
    off = put_u32(txb, off, 8);
    off = put_u32(txb, off, devt_lo);
    off = put_u32(txb, off, 0);
    send_event(fb, 2, off);
    // tranche_target_device(op4, array dev_t)
    off = msg_start(txb, fb);
    off = put_u32(txb, off, 8);
    off = put_u32(txb, off, devt_lo);
    off = put_u32(txb, off, 0);
    send_event(fb, 4, off);
    // tranche_flags(op6, scanout|sampling)
    off = msg_start(txb, fb);
    off = put_u32(txb, off, 3);
    send_event(fb, 6, off);
    // tranche_formats(op5, array u16 indices 0,1)
    off = msg_start(txb, fb);
    off = put_u32(txb, off, 4);
    off = put_u32(txb, off, 1);             // u16 0 | u16 1 << 16
    send_event(fb, 5, off);
    // tranche_done(op3), done(op0)
    off = msg_start(txb, fb);
    send_event(fb, 3, off);
    off = msg_start(txb, fb);
    send_event(fb, 0, off);
    loghex("feedback sent=", fb);
    return(0);
}

fn send_shm_formats(u32 shm) -> u32 {
    // wl_shm.format: ARGB8888 then XRGB8888
    u32 off = msg_start(txb, shm);
    off = put_u32(txb, off, 0);
    send_event(shm, 0, off);
    off = msg_start(txb, shm);
    off = put_u32(txb, off, 1);
    send_event(shm, 0, off);
    return(0);
}

fn send_seat_caps(u32 seat) -> u32 {
    if (bound_ver_of(seat) >= 2) {
        // wl_seat.name (since v2) must precede capabilities
        u32 off = msg_start(txb, seat);
        off = put_string(txb, off, "seat0");
        send_event(seat, 1, off);
    }
    u32 off = msg_start(txb, seat);
    off = put_u32(txb, off, 3); // pointer + keyboard
    return(send_event(seat, 0, off));
}

fn send_output_info(u32 out) -> u32 {
    // geometry: x,y,phys_w,phys_h,subpixel,make,model,transform
    u32 off = msg_start(txb, out);
    off = put_u32(txb, off, 0);
    off = put_u32(txb, off, 0);
    off = put_u32(txb, off, 300);
    off = put_u32(txb, off, 200);
    off = put_u32(txb, off, 0);
    off = put_string(txb, off, "UTMS7");
    off = put_string(txb, off, "virtual");
    off = put_u32(txb, off, 0);
    send_event(out, 0, off);
    // mode: flags,width,height,refresh
    off = msg_start(txb, out);
    off = put_u32(txb, off, 3);
    off = put_u32(txb, off, 1024);
    off = put_u32(txb, off, 768);
    off = put_u32(txb, off, 60000);
    send_event(out, 1, off);
    if (bound_ver_of(out) >= 2) {
        // wl_output.scale (since v2): factor 1
        off = msg_start(txb, out);
        off = put_u32(txb, off, 1);
        send_event(out, 3, off);
        // done (since v2)
        off = msg_start(txb, out);
        send_event(out, 2, off);
    }
    return(0);
}

// table finders return index+1 (0 = not found)
fn find_pool(u32 id) -> u32 {
    u32 i = 0;
    while (i < pool_n) {
        if (pool_id[i] == id) { return(i + 1); }
        i = i + 1;
    }
    return(0);
}

fn find_buf(u32 id) -> u32 {
    u32 i = 0;
    while (i < buf_n) {
        if (buf_id[i] == id) { return(i + 1); }
        i = i + 1;
    }
    return(0);
}

fn find_surf(u32 id) -> u32 {
    u32 i = 0;
    while (i < surf_n) {
        if (surf_id[i] == id) { return(i + 1); }
        i = i + 1;
    }
    return(0);
}

fn remove_pool_at(u32 pi) -> u32 {
    if (pool_base[pi] != 0 && pool_sz[pi] != 0) {
        syscall(11, pool_base[pi], (u64)pool_sz[pi], 0, 0, 0, 0); // munmap
    }
    if (pool_fd[pi] != 0) { close((i32)pool_fd[pi]); }
    u32 j = pi;
    while (j + 1 < pool_n) {
        pool_id[j] = pool_id[j + 1];
        pool_base[j] = pool_base[j + 1];
        pool_fd[j] = pool_fd[j + 1];
        pool_sz[j] = pool_sz[j + 1];
        j = j + 1;
    }
    pool_n = pool_n - 1;
    // buffers index pools by slot: fix up slots above the removed one
    u32 b = 0;
    while (b < buf_n) {
        if (buf_pool[b] > pi) { buf_pool[b] = buf_pool[b] - 1; }
        b = b + 1;
    }
    return(0);
}

fn remove_buf_at(u32 bi) -> u32 {
    u32 bid = buf_id[bi];
    u32 j = bi;
    while (j + 1 < buf_n) {
        buf_id[j] = buf_id[j + 1];
        buf_pool[j] = buf_pool[j + 1];
        buf_off[j] = buf_off[j + 1];
        buf_w[j] = buf_w[j + 1];
        buf_h[j] = buf_h[j + 1];
        buf_stride[j] = buf_stride[j + 1];
        j = j + 1;
    }
    buf_n = buf_n - 1;
    u32 s = 0;
    while (s < surf_n) {
        if (surf_buf[s] == bid) { surf_buf[s] = 0; }
        if (surf_pend[s] == bid) { surf_pend[s] = 0; }
        s = s + 1;
    }
    return(0);
}

fn find_par(u32 id) -> u32 {
    u32 i = 0;
    while (i < par_n) {
        if (par_id[i] == id) { return(i + 1); }
        i = i + 1;
    }
    return(0);
}

// Turn a completed params object into a wl_buffer: mmap the dmabuf fd
// as a dedicated pool slot (pool_id == buffer id marks it for cleanup
// on wl_buffer.destroy), so blit_surface works unchanged via
// pool_base + buf_off. Returns 1 on success.
fn dmabuf_make_buffer(u32 nid, u32 par1, u32 w, u32 h) -> i32 {
    if (par1 == 0 || w == 0 || h == 0) { return(0); }
    u32 pi = par1 - 1;
    u32 pfd = par_fd[pi];
    u32 stride = par_stride[pi];
    if (stride == 0) { stride = w * 4; }
    if (pfd == 0 || pool_n >= RTN || buf_n >= RTN) { return(0); }
    u64 size = (u64)stride * (u64)h;
    // mmap at offset 0; plane offset applied via buf_off in blit.
    u64 mr = (u64)syscall(9, 0, size + (u64)par_off[pi], 3, 1, (u64)pfd, 0);
    if (mr == 0 || mr >= 140737488355328) {
        loghex("dmabuf mmap fail=", (u32)mr);
        return(0);
    }
    add_obj(nid, IF_BUFFER);
    pool_id[pool_n] = nid;
    pool_base[pool_n] = mr;
    pool_fd[pool_n] = pfd;
    pool_sz[pool_n] = (u32)size;
    buf_id[buf_n] = nid;
    buf_pool[buf_n] = pool_n;
    buf_off[buf_n] = par_off[pi];
    buf_w[buf_n] = w;
    buf_h[buf_n] = h;
    buf_stride[buf_n] = stride;
    pool_n = pool_n + 1;
    buf_n = buf_n + 1;
    loghex("dmabuf buf w=", w);
    loghex("dmabuf buf h=", h);
    loghex("dmabuf stride=", stride);
    return(1);
}

fn remove_surf_at(u32 si) -> u32 {
    u32 j = si;
    while (j + 1 < surf_n) {
        surf_id[j] = surf_id[j + 1];
        surf_buf[j] = surf_buf[j + 1];
        surf_x[j] = surf_x[j + 1];
        surf_y[j] = surf_y[j + 1];
        surf_pend[j] = surf_pend[j + 1];
        j = j + 1;
    }
    surf_n = surf_n - 1;
    return(0);
}

fn reset_client_state() -> u32 {
    // Tear down everything belonging to the disconnected client. The
    // framebuffer mapping and the advertised globals deliberately survive;
    // only pool mappings (never the fb mapping) are unmapped here.
    u32 i = 0;
    while (i < pool_n) {
        if (pool_base[i] != 0 && pool_sz[i] != 0) {
            syscall(11, pool_base[i], (u64)pool_sz[i], 0, 0, 0, 0); // munmap
        }
        if (pool_fd[i] != 0) { close((i32)pool_fd[i]); }
        i = i + 1;
    }
    pool_n = 0;
    buf_n = 0;
    surf_n = 0;
    frame_n = 0;
    bound_n = 0;
    ptr_obj = 0; kbd_obj = 0; ptr_focus = 0; kbd_focus = 0;
    acc_dx = 0; acc_dy = 0;
    u32 ki = 0;
    while (ki < 512) { key_down[ki] = 0; ki = ki + 1; }
    btn_downl[0] = 0; btn_downl[1] = 0; btn_downl[2] = 0;
    rx_len = 0;
    last_fd = 0;
    o_n = 0;
    add_obj(1, IF_DISPLAY);
    if (cfd >= 0) { close(cfd); }
    cfd = -1;
    return(0);
}

fn blit_surface(u32 sid) -> u32 {
    if (fb_ptr == 0) { return(0); }
    u32 si1 = find_surf(sid);
    if (si1 == 0) { return(0); }
    u32 si = si1 - 1;
    u32 bid = surf_buf[si];
    if (bid == 0) { return(0); }
    u32 bi1 = find_buf(bid);
    if (bi1 == 0) { return(0); }
    u32 bi = bi1 - 1;
    u32 pi = buf_pool[bi];
    u64 srcb = pool_base[pi];
    if (srcb == 0) { return(0); }
    u8* src = (u8*)(srcb + (u64)buf_off[bi]);
    u8* dst = (u8*)fb_ptr;
    i32 sx = surf_x[si];
    i32 sy = surf_y[si];
    loghex("blit sx=", (u32)sx);
    loghex("blit sy=", (u32)sy);
    loghex("blit bw=", buf_w[bi]);
    loghex("blit bh=", buf_h[bi]);
    loghex("blit stride=", buf_stride[bi]);
    loghex("blit fbw=", fb_w);
    loghex("blit fbh=", fb_h);
    loghex("blit fbstride=", fb_stride);
    u32 total = 0;
    u32 y = 0;
    while (y < buf_h[bi]) {
        i32 dy = sy + (i32)y;
        if (dy >= 0 && dy < (i32)fb_h) {
            u32 x = 0;
            while (x < buf_w[bi]) {
                i32 dx = sx + (i32)x;
                if (dx >= 0 && dx < (i32)fb_w) {
                    u32 soff = y * buf_stride[bi] + x * 4;
                    u64 doff64 = (u64)(u32)dy * (u64)fb_stride + (u64)(u32)dx * 4;
                    // never write outside the fb mapping, whatever the inputs
                    if (doff64 + 4 <= (u64)fb_stride * (u64)fb_h) {
                        u32 doff = (u32)doff64;
                        dst[doff] = src[soff];
                        dst[doff + 1] = src[soff + 1];
                        dst[doff + 2] = src[soff + 2];
                        dst[doff + 3] = src[soff + 3];
                        total = total + 4;
                    }
                }
                x = x + 1;
            }
        }
        y = y + 1;
    }
    loghex("blit bytes=", total);
    loghex("fb px0=", ld32(dst, 0));
    return(0);
}

fn ld16(u8* b, u32 off) -> u32 {
    return(((u32)b[off]) | ((u32)b[off + 1] << 8));
}

fn now_ms() -> u32 {
    i64 r = syscall(228, 1, (u64)tsbuf, 0, 0, 0, 0); // clock_gettime(MONOTONIC)
    if (r == 0) { return(ld32(tsbuf, 0) * 1000 + ld32(tsbuf, 8) / 1000000); }
    return(0);
}

fn surf_at(i32 x, i32 y) -> u32 {
    i32 i = (i32)surf_n - 1;
    while (i >= 0) {
        u32 bid = surf_buf[i];
        if (bid != 0) {
            u32 bi1 = find_buf(bid);
            if (bi1 != 0) {
                u32 bi = bi1 - 1;
                if (x >= surf_x[i] && x < surf_x[i] + (i32)buf_w[bi] &&
                    y >= surf_y[i] && y < surf_y[i] + (i32)buf_h[bi]) {
                    return(surf_id[i]);
                }
            }
        }
        i = i - 1;
    }
    return(0);
}

fn send_ptr_frame() -> u32 {
    if (ptr_obj != 0 && ptr_ver >= 5) {
        u32 off = msg_start(txb, ptr_obj);
        return(send_event(ptr_obj, 5, off));
    }
    return(0);
}

fn ptr_enter_leave(u32 surf) -> u32 {
    if (ptr_obj == 0) { return(0); }
    if (surf == ptr_focus) { return(0); }
    if (ptr_focus != 0) {
        u32 off = msg_start(txb, ptr_obj);
        off = put_u32(txb, off, serial); serial = serial + 1;
        off = put_u32(txb, off, ptr_focus);
        send_event(ptr_obj, 1, off); // leave
    }
    ptr_focus = surf;
    if (ptr_focus != 0) {
        u32 si1 = find_surf(ptr_focus);
        i32 lx = cur_x;
        i32 ly = cur_y;
        if (si1 != 0) { lx = cur_x - surf_x[si1 - 1]; ly = cur_y - surf_y[si1 - 1]; }
        u32 off = msg_start(txb, ptr_obj);
        off = put_u32(txb, off, serial); serial = serial + 1;
        off = put_u32(txb, off, ptr_focus);
        off = put_u32(txb, off, (u32)(lx << 8));
        off = put_u32(txb, off, (u32)(ly << 8));
        send_event(ptr_obj, 0, off); // enter
    }
    return(send_ptr_frame());
}

fn flush_motion() -> u32 {
    if (acc_dx == 0 && acc_dy == 0) { return(0); }
    cur_x = cur_x + acc_dx;
    cur_y = cur_y + acc_dy;
    acc_dx = 0; acc_dy = 0;
    if (cur_x < 0) { cur_x = 0; }
    if (cur_y < 0) { cur_y = 0; }
    if (cur_x >= (i32)fb_w) { cur_x = (i32)fb_w - 1; }
    if (cur_y >= (i32)fb_h) { cur_y = (i32)fb_h - 1; }
    u32 sf = surf_at(cur_x, cur_y);
    if (sf != ptr_focus) { return(ptr_enter_leave(sf)); }
    if (ptr_obj != 0 && ptr_focus != 0) {
        u32 si1 = find_surf(ptr_focus);
        if (si1 != 0) {
            u32 off = msg_start(txb, ptr_obj);
            off = put_u32(txb, off, now_ms());
            off = put_u32(txb, off, (u32)((cur_x - surf_x[si1 - 1]) << 8));
            off = put_u32(txb, off, (u32)((cur_y - surf_y[si1 - 1]) << 8));
            send_event(ptr_obj, 2, off); // motion
            return(send_ptr_frame());
        }
    }
    return(0);
}

fn kbd_set_focus(u32 surf) -> u32 {
    if (kbd_obj == 0 || surf == kbd_focus) { return(0); }
    if (kbd_focus != 0) {
        u32 off = msg_start(txb, kbd_obj);
        off = put_u32(txb, off, serial); serial = serial + 1;
        off = put_u32(txb, off, kbd_focus);
        send_event(kbd_obj, 2, off); // leave
    }
    kbd_focus = surf;
    if (kbd_focus != 0) {
        u32 off = msg_start(txb, kbd_obj);
        off = put_u32(txb, off, serial); serial = serial + 1;
        off = put_u32(txb, off, kbd_focus);
        off = put_u32(txb, off, 0); // empty keys array
        send_event(kbd_obj, 1, off); // enter
    }
    return(0);
}

fn handle_evdev(u32 type, u32 code, u32 value) -> u32 {
    i32 v = (i32)value;
    if (type == 2) { // EV_REL
        if (code == 0) { acc_dx = acc_dx + v; }
        else if (code == 1) { acc_dy = acc_dy + v; }
        return(0);
    }
    if (type == 0) { return(flush_motion()); } // EV_SYN
    if (type != 1) { return(0); } // EV_KEY only below
    if (code >= 272 && code <= 274) { // BTN_LEFT/RIGHT/MIDDLE
        flush_motion();
        u32 idx = code - 272;
        u32 pressed = 1;
        if (v == 0) { pressed = 0; }
        if ((u32)btn_downl[idx] == pressed) { return(0); }
        btn_downl[idx] = (u8)pressed;
        if (pressed != 0 && ptr_focus != 0) { kbd_set_focus(ptr_focus); }
        if (ptr_obj != 0 && ptr_focus != 0) {
            u32 si1 = find_surf(ptr_focus);
            if (si1 != 0) {
                u32 off = msg_start(txb, ptr_obj);
                off = put_u32(txb, off, serial); serial = serial + 1;
                off = put_u32(txb, off, now_ms());
                off = put_u32(txb, off, code);
                off = put_u32(txb, off, pressed);
                send_event(ptr_obj, 3, off); // button
                send_ptr_frame();
            }
        }
        return(0);
    }
    if (code < 512) {
        // transition-only: kernel repeats + absolute resends are filtered
        u32 pressed = 0;
        if (v == 1) { pressed = 1; }
        else if (v != 0) { return(0); } // autorepeat: clients synthesize
        if ((u32)key_down[code] == pressed) { return(0); }
        key_down[code] = (u8)pressed;
        if (kbd_obj != 0) {
            u32 off = msg_start(txb, kbd_obj);
            off = put_u32(txb, off, serial); serial = serial + 1;
            off = put_u32(txb, off, now_ms());
            off = put_u32(txb, off, code + 8);
            off = put_u32(txb, off, pressed);
            send_event(kbd_obj, 3, off); // key
        }
    }
    return(0);
}

fn drain_evdev() -> u32 {
    if (evfd < 0) { return(0); }
    u32 total = 0;
    while (1) {
        i64 n = read(evfd, evbuf, 768);
        if (n < 24) { break; }
        u32 count = (u32)n / 24;
        u32 i = 0;
        while (i < count) {
            u32 base = i * 24;
            handle_evdev(ld16(evbuf, base + 16), ld16(evbuf, base + 18), ld32(evbuf, base + 20));
            i = i + 1;
        }
        total = total + (u32)n;
        if (n < 768) { break; }
    }
    return(total);
}

fn km_write_all(i32 fd, u8* s) -> u32 {
    u32 n = 0;
    while (s[n] != 0) { n = n + 1; }
    u32 sent = 0;
    while (sent < n) {
        i64 r = write(fd, (u8*)((u64)s + (u64)sent), (u64)(n - sent));
        if (r <= 0) { break; }
        sent = sent + (u32)r;
    }
    return(sent);
}

fn send_keymap_ev(u32 kbd) -> u32 {
    i32 kfd = (i32)syscall(319, (u64)"wlcomp-keymap", 0, 0, 0, 0, 0); // memfd_create
    if (kfd < 0) { return(0); }
    u32 total = 0;
    i32 src = (i32)syscall(2, (u64)"/xorg/lib/wl-keymap.txt", 0, 0, 0, 0, 0); // open
    if (src >= 0) {
        while (1) {
            i64 n = read(src, tmp, 4096);
            if (n <= 0) { break; }
            u32 sent = 0;
            while (sent < (u32)n) {
                i64 w = write(kfd, (u8*)((u64)tmp + (u64)sent), (u64)((u32)n - sent));
                if (w <= 0) { break; }
                sent = sent + (u32)w;
            }
            total = total + sent;
            if (sent < (u32)n) { break; }
        }
        close(src);
    } else {
        // Fallback tiny map (full us map is staged as a file).
        total = total + km_write_all(kfd, (u8*)"xkb_keymap {\n");
        total = total + km_write_all(kfd, (u8*)"xkb_keycodes { minimum = 8; maximum = 255;\n");
        total = total + km_write_all(kfd, (u8*)" <ESC> = 9; <BKSP> = 22; <TAB> = 23; <RTRN> = 36; <LCTL> = 37; <LFSH> = 50; <SPCE> = 65; <LALT> = 64; <RTSH> = 62; };\n");
        u8[2] qv;
        qv[0] = 34; qv[1] = 0;
        total = total + km_write_all(kfd, (u8*)"xkb_types { type ");
        total = total + km_write_all(kfd, qv);
        total = total + km_write_all(kfd, (u8*)"ONE_LEVEL");
        total = total + km_write_all(kfd, qv);
        total = total + km_write_all(kfd, (u8*)" { modifiers = none; map[None] = Level1; level_name[Level1] = ");
        total = total + km_write_all(kfd, qv);
        total = total + km_write_all(kfd, (u8*)"Any");
        total = total + km_write_all(kfd, qv);
        total = total + km_write_all(kfd, (u8*)"; }; };\n");
        total = total + km_write_all(kfd, (u8*)"xkb_compat {};\n");
        total = total + km_write_all(kfd, (u8*)"xkb_symbols { key <ESC> { [ Escape ] }; key <BKSP> { [ BackSpace ] }; key <TAB> { [ Tab ] }; key <RTRN> { [ Return ] }; key <SPCE> { [ space ] }; key <LFSH> { [ Shift_L ] }; key <RTSH> { [ Shift_R ] }; key <LCTL> { [ Control_L ] }; key <LALT> { [ Alt_L ] }; };\n");
        total = total + km_write_all(kfd, (u8*)"};\n");
    }
    if (total == 0) { close(kfd); return(0); }
    u32 off = msg_start(txb, kbd);
    off = put_u32(txb, off, 1); // format: xkb_v1
    off = put_u32(txb, off, total);
    msg_finish(txb, off, 0); // wl_keyboard.keymap (fd rides SCM_RIGHTS)
    st64(iov, 0, (u64)txb);
    st64(iov, 8, (u64)off);
    st64(mh, 0, 0);
    st64(mh, 8, 0);
    st64(mh, 16, (u64)iov);
    st64(mh, 24, 1);
    st64(mh, 32, (u64)ctl);
    st64(mh, 40, 64);
    st64(mh, 48, 0);
    st64(ctl, 0, 20); // cmsg_len (u64 @0)
    put_u32(ctl, 8, 1); // cmsg_level = SOL_SOCKET
    put_u32(ctl, 12, 1); // cmsg_type = SCM_RIGHTS
    put_u32(ctl, 16, (u32)kfd);
    syscall(46, (u64)cfd, (u64)mh, 0, 0, 0, 0); // sendmsg
    close(kfd);
    loghex("keymap size=", total);
    return(0);
}

fn parse_string_end(u8* m, u32 off) -> u32 {
    u32 len = ld32(m, off);
    return(off + 4 + ((len + 3) / 4) * 4);
}

fn dispatch(u8* m, u32 off, u32 size) -> u32 {
    u32 obj = ld32(m, off);
    u32 op = ld32(m, off + 4) & 0xFFFF;
    u32 ifc = lookup(obj);
    loghex("msg o=", obj);
    loghex("msg op=", op);
    loghex("msg if=", ifc);

    if (ifc == IF_DISPLAY) {
        if (op == 0) { // sync
            u32 nid = ld32(m, off + 8);
            serve_frames(0, 1); // unstick frame-without-commit clients before done
            add_obj(nid, IF_CALLBACK);
            send_callback_done(nid);
            send_delete_id(nid);
            del_obj(nid);
            loghex("sync reply ", nid);
        } else if (op == 1) { // get_registry
            u32 nid = ld32(m, off + 8);
            add_obj(nid, IF_REGISTRY);
            send_globals(nid);
            loghex("globals sent ", g_n);
        }
    } else if (ifc == IF_REGISTRY) {
        if (op == 0) { // bind(name, interface, version, new_id)
            u32 name = ld32(m, off + 8);
            u32 vend = parse_string_end(m, off + 12);
            u32 nid = ld32(m, vend + 4);
            u32 gi = global_iface(name);
            set_bound_ver(nid, ld32(m, vend));
            add_obj(nid, gi);
            if (gi == IF_DMABUF && bound_ver_of(nid) < 4) { send_dmabuf_formats(nid); }
            else if (gi == IF_SHM) { send_shm_formats(nid); }
            else if (gi == IF_SEAT) { send_seat_caps(nid); }
            else if (gi == IF_OUTPUT) { send_output_info(nid); }
        }
    } else if (ifc == IF_COMPOSITOR) {
        if (op == 0) { // create_surface
            u32 nid = ld32(m, off + 8);
            add_obj(nid, IF_SURFACE);
            if (find_surf(nid) == 0 && surf_n < RTN) {
                surf_id[surf_n] = nid;
                surf_buf[surf_n] = 0;
                surf_x[surf_n] = 0;
                surf_y[surf_n] = 0;
                surf_pend[surf_n] = 0;
                surf_n = surf_n + 1;
            }
        } else if (op == 1) { // create_region
            u32 nid = ld32(m, off + 8);
            add_obj(nid, IF_REGION);
        }
    } else if (ifc == IF_SHM) {
        if (op == 0) { // create_pool(new_id, fd, size)
            // NOTE: the fd argument is NOT marshalled on the wire (it rides
            // SCM_RIGHTS); size is the first inline arg after new_id.
            u32 nid = ld32(m, off + 8);
            u32 psize = ld32(m, off + 12);
            add_obj(nid, IF_POOL);
            // Map the pool and log the first byte: proves the client's
            // writes are visible through a shared memfd mapping.
            u64 base = 0;
            loghex("pool fd=", last_fd);
            loghex("pool size=", psize);
            if (last_fd != 0 && psize != 0) {
                u64 mr = (u64)syscall(9, 0, (u64)psize, 3, 1, (u64)last_fd, 0);
                // kernel mmap failure is -1; user mappings sit below 2^47
                if (mr != 0 && mr < 140737488355328) {
                    base = mr;
                    u8* mp = (u8*)mr;
                    loghex("pool map=", (u32)mr);
                    loghex("pool byte=", (u32)mp[0]);
                } else {
                    loghex("pool mapfail=", (u32)mr);
                }
            }
            if (find_pool(nid) == 0 && pool_n < RTN) {
                pool_id[pool_n] = nid;
                pool_base[pool_n] = base;
                pool_fd[pool_n] = last_fd;
                pool_sz[pool_n] = psize;
                pool_n = pool_n + 1;
            }
        } else if (op == 1) { // release, since v2
            del_obj(obj);
        }
    } else if (ifc == IF_POOL) {
        if (op == 0) { // create_buffer(new_id, offset, w, h, stride, format)
            u32 nid = ld32(m, off + 8);
            add_obj(nid, IF_BUFFER);
            u32 pi1 = find_pool(obj);
            if (pi1 != 0 && find_buf(nid) == 0 && buf_n < RTN) {
                buf_id[buf_n] = nid;
                buf_pool[buf_n] = pi1 - 1;
                buf_off[buf_n] = ld32(m, off + 12);
                buf_w[buf_n] = ld32(m, off + 16);
                buf_h[buf_n] = ld32(m, off + 20);
                buf_stride[buf_n] = ld32(m, off + 24);
                buf_n = buf_n + 1;
            }
            loghex("buf w=", ld32(m, off + 16));
            loghex("buf h=", ld32(m, off + 20));
        } else if (op == 1) { // destroy
            u32 pi1 = find_pool(obj);
            if (pi1 != 0) { remove_pool_at(pi1 - 1); }
            del_obj(obj);
        }
        // op 2 resize is ignored: pool keeps its original mapping
    } else if (ifc == IF_DMABUF) {
        if (op == 0) { // destroy
            del_obj(obj);
        } else if (op == 1) { // create_params(new_id, fd, w, h, format, flags)
            u32 nid = ld32(m, off + 8);
            add_obj(nid, IF_PARAMS);
            loghex("dmabuf create_params fd=", last_fd);
            loghex("dmabuf params w=", ld32(m, off + 12));
            if (par_n < 8) {
                par_id[par_n] = nid;
                par_fd[par_n] = last_fd;
                par_stride[par_n] = 0;
                par_off[par_n] = 0;
                par_n = par_n + 1;
            }
        } else if (op == 2) { // get_default_feedback(new_id)
            u32 nid = ld32(m, off + 8);
            add_obj(nid, IF_FEEDBACK);
            loghex("dmabuf get_default_feedback=", nid);
            send_dmabuf_feedback(nid);
        } else if (op == 3) { // get_surface_feedback(new_id, surface)
            u32 nid = ld32(m, off + 8);
            add_obj(nid, IF_FEEDBACK);
            loghex("dmabuf get_surface_feedback=", nid);
            send_dmabuf_feedback(nid);
        }
    } else if (ifc == IF_FEEDBACK) {
        if (op == 0) { del_obj(obj); } // destroy
    } else if (ifc == IF_PARAMS) {
        if (op == 0) { // destroy
            del_obj(obj);
        } else if (op == 1) { // add(fd, plane, offset, stride, mod_hi, mod_lo)
            u32 par1 = find_par(obj);
            loghex("dmabuf add plane=", ld32(m, off + 8));
            loghex("dmabuf add stride=", ld32(m, off + 16));
            if (par1 != 0) {
                if (last_fd != 0) { par_fd[par1 - 1] = last_fd; }
                par_off[par1 - 1] = ld32(m, off + 12);
                par_stride[par1 - 1] = ld32(m, off + 16);
            }
        } else if (op == 2) { // create(new_id, w,h,fmt,flags)
            u32 nid = ld32(m, off + 8);
            u32 par1 = find_par(obj);
            i32 ok = dmabuf_make_buffer(nid, par1, ld32(m, off + 12), ld32(m, off + 16));
            loghex("dmabuf create ok=", (u32)ok);
            // params.created (op 0) on success
            if (ok != 0) {
                u32 eoff = msg_start(txb, obj);
                send_event(obj, 0, eoff);
            }
            if (ok == 0) { add_obj(nid, IF_BUFFER); }
        } else if (op == 3) { // create_immed(new_id, w,h,fmt,flags)
            u32 nid = ld32(m, off + 8);
            u32 par1 = find_par(obj);
            i32 ok = dmabuf_make_buffer(nid, par1, ld32(m, off + 12), ld32(m, off + 16));
            loghex("dmabuf create_immed ok=", (u32)ok);
            if (ok == 0) { add_obj(nid, IF_BUFFER); }
        }
    } else if (ifc == IF_SURFACE) {
        if (op == 0) { // destroy
            serve_frames(obj, 0);
            u32 si1 = find_surf(obj);
            if (si1 != 0) { remove_surf_at(si1 - 1); }
            del_obj(obj);
        } else if (op == 1) { // attach(buffer, x, y)
            loghex("attach buf=", ld32(m, off + 8));
            loghex("attach x=", ld32(m, off + 12));
            loghex("attach y=", ld32(m, off + 16));
            u32 si1 = find_surf(obj);
            if (si1 != 0) {
                surf_buf[si1 - 1] = ld32(m, off + 8);
                surf_pend[si1 - 1] = ld32(m, off + 8);
                surf_x[si1 - 1] = (i32)ld32(m, off + 12);
                surf_y[si1 - 1] = (i32)ld32(m, off + 16);
            }
        } else if (op == 3) { // frame(new_id): takes effect on next commit
            u32 nid = ld32(m, off + 8);
            add_obj(nid, IF_CALLBACK);
            queue_frame(obj, nid);
        } else if (op == 6) { // commit
            write(1, "wlcomp: surface commit\n", 23);
            u32 si1 = find_surf(obj);
            u32 pb = 0;
            if (si1 != 0) { pb = surf_pend[si1 - 1]; }
            blit_surface(obj);
            if (pb != 0) {
                send_buffer_release(pb);
                if (si1 != 0) { surf_pend[si1 - 1] = 0; }
            }
            serve_frames(obj, 1);
            if (kbd_focus == 0) { kbd_focus = obj; }
        }
    } else if (ifc == IF_BUFFER) {
        if (op == 0) { // destroy: free the slot so the table cannot fill up
            u32 bi1 = find_buf(obj);
            if (bi1 != 0) {
                // dmabuf buffers own a dedicated pool slot (pool_id == buf id)
                u32 pi = buf_pool[bi1 - 1];
                remove_buf_at(bi1 - 1);
                if (pi < pool_n && pool_id[pi] == obj) { remove_pool_at(pi); }
            }
            del_obj(obj);
        }
    } else if (ifc == IF_SEAT) {
        if (op == 0) { // get_pointer
            ptr_obj = ld32(m, off + 8);
            ptr_ver = bound_ver_of(obj);
            add_obj(ptr_obj, IF_POINTER);
            ptr_focus = 0;
            ptr_enter_leave(surf_at(cur_x, cur_y));
        } else if (op == 1) { // get_keyboard
            kbd_obj = ld32(m, off + 8);
            add_obj(kbd_obj, IF_KEYBOARD);
            send_keymap_ev(kbd_obj);
            if (kbd_focus != 0) { u32 f = kbd_focus; kbd_focus = 0; kbd_set_focus(f); }
        } else if (op == 2) { // get_touch
            add_obj(ld32(m, off + 8), IF_TOUCH);
        } else if (op == 3) { // release
            del_obj(obj);
        }
    } else if (ifc == IF_POINTER) {
        if (op == 1) { del_obj(obj); ptr_obj = 0; ptr_focus = 0; } // release; op 0 set_cursor ignored
    } else if (ifc == IF_KEYBOARD) {
        if (op == 0) { del_obj(obj); kbd_obj = 0; } // release
    } else if (ifc == IF_TOUCH) {
        if (op == 1) { del_obj(obj); } // release
    } else if (ifc == IF_OUTPUT) {
        if (op == 0) { del_obj(obj); } // release, since v3
    } else if (ifc == IF_XDG_WM) {
        if (op == 0) { // destroy
            del_obj(obj);
        } else if (op == 1) { // create_positioner
            add_obj(ld32(m, off + 8), IF_XDG_POS);
        } else if (op == 2) { // get_xdg_surface(new_id, surface)
            add_obj(ld32(m, off + 8), IF_XDG_SURF);
        }
        // op 3 pong needs no reply
    } else if (ifc == IF_XDG_SURF) {
        if (op == 0) { // destroy
            del_obj(obj);
        } else if (op == 1) { // get_toplevel(new_id)
            u32 nid = ld32(m, off + 8);
            add_obj(nid, IF_XDG_TOPLEVEL);
            send_toplevel_configure(nid);
            send_xdg_surface_configure(obj);
        } else if (op == 2) { // get_popup(new_id, parent, positioner)
            add_obj(ld32(m, off + 8), IF_XDG_POPUP);
            send_xdg_surface_configure(obj);
        }
        // op 3 set_window_geometry, op 4 ack_configure need no reply
    } else if (ifc == IF_XDG_TOPLEVEL) {
        if (op == 0) { del_obj(obj); } // destroy; all other requests ignored
    } else if (ifc == IF_XDG_POPUP) {
        if (op == 0) { del_obj(obj); } // destroy
    } else if (ifc == IF_XDG_POS) {
        if (op == 0) { del_obj(obj); } // destroy
    } else if (ifc == IF_REGION) {
        if (op == 0) { del_obj(obj); }
    }
    size = size;
    return(0);
}

fn recv_client() -> i64 {
    st64(iov, 0, (u64)tmp);
    st64(iov, 8, 4096);
    st64(mh, 0, 0);
    st64(mh, 8, 0);
    st64(mh, 16, (u64)iov);
    st64(mh, 24, 1);
    st64(mh, 32, (u64)ctl);
    st64(mh, 40, 64);
    st64(mh, 48, 0);
    st64(ctl, 0, 0);
    loghex("recv wait", 0);
    i64 n = syscall(RECVMSG, (u64)cfd, (u64)mh, 0, 0, 0, 0);
    loghex("recv ret", (u32)n);
    if (n > 0) {
        u32 cl = ld32(ctl, 0);
        if (cl >= 20 && ld32(ctl, 8) == 1 && ld32(ctl, 12) == 1) {
            last_fd = ld32(ctl, 16);
        }
        u32 avail = 8192 - rx_len;
        u32 cp = (u32)n;
        if (cp > avail) { cp = avail; } // never overrun rx into neighbouring state
        u32 i = 0;
        while (i < cp) { rx[rx_len + i] = tmp[i]; i = i + 1; }
        rx_len = rx_len + cp;
    }
    return(n);
}

fn process_rx() -> u32 {
    u32 off = 0;
    while (rx_len - off >= 8) {
        u32 size = (ld32(rx, off + 4) >> 16) & 0xFFFF;
        if (size < 8 || off + size > rx_len) { break; }
        dispatch(rx, off, size);
        off = off + size;
    }
    u32 rem = rx_len - off;
    u32 i = 0;
    while (i < rem) { rx[i] = rx[off + i]; i = i + 1; }
    rx_len = rem;
    return(0);
}

// --- KMS presentation (dumb bo scanout, kms_swrast-style) -----------------
// Present the blit target as a real KMS dumb buffer: query connector
// mode, CREATE_DUMB+MAP_DUMB+mmap it as fb_ptr, ADDFB2, SETCRTC.
// Returns 1 on success (fb_ptr/fb_w/fb_h/fb_stride set), 0 otherwise
// (caller falls back to /dev/fb0). Ioctl numbers are _IOWR('d',nr,size)
// matching kernel/drivers/gpu/drm.h layouts (x86_64).
u8[256] kms_io;
u8[1024] kms_modes;
u8[68] kms_mode;
u32[8] kms_conns;
u32[8] kms_crtcs;
u32 kms_conn = 0;
u32[1] kms_connarr;

fn kms_zero(u32 n) -> u32 {
    u32 i = 0;
    while (i < n) { kms_io[i] = 0; i = i + 1; }
    return(0);
}

fn kms_try_present() -> i32 {
    i64 fd = syscall(2, (u64)"/dev/dri/card0", 2, 0, 0, 0, 0);
    if (fd < 0) { write(1, "wlcomp: no card0, KMS skip\n", 27); return(0); }
    // GETRESOURCES (0xa0, 64B): fill connector/crtc id arrays.
    kms_zero(64);
    st64(kms_io, 8, (u64)kms_crtcs);
    st64(kms_io, 16, (u64)kms_conns);
    put_u32(kms_io, 36, 8);
    put_u32(kms_io, 40, 8);
    if (syscall(16, (u64)fd, 0xC04064A0, (u64)kms_io, 0, 0, 0) < 0) {
        write(1, "wlcomp: GETRESOURCES failed\n", 28); return(0);
    }
    if (ld32(kms_io, 40) == 0 || kms_conns[0] == 0) {
        write(1, "wlcomp: no connector\n", 21); return(0);
    }
    kms_conn = kms_conns[0];
    // GETCONNECTOR (0xa7, 80B): first counts, then modes into kms_modes.
    kms_zero(80);
    put_u32(kms_io, 48, kms_conn);
    if (syscall(16, (u64)fd, 0xC05064A7, (u64)kms_io, 0, 0, 0) < 0) {
        write(1, "wlcomp: GETCONNECTOR failed\n", 28); return(0);
    }
    kms_zero(80);
    put_u32(kms_io, 48, kms_conn);
    st64(kms_io, 8, (u64)kms_modes);
    put_u32(kms_io, 32, 8);
    if (syscall(16, (u64)fd, 0xC05064A7, (u64)kms_io, 0, 0, 0) < 0) {
        write(1, "wlcomp: GETCONNECTOR modes failed\n", 34); return(0);
    }
    u32 mw = (u32)ld16(kms_modes, 4);
    u32 mh = (u32)ld16(kms_modes, 14);
    if (mw < 16 || mw > 4096 || mh < 16 || mh > 4096) {
        write(1, "wlcomp: bad connector mode\n", 27); return(0);
    }
    u32 mi = 0;
    while (mi < 68) { kms_mode[mi] = kms_modes[mi]; mi = mi + 1; }
    // CREATE_DUMB (0xb2, 32B)
    kms_zero(32);
    put_u32(kms_io, 0, mh);
    put_u32(kms_io, 4, mw);
    put_u32(kms_io, 8, 32);
    if (syscall(16, (u64)fd, 0xC02064B2, (u64)kms_io, 0, 0, 0) < 0) {
        write(1, "wlcomp: CREATE_DUMB failed\n", 27); return(0);
    }
    u32 handle = ld32(kms_io, 16);
    u32 pitch = ld32(kms_io, 20);
    u64 size = (u64)ld32(kms_io, 24) | ((u64)ld32(kms_io, 28) << 32);
    // MAP_DUMB (0xb3, 16B) + mmap the dumb bo as the blit target.
    kms_zero(16);
    put_u32(kms_io, 0, handle);
    if (syscall(16, (u64)fd, 0xC01064B3, (u64)kms_io, 0, 0, 0) < 0) {
        write(1, "wlcomp: MAP_DUMB failed\n", 24); return(0);
    }
    u64 off = (u64)ld32(kms_io, 8) | ((u64)ld32(kms_io, 12) << 32);
    u64 mr = (u64)syscall(9, 0, size, 3, 1, (u64)fd, off);
    if (mr == 0 || mr >= 140737488355328) {
        write(1, "wlcomp: dumb mmap failed\n", 25); return(0);
    }
    fb_ptr = mr;
    fb_w = mw;
    fb_h = mh;
    fb_stride = pitch;
    loghex("wlcomp kms fb map=", (u32)mr);
    loghex("wlcomp kms mode w=", mw);
    loghex("wlcomp kms mode h=", mh);
    // ADDFB2 (0xb8, 104B), XR24 = 0x34325258
    kms_zero(104);
    put_u32(kms_io, 4, mw);
    put_u32(kms_io, 8, mh);
    put_u32(kms_io, 12, 0x34325258);
    put_u32(kms_io, 20, handle);
    put_u32(kms_io, 36, pitch);
    if (syscall(16, (u64)fd, 0xC06864B8, (u64)kms_io, 0, 0, 0) < 0) {
        write(1, "wlcomp: ADDFB2 failed\n", 22); return(0);
    }
    u32 fb_id = ld32(kms_io, 0);
    // SETCRTC (0xa2, 104B): crtc 1, one connector output, saved mode @36.
    kms_zero(104);
    kms_connarr[0] = kms_conn;
    st64(kms_io, 0, (u64)kms_connarr);
    put_u32(kms_io, 8, 1);
    put_u32(kms_io, 12, 1);
    put_u32(kms_io, 16, fb_id);
    put_u32(kms_io, 32, 1);
    mi = 0;
    while (mi < 68) { kms_io[36 + mi] = kms_mode[mi]; mi = mi + 1; }
    if (syscall(16, (u64)fd, 0xC06864A2, (u64)kms_io, 0, 0, 0) < 0) {
        write(1, "wlcomp: SETCRTC failed\n", 23); return(0);
    }
    write(1, "WLCOMP KMS PRESENT\n", 19);
    return(1);
}

export fn main(i32 argc, u64 argv) -> i32 {
    argc = argc; argv = argv;
    add_global(1, IF_COMPOSITOR, 4);
    add_global(2, IF_SHM, 1);
    add_global(3, IF_SEAT, 7);
    add_global(4, IF_OUTPUT, 3);
    add_global(5, IF_XDG_WM, 2);
    add_global(6, IF_DMABUF, 4);
    add_obj(1, IF_DISPLAY);

    syscall(UNLINK, (u64)"/tmp/wayland-0", 0, 0, 0, 0, 0);
    sfd = (i32)syscall(SOCKET, AF_UNIX, SOCK_STREAM, 0, 0, 0, 0);
    if (sfd < 0) { write(1, "wlcomp: no socket\n", 18); return(1); }

    u8[110] sa;
    st16(sa, 0, AF_UNIX);
    u8* path = "/tmp/wayland-0";
    u32 plen = 14;
    u32 i = 0;
    while (i < plen) { sa[2 + i] = path[i]; i = i + 1; }
    sa[2 + plen] = 0;
    if (syscall(BIND, (u64)sfd, (u64)sa, 110, 0, 0, 0) < 0) {
        write(1, "wlcomp: bind failed\n", 20);
        return(2);
    }
    syscall(LISTEN, (u64)sfd, 4, 0, 0, 0, 0);
    write(1, "WLCOMP READY\n", 13);

    // presentation target: KMS dumb-bo scanout first (kms_try_present
    // sets fb_ptr/fb_w/fb_h/fb_stride), /dev/fb0 mmap as fallback.
    if (kms_try_present() == 0) {
    // framebuffer for blitting: open + mmap /dev/fb0 (best effort)
    i64 fbfd = syscall(2, (u64)"/dev/fb0", 2, 0, 0, 0, 0);
    if (fbfd >= 0) {
        u64 fbsz = (u64)(fb_stride * fb_h);
        u64 fmr = (u64)syscall(9, 0, fbsz, 3, 1, (u64)fbfd, 0);
        if (fmr != 0 && fmr < 140737488355328) {
            fb_ptr = fmr;
            loghex("fb map=", (u32)fmr);
        } else {
            write(1, "wlcomp: fb mmap failed, protocol only\n", 38);
        }
        close((i32)fbfd);
    } else {
        write(1, "wlcomp: no fb0, protocol only\n", 30);
    }
    } // end fb0 fallback (KMS unavailable)

    ///evdev input source (best effort; protocol-only without it)
    evfd = (i32)syscall(2, (u64)"/dev/input/event0", 0, 0, 0, 0, 0);
    if (evfd >= 0) { write(1, "wlcomp: evdev open\n", 19); }
    else { write(1, "wlcomp: no evdev, input disabled\n", 33); }

    while (1) {
        cfd = (i32)syscall(ACCEPT, (u64)sfd, 0, 0, 0, 0, 0);
        if (cfd < 0) { write(1, "wlcomp: accept failed\n", 22); return(3); }
        write(1, "WLCOMP CLIENT\n", 14);

        while (1) {
            // poll client + evdev so input flows between client messages
            put_u32(pfds, 0, (u32)cfd);
            st16(pfds, 4, 1); // POLLIN
            st16(pfds, 6, 0);
            u32 nfds = 1;
            if (evfd >= 0) {
                put_u32(pfds, 8, (u32)evfd);
                st16(pfds, 12, 1);
                st16(pfds, 14, 0);
                nfds = 2;
            }
            i64 pr = syscall(7, (u64)pfds, (u64)nfds, 10, 0, 0, 0); // poll, 10ms
            u32 got_ev = 0;
            if (pr > 0 && (ld16(pfds, 6) & 1) != 0) {
                i64 n = recv_client();
                if (n <= 0) { break; }
                process_rx();
            }
            if (evfd >= 0 && pr > 0 && nfds > 1 && (ld16(pfds, 14) & 1) != 0) {
                got_ev = drain_evdev();
            }
            if (pr <= 0 && got_ev == 0) {
                // idle tick (evdev poll is level-ready on our devfs nodes,
                // so also drain opportunistically then nap briefly)
                got_ev = drain_evdev();
                if (got_ev == 0 && pr <= 0) { syscall(1020, 2, 0, 0, 0, 0, 0); } // sleep_ms(2)
            }
        }
        write(1, "WLCOMP DONE\n", 12);
        reset_client_state();
    }
    return(0);
}
