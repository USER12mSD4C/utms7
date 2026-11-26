sc.false

fn math_dot_i32(u32* a, u32* b, u32 n) -> u32 {
    u32 i = 0;
    u32 acc = 0;
    while (i < n) {
        acc = acc + (a[i] * b[i]);
        i = i + 1;
    }
    return(acc);
}

fn math_sum_u32(u32* buf, u32 n) -> u32 {
    u32 i = 0;
    u32 acc = 0;
    while (i < n) {
        acc = acc + buf[i];
        i = i + 1;
    }
    return(acc);
}

fn math_axpy_i32(u32* dst, u32* src, u32 n, u32 a) -> u32 {
    u32 i = 0;
    while (i < n) {
        dst[i] = dst[i] + (a * src[i]);
        i = i + 1;
    }
    return(n);
}



fn math_vec_mul_i32(u32* a, u32* b, u32* out, u32 n) -> u32 {
    u32 i = 0;
    while (i < n) { out[i] = a[i] * b[i]; i = i + 1; }
    return(n);
}

fn math_vec_fill_i32(u32* out, u32 n, u32 v) -> u32 {
    u32 i = 0;
    while (i < n) { out[i] = v; i = i + 1; }
    return(n);
}

fn math_vec_argmax_i32(u32* a, u32 n, u32* out_idx, u32* out_val) -> u32 {
    if (n == 0) { return(0); }
    u32 best_i = 0;
    i32 best_v = (i32)a[0];
    u32 i = 1;
    while (i < n) {
        i32 v = (i32)a[i];
        if (v > best_v) { best_v = v; best_i = i; }
        i = i + 1;
    }
    out_idx[0] = best_i;
    out_val[0] = (u32)best_v;
    return(1);
}

fn math_matmul_i32(u32* a, u32* b, u32* out, u32 m, u32 n, u32 k) -> u32 {
    u32 i = 0;
    while (i < m) {
        u32 j = 0;
        while (j < k) {
            u32 acc = 0;
            u32 p = 0;
            while (p < n) {
                acc = acc + a[i*n + p] * b[p*k + j];
                p = p + 1;
            }
            out[i*k + j] = acc;
            j = j + 1;
        }
        i = i + 1;
    }
    return(m*k);
}

fn math_transpose_i32(u32* in, u32* out, u32 rows, u32 cols) -> u32 {
    u32 r = 0;
    while (r < rows) {
        u32 c = 0;
        while (c < cols) {
            out[c*rows + r] = in[r*cols + c];
            c = c + 1;
        }
        r = r + 1;
    }
    return(rows*cols);
}

fn math_rmsnorm_i32(u32* in, u32* weight, u32* out, u32 n, u32 scale) -> u32 {
    u32 i = 0;
    u32 ss = 0;
    while (i < n) {
        i32 v = (i32)in[i];
        ss = ss + (u32)(v*v);
        i = i + 1;
    }
    if (n == 0) { return(0); }
    u32 mean = ss / n;
    u32 x = mean;
    u32 y = (x + 1) / 2;
    while (y < x) { x = y; y = (x + mean / x) / 2; }
    if (x == 0) { x = 1; }
    i = 0;
    while (i < n) {
        i32 v = (i32)in[i];
        i32 w = (i32)weight[i];
        out[i] = (u32)((v * w * (i32)scale) / (i32)x);
        i = i + 1;
    }
    return(n);
}
