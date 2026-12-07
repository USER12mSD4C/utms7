sc.false

// Minimal soft-float f32 for kernel (no SSE). Wand port of softf32.c.
// ABI-compatible exports: sf32_from_f16, sf32_to_f16, sf32_add, sf32_sub,
// sf32_mul, sf32_div, sf32_sqrt, sf32_gt, sf32_lt, sf32_from_i32, sf32_log, sf32_exp

fn pack(i32 sign, i32 exp, u32 mant) -> u32 {
    if (mant == 0) { return((u32)(sign << 31)); }
    while (mant >= 0x01000000) { mant = mant >> 1; exp = exp + 1; }
    while (mant < 0x00800000) { mant = mant << 1; exp = exp - 1; if (exp <= -150) { return((u32)(sign << 31)); } }
    if (exp >= 255) { return(((u32)(sign << 31)) | 0x7F800000); }
    if (exp <= 0) { mant = mant >> (u32)(1 - exp); exp = 0; if (mant == 0) { return((u32)(sign << 31)); } }
    return(((u32)(sign << 31)) | (((u32)exp) << 23) | (mant & 0x007FFFFF));
}

export fn sf32_from_f16(u16 h) -> u32 {
    u32 sign = ((u32)h & 0x8000) << 16;
    u32 exp = ((u32)h >> 10) & 0x1F;
    u32 mant = (u32)h & 0x03FF;
    if (exp == 0) {
        if (mant == 0) { return(sign); }
        exp = 127 - 15 + 1;
        while ((mant & 0x0400) == 0) { mant = mant << 1; exp = exp - 1; }
        mant = mant & 0x03FF;
        return(sign | (exp << 23) | (mant << 13));
    }
    if (exp == 31) { return(sign | 0x7F800000 | (mant << 13)); }
    return(sign | ((exp + (127 - 15)) << 23) | (mant << 13));
}

export fn sf32_to_f16(u32 f) -> u16 {
    u32 sign = (f >> 16) & 0x8000;
    u32 exp = (f >> 23) & 0xFF;
    u32 mant = f & 0x007FFFFF;
    if (exp == 0xFF) {
        u32 mm = mant >> 13;
        if (mant != 0) { mm = mm | 1; }
        return((u16)(sign | 0x7C00 | mm));
    }
    i32 ne = (i32)exp - 127 + 15;
    if (ne >= 31) { return((u16)(sign | 0x7C00)); }
    if (ne <= 0) {
        if (ne < -10) { return((u16)sign); }
        mant = mant | 0x00800000;
        u32 shift = (u32)(14 - ne);
        u16 hm = (u16)(mant >> shift);
        if (shift > 0) { if (((mant >> (shift - 1)) & 1) != 0) { hm = hm + 1; } }
        return((u16)(sign | (u32)hm));
    }
    u16 he = (u16)((u32)ne << 10);
    u16 hm2 = (u16)(mant >> 13);
    if ((mant & 0x00001000) != 0) {
        hm2 = hm2 + 1;
        if (hm2 == 0x0400) {
            hm2 = 0;
            he = (u16)(((u32)(ne + 1)) << 10);
            if (ne + 1 >= 31) { return((u16)(sign | 0x7C00)); }
        }
    }
    return((u16)(sign | (u32)he | ((u32)hm2 & 0x03FF)));
}

