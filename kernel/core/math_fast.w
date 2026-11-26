sc.false

// UTMS fast-path algorithms.  Pure integer arithmetic, no globals, no MMIO.
// C owns every buffer and all locking; this module only computes.
//
// The sort kernels are stable LSD radix sorts: O(k*(n + 256)) with a small-N
// insertion path and uniform-pass skipping.  Compared with the old O(n^2)
// bubble/insertion loops this is a large win for the run queue and for the
// user-facing sort syscalls.

const MATH_INSERT_MAX = 16;

// Insertion sort for small arrays.  Stable and cheaper than radix below the
// 256-bucket setup cost.
fn math_insert_u32(u32* a, u32 n) -> u32 {
    for (u32 i = 1; i < n; i++) {
        u32 v = a[i];
        u32 j = i;
        while (j > 0 && a[j - 1] > v) {
            a[j] = a[j - 1];
            j = j - 1;
        }
        a[j] = v;
    }
    return(n);
}

// Sort u32 values ascending.  tmp must hold n u32 values (may equal a only
// when the caller does not need stability; normally it is a separate buffer).
fn math_radix_u32(u32* a, u32 n, u32* tmp) -> u32 {
    if (n < 2) {
        return(n);
    }
    if (n <= MATH_INSERT_MAX) {
        return(math_insert_u32(a, n));
    }

    u32 counts[256];
    u32* src = a;
    u32* dst = tmp;

    for (u32 pass = 0; pass < 4; pass++) {
        u32 shift = pass * 8;
        u32 first = (src[0] >> shift) & 0xff;
        u32 uniform = 1;

        for (u32 b = 0; b < 256; b++) {
            counts[b] = 0;
        }
        for (u32 i = 0; i < n; i++) {
            u32 byte = (src[i] >> shift) & 0xff;
            counts[byte] = counts[byte] + 1;
            if (byte != first) {
                uniform = 0;
            }
        }

        if (uniform == 0) {
            u32 sum = 0;
            for (u32 b = 0; b < 256; b++) {
                u32 c = counts[b];
                counts[b] = sum;
                sum = sum + c;
            }
            for (u32 i = 0; i < n; i++) {
                u32 byte = (src[i] >> shift) & 0xff;
                u32 pos = counts[byte];
                dst[pos] = src[i];
                counts[byte] = pos + 1;
            }

            u32* swap = src;
            src = dst;
            dst = swap;
        }
    }

    if (src != a) {
        for (u32 i = 0; i < n; i++) {
            a[i] = src[i];
        }
    }
    return(n);
}

// Signed 32-bit order is unsigned order with the sign bit flipped.  Flip on
// the way in, radix-sort, then flip back on the way out.
fn math_sort_i32(u32* a, u32 n, u32* tmp) -> u32 {
    for (u32 i = 0; i < n; i++) {
        a[i] = a[i] ^ 0x80000000;
    }
    math_radix_u32(a, n, tmp);
    for (u32 i = 0; i < n; i++) {
        a[i] = a[i] ^ 0x80000000;
    }
    return(n);
}

