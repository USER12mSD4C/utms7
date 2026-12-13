sc.false

// In-kernel LZ4 block compressor and decompressor.
// Pure byte operations. Caller owns buffers.

const LZ4_HASH_SIZE = 4096;
const LZ4_MINMATCH = 4;
const LZ4_ACCEL = 1;
const LZ4_MAX_DIST = 65535;

// Static hash table: a 16KB stack array here overflowed 32KB kernel
// stacks on the reclaim->compress call chain. Caller serializes
// (zram compress runs under zr_lock).
i32[4096] lz4_hash_table;
const LZ4_MFLIMIT = 12;

fn lz4_hash(u32 seq) -> u32 {
    // Keep the product in 32-bit arithmetic: the literal is 64-bit, so
    // without the u32 truncation the index explodes past the 4096-entry
    // hash table and corrupts the kernel stack/heap.
    u32 v = seq * 2654435761;
    return(v >> 20);
}

fn lz4_read32(u8* p, i32 off) -> u32 {
    return((u32)p[off] | ((u32)p[off + 1] << 8) | ((u32)p[off + 2] << 16) | ((u32)p[off + 3] << 24));
}

fn lz4_write16(u8* p, i32 off, u32 v) -> u64 {
    p[off] = (u8)(v & 0xff);
    p[off + 1] = (u8)((v >> 8) & 0xff);
    return(0);
}

fn lz4_copy(u8* dst, i32 d, u8* src, i32 s, i32 n) -> u64 {
    for (i32 i = 0; i < n; i++) { dst[d + i] = src[s + i]; }
    return(0);
}

fn lz4_wildcopy(u8* dst, i32 d, u8* src, i32 s, i32 n) -> u64 {
    for (i32 i = 0; i < n; i++) { dst[d + i] = src[s + i]; }
    return(0);
}

export fn lz4_compress(u8* src, i32 src_size, u8* dst, i32 dst_cap) -> i32 {
    if (src_size <= 0 || dst_cap <= 0) { return(0); }
    for (i32 i = 0; i < LZ4_HASH_SIZE; i++) { lz4_hash_table[i] = -1; }

    i32 ip = 0;
    i32 anchor = 0;
    i32 op = 0;
    i32 src_end = src_size;
    i32 src_limit = src_size - LZ4_MFLIMIT;
    i32 dst_end_limit = dst_cap - 5;

    if (src_size < LZ4_MINMATCH + 1) {
        if (dst_cap < src_size + 1 + (src_size / 255)) { return(0); }
        i32 lit = src_size;
        i32 tok = 0;
        if (lit >= 15) { tok = 15 << 4; } else { tok = lit << 4; }
        dst[op] = (u8)tok; op = op + 1;
        if (lit >= 15) { i32 l = lit - 15; while (l >= 255) { dst[op] = 255; op = op + 1; l = l - 255; } dst[op] = (u8)l; op = op + 1; }
        lz4_copy(dst, op, src, 0, lit); op = op + lit;
        return(op);
    }

    ip = 0;
    anchor = 0;
    while (ip <= src_limit) {
        u32 seq = lz4_read32(src, ip);
        u32 h = lz4_hash(seq);
        i32 ref = lz4_hash_table[h];
        lz4_hash_table[h] = ip;
        if (ref >= 0 && (ip - ref) <= LZ4_MAX_DIST && lz4_read32(src, ref) == seq) {
            i32 lit_len = ip - anchor;
            i32 token_pos = op;
            op = op + 1;
            if (op + lit_len + (lit_len / 255) + 2 + 3 > dst_cap) { return(0); }

            if (lit_len >= 15) {
                dst[token_pos] = (u8)(15 << 4);
                i32 l = lit_len - 15;
                while (l >= 255) { dst[op] = 255; op = op + 1; l = l - 255; }
                dst[op] = (u8)l; op = op + 1;
            } else {
                dst[token_pos] = (u8)(lit_len << 4);
            }
            lz4_copy(dst, op, src, anchor, lit_len);
            op = op + lit_len;

            u32 off = (u32)(ip - ref);
            lz4_write16(dst, op, off);
            op = op + 2;

            ip = ip + LZ4_MINMATCH;
            ref = ref + LZ4_MINMATCH;
            while (ip < src_end - 8) {
                if (lz4_read32(src, ref) != lz4_read32(src, ip)) { break; }
                ip = ip + 4; ref = ref + 4;
            }
            while (ip < src_end && src[ref] == src[ip]) { ip = ip + 1; ref = ref + 1; }

            i32 mlen = ip - anchor - lit_len - LZ4_MINMATCH;
            if (mlen >= 15) {
                dst[token_pos] = dst[token_pos] | 15;
                i32 m = mlen - 15;
                while (m >= 255) { dst[op] = 255; op = op + 1; m = m - 255; if (op >= dst_cap) { return(0); } }
                dst[op] = (u8)m; op = op + 1;
            } else {
                dst[token_pos] = dst[token_pos] | (u8)mlen;
            }
            if (op >= dst_cap) { return(0); }
            anchor = ip;
            if (ip > src_limit) { break; }
        } else {
            ip = ip + 1;
        }
    }

    i32 last_lit = src_end - anchor;
    if (last_lit > 0) {
        i32 need = 1 + last_lit + (last_lit / 255);
        if (op + need > dst_cap) { return(0); }
        if (last_lit >= 15) {
            dst[op] = (u8)(15 << 4); op = op + 1;
            i32 l = last_lit - 15;
            while (l >= 255) { dst[op] = 255; op = op + 1; l = l - 255; }
            dst[op] = (u8)l; op = op + 1;
        } else {
            dst[op] = (u8)(last_lit << 4); op = op + 1;
        }
        lz4_copy(dst, op, src, anchor, last_lit);
        op = op + last_lit;
    }
    return(op);
}

export fn lz4_decompress_safe(u8* src, i32 src_size, u8* dst, i32 dst_cap) -> i32 {
    i32 ip = 0;
    i32 op = 0;
    while (ip < src_size) {
        i32 token = (i32)src[ip]; ip = ip + 1;
        i32 lit_len = (token >> 4) & 15;
        if (lit_len == 15) {
            while (ip < src_size) { i32 b = (i32)src[ip]; ip = ip + 1; lit_len = lit_len + b; if (b != 255) { break; } }
        }
        if (op + lit_len > dst_cap || ip + lit_len > src_size) { return(-1); }
        lz4_copy(dst, op, src, ip, lit_len);
        ip = ip + lit_len;
        op = op + lit_len;
        if (ip >= src_size) { break; }

        if (ip + 2 > src_size) { return(-1); }
        i32 off = (i32)src[ip] | ((i32)src[ip + 1] << 8);
        ip = ip + 2;
        if (off <= 0 || off > op) { return(-1); }

        i32 mlen = token & 15;
        if (mlen == 15) {
            while (ip < src_size) { i32 b = (i32)src[ip]; ip = ip + 1; mlen = mlen + b; if (b != 255) { break; } }
        }
        mlen = mlen + LZ4_MINMATCH;
        if (op + mlen > dst_cap) { return(-1); }
        i32 match_pos = op - off;
        for (i32 i = 0; i < mlen; i++) { dst[op + i] = dst[match_pos + i]; }
        op = op + mlen;
    }
    return(op);
}