export fn sf32_add(u32 a, u32 b) -> u32 {
    i32 sa = (i32)(a >> 31); i32 sb = (i32)(b >> 31);
    i32 ea = (i32)((a >> 23) & 0xFF); i32 eb = (i32)((b >> 23) & 0xFF);
    u32 ma = a & 0x007FFFFF; u32 mb = b & 0x007FFFFF;
    if (ea == 0xFF) { return(a); }
    if (eb == 0xFF) { return(b); }
    if (ea != 0) { ma = ma | 0x00800000; } else { ea = 1; }
    if (eb != 0) { mb = mb | 0x00800000; } else { eb = 1; }
    if (ea > eb) { i32 d = ea - eb; if (d >= 32) { mb = 0; } else { mb = mb >> (u32)d; } eb = ea; }
    else { if (eb > ea) { i32 d2 = eb - ea; if (d2 >= 32) { ma = 0; } else { ma = ma >> (u32)d2; } ea = eb; } }
    i32 sign = 0; i32 exp = ea; u32 mant = 0;
    if (sa == sb) { sign = sa; mant = ma + mb; }
    else { if (ma >= mb) { sign = sa; mant = ma - mb; } else { sign = sb; mant = mb - ma; } }
    return(pack(sign, exp, mant));
}

export fn sf32_mul(u32 a, u32 b) -> u32 {
    i32 sa = (i32)(a >> 31); i32 sb = (i32)(b >> 31);
    i32 ea = (i32)((a >> 23) & 0xFF); i32 eb = (i32)((b >> 23) & 0xFF);
    u32 ma = a & 0x007FFFFF; u32 mb = b & 0x007FFFFF;
    if (ea == 0xFF || eb == 0xFF) { return((((u32)(sa ^ sb)) << 31) | 0x7F800000); }
    if (ea == 0 || (a & 0x7FFFFFFF) == 0) { return(0); }
    if (eb == 0 || (b & 0x7FFFFFFF) == 0) { return(0); }
    ma = ma | 0x00800000; mb = mb | 0x00800000;
    u64 m = ((u64)ma) * ((u64)mb);
    i32 exp = ea + eb - 127;
    u32 mant = 0;
    if ((m & ((u64)1 << 47)) != 0) { mant = (u32)(m >> 24); exp = exp + 1; }
    else { mant = (u32)(m >> 23); }
    if ((m & ((u64)1 << 22)) != 0) { mant = mant + 1; }
    return(pack(sa ^ sb, exp, mant));
}

export fn sf32_div(u32 a, u32 b) -> u32 {
    i32 sa = (i32)(a >> 31); i32 sb = (i32)(b >> 31);
    i32 ea = (i32)((a >> 23) & 0xFF); i32 eb = (i32)((b >> 23) & 0xFF);
    u32 ma = a & 0x007FFFFF; u32 mb = b & 0x007FFFFF;
    if ((b & 0x7FFFFFFF) == 0) { return((((u32)(sa ^ sb)) << 31) | 0x7F800000); }
    if ((a & 0x7FFFFFFF) == 0) { return(0); }
    if (ea == 0xFF) { return(a); }
    ma = ma | 0x00800000; mb = mb | 0x00800000;
    i32 exp = ea - eb + 127;
    u64 num = ((u64)ma) << 23;
    u32 mant = (u32)(num / (u64)mb);
    return(pack(sa ^ sb, exp, mant));
}

export fn sf32_sqrt(u32 a) -> u32 {
    if (((a >> 31) != 0) || ((a & 0x7FFFFFFF) == 0)) { return(0); }
    i32 e = (i32)((a >> 23) & 0xFF); if (e == 0xFF) { return(a); }
    u32 x = a;
    x = (x >> 1) + 0x1FC00000;
    i32 i = 0;
    while (i < 4) {
        x = sf32_mul(0x3F000000, sf32_add(x, sf32_div(a, x)));
        i = i + 1;
    }
    return(x);
}

export fn sf32_gt(u32 a, u32 b) -> i32 {
    i32 sa = (i32)(a >> 31); i32 sb = (i32)(b >> 31);
    if (sa != sb) { if (sa == 0) { if (((a & 0x7FFFFFFF) != 0) || ((b & 0x7FFFFFFF) != 0)) { return(1); } return(0); } return(0); }
    if (sa == 0) { if ((a & 0x7FFFFFFF) > (b & 0x7FFFFFFF)) { return(1); } return(0); }
    if ((a & 0x7FFFFFFF) < (b & 0x7FFFFFFF)) { return(1); }
    return(0);
}

