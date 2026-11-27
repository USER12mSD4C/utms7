// Wand AI kernels - f16/int quantized math, f32 accum local only.
// No full f32/f64 model buffers. C shim handles syscalls/VFS/copy_from_user.

import "softf32.h";

u32 ai_sf32_from_f16(u16 h) { return sf32_from_f16(h); }
u16 ai_sf32_to_f16(u32 f) { return sf32_to_f16(f); }
u32 ai_sf32_add(u32 a, u32 b) { return sf32_add(a,b); }
u32 ai_sf32_mul(u32 a, u32 b) { return sf32_mul(a,b); }
u32 ai_sf32_sub(u32 a, u32 b) { return sf32_sub(a,b); }
u32 ai_sf32_div(u32 a, u32 b) { return sf32_div(a,b); }
u32 ai_sf32_sqrt(u32 a) { return sf32_sqrt(a); }
u32 ai_sf32_exp(u32 a) { return sf32_exp(a); }
u32 ai_sf32_log(u32 a) { return sf32_log(a); }
u32 ai_sf32_from_i32(i32 v) { return sf32_from_i32(v); }
int ai_sf32_gt(u32 a, u32 b) { return sf32_gt(a,b); }

void ai_gemv_q8_f16_row(i8* W, u16* X, u16* S, u16* O, long n, long m, long gs) {
    long ng = (n + gs - 1) / gs;
    for (long r=0;r<m;r++) {
        u32 acc=0;
        for (long c=0;c<n;c++) {
            u32 scale = sf32_from_f16(S[(u64)r*(u64)ng + (u64)c/(u64)gs]);
            i32 wi = (i32)W[r*n+c];
            u32 wf = sf32_mul(sf32_from_i32(wi), scale);
            acc = sf32_add(acc, sf32_mul(wf, sf32_from_f16(X[c])));
        }
        O[r] = sf32_to_f16(acc);
    }
}

void ai_gemv_q4_f16_row(u8* W, u16* X, u16* S, u16* O, long n, long m, long gs) {
    long ng = (n + gs - 1) / gs;
    for (long r=0;r<m;r++) {
        u32 acc=0;
        for (long c=0;c<n;c++) {
            u32 scale = sf32_from_f16(S[(u64)r*(u64)ng + (u64)c/(u64)gs]);
            u64 idx=(u64)r*(u64)n+(u64)c;
            u8 byte=W[idx/2];
            i32 wi = (idx&1) ? ((i32)(byte>>4)-8) : ((i32)(byte&0xF)-8);
            u32 wf = sf32_mul(sf32_from_i32(wi), scale);
            acc = sf32_add(acc, sf32_mul(wf, sf32_from_f16(X[c])));
        }
        O[r] = sf32_to_f16(acc);
    }
}