// Sort (u64 key, u32 payload) pairs by key.  This is the primitive used for
// top-k selection: the caller keeps the first k payloads after the sort.
fn math_sort_pairs(u64* keys, u32* vals, u32 n,
                   u64* tmp_keys, u32* tmp_vals) -> u32 {
    if (n < 2) {
        return(n);
    }

    u32 counts[256];
    u64* src_keys = keys;
    u32* src_vals = vals;
    u64* dst_keys = tmp_keys;
    u32* dst_vals = tmp_vals;

    for (u32 pass = 0; pass < 8; pass++) {
        u32 shift = pass * 8;
        u32 first = (u32)((src_keys[0] >> shift) & 0xff);
        u32 uniform = 1;

        for (u32 b = 0; b < 256; b++) {
            counts[b] = 0;
        }
        for (u32 i = 0; i < n; i++) {
            u32 byte = (u32)((src_keys[i] >> shift) & 0xff);
            counts[byte] = counts[byte] + 1;
            if (byte != first) {
                uniform = 0;
            }
        }

        if (uniform == 0) {
            u32 sum = 0;
            for (u32 b = 0; b < 256; b++) {
                u32 c = counts[b];
                counts[b] = sum;
                sum = sum + c;
            }
            for (u32 i = 0; i < n; i++) {
                u32 byte = (u32)((src_keys[i] >> shift) & 0xff);
                u32 pos = counts[byte];
                dst_keys[pos] = src_keys[i];
                dst_vals[pos] = src_vals[i];
                counts[byte] = pos + 1;
            }

            u64* kswap = src_keys;
            u32* vswap = src_vals;
            src_keys = dst_keys;
            src_vals = dst_vals;
            dst_keys = kswap;
            dst_vals = vswap;
        }
    }

    if (src_keys != keys) {
        for (u32 i = 0; i < n; i++) {
            keys[i] = src_keys[i];
            vals[i] = src_vals[i];
        }
    }
    return(n);
}

fn math_vec_add_i32(u32* a, u32* b, u32* out, u32 n) -> u32 {
    for (u32 i = 0; i < n; i++) {
        out[i] = a[i] + b[i];
    }
    return(n);
}

fn math_vec_sub_i32(u32* a, u32* b, u32* out, u32 n) -> u32 {
    for (u32 i = 0; i < n; i++) {
        out[i] = a[i] - b[i];
    }
    return(n);
}

fn math_vec_scale_i32(u32* a, u32* out, u32 n, u32 scale) -> u32 {
    for (u32 i = 0; i < n; i++) {
        out[i] = a[i] * scale;
    }
    return(n);
}

fn math_vec_relu_i32(u32* a, u32* out, u32 n) -> u32 {
    for (u32 i = 0; i < n; i++) {
        u32 v = a[i];
        if ((v & 0x80000000) != 0) {
            v = 0;
        }
        out[i] = v;
    }
    return(n);
}

// Sign-extend a 32-bit two's-complement value into 64 bits.
fn math_sext32(u32 v) -> u64 {
    u64 x = v;
    if ((v & 0x80000000) != 0) {
        x = x | 0xFFFFFFFF00000000;
    }
    return(x);
}

// Dot product of two i32 vectors, returned as two's-complement i64 in u64.
fn math_vec_dot_i64(u32* a, u32* b, u32 n) -> u64 {
    u64 sum = 0;
    for (u32 i = 0; i < n; i++) {
        sum = sum + (math_sext32(a[i]) * math_sext32(b[i]));
    }
    return(sum);
}

fn math_vec_sum_i64(u32* a, u32 n) -> u64 {
    u64 sum = 0;
    for (u32 i = 0; i < n; i++) {
        sum = sum + math_sext32(a[i]);
    }
    return(sum);
}

fn math_vec_max_i32(u32* a, u32 n, u32* out) -> u32 {
    if (n == 0) {
        return(0);
    }
    u32 best = a[0];
    for (u32 i = 1; i < n; i++) {
        // Signed order as unsigned: flip the sign bit before comparing.
        u32 x = a[i] ^ 0x80000000;
        u32 y = best ^ 0x80000000;
        if (x > y) {
            best = a[i];
        }
    }
    out[0] = best;
    return(1);
}

// out[row] = sum_j mat[row*cols + j] * vec[j], with i32 inputs and i64
// accumulation.  Row-major layout, exactly what C/mmap users expect.
fn math_matvec_i32(u32* mat, u32* vec, u32* out, u32 rows, u32 cols) -> u32 {
    for (u32 r = 0; r < rows; r++) {
        u64 sum = 0;
        u32 base = r * cols;
        for (u32 c = 0; c < cols; c++) {
            sum = sum + (math_sext32(mat[base + c]) * math_sext32(vec[c]));
        }
        out[r] = (u32)sum;
    }
    return(rows);
}