export fn sf32_from_i32(i32 v) -> u32 {
    if (v == 0) { return(0); }
    u32 sign = 0; u32 m = 0;
    if (v < 0) { sign = 1; m = (u32)(0 - v); } else { m = (u32)v; }
    i32 e = 127 + 23;
    while (m >= 0x01000000) { m = m >> 1; e = e + 1; }
    while (m < 0x00800000) { m = m << 1; e = e - 1; }
    return(pack((i32)sign, e, m));
}

export fn sf32_sub(u32 a, u32 b) -> u32 { return(sf32_add(a, b ^ 0x80000000)); }
export fn sf32_lt(u32 a, u32 b) -> i32 { return(sf32_gt(b, a)); }

export fn sf32_log(u32 a) -> u32 {
    i32 e = ((i32)((a >> 23) & 0xFF)) - 127;
    u32 m = (a & 0x007FFFFF) | 0x3F800000;
    u32 one = 0x3F800000; u32 two = 0x40000000;
    u32 y = sf32_div(sf32_sub(m, one), sf32_add(m, one));
    u32 y2 = sf32_mul(y, y);
    u32 p = sf32_add(one, sf32_mul(y2, 0x3EAAAAAB));
    p = sf32_add(p, sf32_mul(sf32_mul(y2, y2), 0x3E4CCCCD));
    u32 ln_m = sf32_mul(two, sf32_mul(y, p));
    u32 ln2 = 0x3F317218;
    return(sf32_add(sf32_mul(sf32_from_i32(e), ln2), ln_m));
}

export fn sf32_exp(u32 a) -> u32 {
    i32 sign = (i32)(a >> 31); i32 e = (i32)((a >> 23) & 0xFF); u32 m = a & 0x007FFFFF;
    if (e == 0xFF) { if (sign != 0) { return(0); } return(0x7F800000); }
    if (e == 0 && m == 0) { return(0x3F800000); }
    u32 LN2 = 0x3F317218;
    u32 INV_LN2 = 0x3FB8AA3B;
    u32 ax = a & 0x7FFFFFFF;
    if (sf32_gt(ax, 0x41A00000) != 0) { if (sign != 0) { return(0); } return(0x7F800000); }
    u32 kf = sf32_mul(ax, INV_LN2);
    i32 ki = 0;
    i32 ke = (i32)((kf >> 23) & 0xFF);
    u32 km = kf & 0x7FFFFF;
    if (ke == 0) { ki = 0; }
    else {
        km = km | 0x800000;
        i32 sh = ke - 127 - 23;
        if (sh >= 0) { ki = (i32)(km << (u32)sh); }
        else {
            i32 rsh = 0 - sh;
            ki = (i32)(km >> (u32)rsh);
            if (rsh > 0) { if (((km >> (u32)(rsh - 1)) & 1) != 0) { ki = ki + 1; } }
        }
    }
    if (sign != 0) { ki = 0 - ki; }
    u32 r = sf32_add(a, sf32_mul(sf32_from_i32(0 - ki), LN2));
    u32 C1 = 0x3F800000; u32 C05 = 0x3F000000; u32 C16 = 0x3E2AAAAB; u32 C24 = 0x3D2AAAAB;
    u32 p = sf32_add(C16, sf32_mul(r, C24));
    p = sf32_add(C05, sf32_mul(r, p));
    p = sf32_add(C1, sf32_mul(r, p));
    p = sf32_add(C1, sf32_mul(r, p));
    i32 pe = (i32)((p >> 23) & 0xFF); if (pe == 0 || pe == 0xFF) { return(p); }
    i32 ne = pe + ki; if (ne <= 0) { return(0); } if (ne >= 255) { return(0x7F800000); }
    return((p & 0x807FFFFF) | (((u32)ne) << 23));
}
