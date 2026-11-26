sc.false

fn mouse_parse_btn(u64 b0) -> u64 {
    return(b0 & 7);
}

fn mouse_x_sign(u64 b0) -> u64 {
    return((b0 >> 4) & 1);
}

fn mouse_y_sign(u64 b0) -> u64 {
    return((b0 >> 5) & 1);
}

fn mouse_apply_delta(u64 pos, u64 delta, u64 sign, u64 limit) -> u64 {
    i64 p = pos;
    i64 d = delta & 255;
    if (sign == 1) {
        d = d - 256;
    }
    p = p + d;
    if (p < 0) { p = 0; }
    i64 lim = limit;
    if (lim > 0) {
        if (p >= lim) { p = lim - 1; }
    }
    return(p);
}

fn mouse_inv_y(u64 delta, u64 sign) -> u64 {
    i64 d = delta & 255;
    if (sign == 1) { d = d - 256; }
    d = 0 - d;
    return(d & 255);
}
