sc.false

// Mouse packet/state logic in Wand. IO/IRQ in C shim.

extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_load_i16(u64 addr) -> i16;
extern fn mem_store_i16(u64 addr, i16 val) -> u64;
extern fn mouse_parse_btn(u64 b0) -> u64;
extern fn mouse_x_sign(u64 b0) -> u64;
extern fn mouse_y_sign(u64 b0) -> u64;
extern fn mouse_apply_delta(u64 old, u64 delta, u64 sign, u64 limit) -> u64;
extern fn mouse_inv_y(u64 b2, u64 sign) -> u64;
extern fn drm_cursor_move(u32 x, u32 y) -> u64;
extern fn evdev_push_event(u16 type, u16 code, i32 value) -> u64;

extern fn mouse_state_ptr() -> u64;
// state layout: x u32,y u32,buttons u32,cycle u32,b0 u8,b1 u8,b2 u8,pad,u32 w,u32 h,i16 dx,i16 dy,graphic u32,present u32

fn st() -> u64 { return(mouse_state_ptr()); }

export fn mouse_wand_reset(u32 w, u32 h, u32 graphic) -> u64 {
    u64 s = st();
    mem_store_u32(s+0, w/2); mem_store_u32(s+4, h/2);
    mem_store_u32(s+8,0); mem_store_u32(s+12,0);
    mem_store_u8(s+16,0); mem_store_u8(s+17,0); mem_store_u8(s+18,0);
    mem_store_u32(s+20,w); mem_store_u32(s+24,h);
    mem_store_i16(s+28,0); mem_store_i16(s+30,0);
    mem_store_u32(s+32,graphic); mem_store_u32(s+36,1);
    return(0);
}

export fn mouse_wand_packet(u8 data) -> u64 {
    u64 s = st();
    if (mem_load_u32(s+36) == 0) { return(0); }
    u32 cycle = mem_load_u32(s+12);
    if (cycle == 0) {
        if ((data & 0x08) == 0) { mem_store_u32(s+12,0); return(0); }
        mem_store_u8(s+16,data); mem_store_u32(s+12,1); return(0);
    }
    if (cycle == 1) { mem_store_u8(s+17,data); mem_store_u32(s+12,2); return(0); }
    if (cycle == 2) {
        mem_store_u8(s+18,data); mem_store_u32(s+12,0);
        u8 b0 = mem_load_u8(s+16); u8 b1 = mem_load_u8(s+17); u8 b2 = mem_load_u8(s+18);
        u32 buttons = (u32)mouse_parse_btn((u64)b0);
        mem_store_u32(s+8, buttons);
        u32 w = mem_load_u32(s+20); u32 h = mem_load_u32(s+24);
        u32 graphic = mem_load_u32(s+32);
        u64 xlim = (u64)w; u64 ylim = (u64)h;
        if (graphic == 0) { xlim = (u64)w * 8; ylim = (u64)h * 16; }
        u64 old_x = (u64)mem_load_u32(s+0); u64 old_y = (u64)mem_load_u32(s+4);
        u64 nx = mouse_apply_delta(old_x, (u64)b1, mouse_x_sign((u64)b0), xlim);
        u64 ny_delta = mouse_inv_y((u64)b2, mouse_y_sign((u64)b0));
        u64 ny_sign = 0; if ((ny_delta & 0x80) != 0) { ny_sign = 1; }
        u64 ny = mouse_apply_delta(old_y, ny_delta, ny_sign, ylim);
        mem_store_u32(s+0, (u32)nx); mem_store_u32(s+4, (u32)ny);
        i16 dx = (i16)((i32)nx - (i32)old_x);
        i16 dy = (i16)((i32)ny - (i32)old_y);
        mem_store_i16(s+28, dx); mem_store_i16(s+30, dy);
        drm_cursor_move((u32)nx, (u32)ny);
        evdev_push_event(2, 0, (i32)dx);
        evdev_push_event(2, 1, (i32)dy);
        u32 left = 0; if ((buttons & 1) != 0) { left = 1; }
        u32 right = 0; if ((buttons & 2) != 0) { right = 1; }
        u32 mid = 0; if ((buttons & 4) != 0) { mid = 1; }
        evdev_push_event(1, 0x110, (i32)left);
        evdev_push_event(1, 0x111, (i32)right);
        evdev_push_event(1, 0x112, (i32)mid);
        evdev_push_event(0, 0, 0);
    }
    return(0);
}

export fn mouse_wand_inject(i16 dx_i, i16 dy_i, u8 buttons, u32 graphic_w, u32 graphic_h) -> u64 {
    u64 s = st();
    u32 present = mem_load_u32(s+36);
    if (present == 0) {
        u32 gw = graphic_w;
        u32 gh = graphic_h;
        u32 g = 1;
        if (gw == 0) { gw = 1024; gh = 768; g = 0; }
        mouse_wand_reset(gw, gh, g);
    }
    u32 w = mem_load_u32(s+20); u32 h = mem_load_u32(s+24);
    u32 graphic = mem_load_u32(s+32);
    u64 xlim = (u64)w; u64 ylim = (u64)h;
    if (graphic == 0) { xlim = (u64)w * 8; ylim = (u64)h * 16; }
    u64 old_x = (u64)mem_load_u32(s+0); u64 old_y = (u64)mem_load_u32(s+4);
    i64 nx64 = (i64)old_x + (i64)dx_i;
    i64 ny64 = (i64)old_y + (i64)dy_i;
    if (nx64 < 0) { nx64 = 0; }
    if (ny64 < 0) { ny64 = 0; }
    i64 xlim64 = (i64)xlim;
    i64 ylim64 = (i64)ylim;
    if (xlim64 > 0) { if (nx64 >= xlim64) { nx64 = xlim64 - 1; } }
    if (ylim64 > 0) { if (ny64 >= ylim64) { ny64 = ylim64 - 1; } }
    u32 nx = (u32)nx64;
    u32 ny = (u32)ny64;
    mem_store_u32(s+0, nx); mem_store_u32(s+4, ny);
    mem_store_u32(s+8, (u32)buttons);
    mem_store_i16(s+28, dx_i); mem_store_i16(s+30, dy_i);
    drm_cursor_move(nx, ny);
    evdev_push_event(2, 0, (i32)dx_i);
    evdev_push_event(2, 1, (i32)dy_i);
    u32 left = 0; if (((u32)buttons & 1) != 0) { left = 1; }
    u32 right = 0; if (((u32)buttons & 2) != 0) { right = 1; }
    u32 mid = 0; if (((u32)buttons & 4) != 0) { mid = 1; }
    evdev_push_event(1, 0x110, (i32)left);
    evdev_push_event(1, 0x111, (i32)right);
    evdev_push_event(1, 0x112, (i32)mid);
    evdev_push_event(0, 0, 0);
    return(0);
}
