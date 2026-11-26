// Handle-based AI tensor/buffer syscalls for UTMS7.
// Design: f16/int4/int8 weights in persistent kernel buffers; f32 accumulators
// are local/temporary only. No per-op user copy of full model weights.
// Kernel build is -mgeneral-regs-only: f16/f32 conversions are bitwise.
#include "ai_tensor.h"
#include "memory.h"
#include "../../include/string.h"
#include "../../include/print.h"
#include "softf32.h"
#include "vfs.h"

#define AI_MAX_BUFS 256
#define AI_MAX_BUF_BYTES (256u * 1024u * 1024u) /* 256MB per buffer, for now */
#define AI_FILE_CHUNK 4096u

typedef struct {
    u8 used;
    u8 dtype;
    u16 flags;
    u32 refs;
    u64 bytes;      /* logical buffer size */
    void* data;     /* mapped window or full buffer */
    char file_path[128];
    u64 file_off;
    u64 win_off;    /* logical offset of current window */
    u64 win_bytes;  /* bytes currently mapped in data */
} ai_buf_t;

static ai_buf_t g_ai_bufs[AI_MAX_BUFS];
static u32 g_ai_lock;

static inline void ai_lock(void) { while (__sync_lock_test_and_set(&g_ai_lock, 1)) { __asm__ volatile("pause"); } }
static inline void ai_unlock(void) { __sync_lock_release(&g_ai_lock); }

static inline u32 f16_to_f32_bits(u16 h) {
    u32 sign = ((u32)h & 0x8000u) << 16;
    u32 exp  = (h >> 10) & 0x1Fu;
    u32 mant = (u32)h & 0x03FFu;
    u32 f;
    if (exp == 0) {
        if (mant == 0) { f = sign; }
        else {
            exp = 127 - 15 + 1;
            while ((mant & 0x0400u) == 0) { mant <<= 1; exp--; }
            mant &= 0x03FFu;
            f = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        f = sign | 0x7F800000u | (mant << 13);
    } else {
        f = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    }
    return f;
}

static inline u16 f32_bits_to_f16(u32 f) {
    u32 sign = (f >> 16) & 0x8000u;
    u32 exp  = (f >> 23) & 0xFFu;
    u32 mant = f & 0x007FFFFFu;
    if (exp == 0xFFu) {
        if (mant == 0) return (u16)(sign | 0x7C00u);
        return (u16)(sign | 0x7C00u | (mant >> 13) | 1u);
    }
    int ne = (int)exp - 127 + 15;
    if (ne >= 31) return (u16)(sign | 0x7C00u);
    if (ne <= 0) {
        if (ne < -10) return (u16)sign;
        mant |= 0x00800000u;
        u32 shift = (u32)(14 - ne);
        u16 hm = (u16)(mant >> shift);
        if ((mant >> (shift - 1)) & 1u) hm++;
        return (u16)(sign | hm);
    }
    u16 he = (u16)(ne << 10);
    u16 hm = (u16)(mant >> 13);
    if (mant & 0x00001000u) { hm++; if (hm == 0x0400u) { hm = 0; he = (u16)((ne + 1) << 10); if (ne + 1 >= 31) return (u16)(sign | 0x7C00u); } }
    return (u16)(sign | he | (hm & 0x03FFu));
}

/* conversions via softf32 */

static int ai_copy_str(char* dest, const char* src, u64 max) {
    u64 i = 0;
    for (; i < max; i++) {
        char c;
        if (copy_from_user(&c, src + i, 1) != 0) return -1;
        dest[i] = c;
        if (c == 0) return 0;
    }
    dest[max] = 0;
    return 0;
}

static inline int ai_buf_ptr(ai_buf_t* b, u64 off, u64 n, void** out) {
    if (off + n > b->bytes) return -22;
    if (b->flags & AI_BUF_FLAG_WINDOWED) {
        if (off < b->win_off || off + n > b->win_off + b->win_bytes) return -34; /* ERANGE */
        *out = (u8*)b->data + (off - b->win_off);
        return 0;
    }
    *out = (u8*)b->data + off;
    return 0;
}

static int ai_buf_get(u32 h, ai_buf_t** out) {
    if (h == 0 || h > AI_MAX_BUFS) return -1;
    ai_buf_t* b = &g_ai_bufs[h - 1];
    if (!b->used || !b->data) return -1;
    *out = b;
    return 0;
}

static long sys_ai_buf_create(trap_frame_t* f, long bytes, long dtype, long a3, long a4, long a5, long a6) {
    (void)f;(void)a3;(void)a4;(void)a5;(void)a6;
    if (bytes <= 0 || (u64)bytes > AI_MAX_BUF_BYTES) return -22;
    if (dtype != AI_DTYPE_F16 && dtype != AI_DTYPE_I8 && dtype != AI_DTYPE_I4 && dtype != AI_DTYPE_F32) return -22;
    ai_lock();
    int slot = -1;
    for (int i = 0; i < AI_MAX_BUFS; i++) { if (!g_ai_bufs[i].used) { slot = i; break; } }
    if (slot < 0) { ai_unlock(); return -12; }
    g_ai_bufs[slot].used = 1;
    g_ai_bufs[slot].dtype = (u8)dtype;
    g_ai_bufs[slot].flags = 0;
    g_ai_bufs[slot].refs = 1;
    g_ai_bufs[slot].bytes = (u64)bytes;
    g_ai_bufs[slot].data = NULL;
    g_ai_bufs[slot].file_path[0]=0; g_ai_bufs[slot].file_off=0; g_ai_bufs[slot].win_off=0; g_ai_bufs[slot].win_bytes=0;
    ai_unlock();
    void* p = kmalloc((u64)bytes);
    if (!p) { ai_lock(); g_ai_bufs[slot].used = 0; ai_unlock(); return -12; }
    memset(p, 0, (u64)bytes);
    ai_lock(); g_ai_bufs[slot].data = p; g_ai_bufs[slot].win_bytes=(u64)bytes; ai_unlock();
    return (long)(slot + 1);
}

static long sys_ai_buf_destroy(trap_frame_t* f, long h, long a2, long a3, long a4, long a5, long a6) {
    (void)f;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6;
    ai_lock();
    ai_buf_t* b = NULL;
    if (ai_buf_get((u32)h, &b) != 0) { ai_unlock(); return -22; }
    void* p = b->data;
    b->data = NULL; b->used = 0; b->bytes = 0; b->dtype = 0; b->refs = 0; b->flags=0; b->file_path[0]=0; b->win_off=0; b->win_bytes=0;
    ai_unlock();
    kfree(p);
    return 0;
}

static long sys_ai_buf_write(trap_frame_t* f, long h, long off, long src, long n, long a5, long a6) {
    (void)f;(void)a5;(void)a6;
    ai_buf_t* b = NULL; ai_lock(); int rcg = ai_buf_get((u32)h, &b); ai_unlock();
    if (rcg != 0 || n < 0) return -22;
    u64 uoff = (u64)off, un = (u64)n;
    if (uoff + un > b->bytes) return -22;
    return copy_from_user((u8*)b->data + uoff, (void*)src, un) == 0 ? n : -14;
}

static long sys_ai_buf_read(trap_frame_t* f, long h, long off, long dst, long n, long a5, long a6) {
    (void)f;(void)a5;(void)a6;
    ai_buf_t* b = NULL; ai_lock(); int rcg = ai_buf_get((u32)h, &b); ai_unlock();
    if (rcg != 0 || n < 0) return -22;
    u64 uoff = (u64)off, un = (u64)n;
    if (uoff + un > b->bytes) return -22;
    return copy_to_user((void*)dst, (u8*)b->data + uoff, un) == 0 ? n : -14;
}

static long sys_ai_buf_fill_f16(trap_frame_t* f, long h, long n, long bits, long a4, long a5, long a6) {
    (void)f;(void)a4;(void)a5;(void)a6;
    ai_buf_t* b = NULL; ai_lock(); int rcg = ai_buf_get((u32)h, &b); ai_unlock();
    if (rcg != 0 || b->dtype != AI_DTYPE_F16 || n < 0) return -22;
    if ((u64)n * 2 > b->bytes) return -22;
    u16 v = (u16)bits;
    u16* p = (u16*)b->data;
    for (long i = 0; i < n; i++) p[i] = v;
    return n;
}

static long sys_ai_gemm_f16_f32(trap_frame_t* f, long ha, long hb, long ho, long m, long n, long k) {
    (void)f;
    if (m <= 0 || n <= 0 || k <= 0) return -22;
    ai_buf_t *a=NULL,*b=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)ha,&a)||ai_buf_get((u32)hb,&b)||ai_buf_get((u32)ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (a->dtype!=AI_DTYPE_F16||b->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u64 asz=(u64)m*n*2, bsz=(u64)n*k*2, osz=(u64)m*k*2;
    if (asz>a->bytes||bsz>b->bytes||osz>o->bytes) return -22;
    u16* A=(u16*)a->data; u16* B=(u16*)b->data; u16* O=(u16*)o->data;
    for (long i=0;i<m;i++) {
        for (long j=0;j<k;j++) {
            u32 acc = 0;
            for (long p=0;p<n;p++) {
                u32 av = sf32_from_f16(A[i*n+p]);
                u32 bv = sf32_from_f16(B[p*k+j]);
                acc = sf32_add(acc, sf32_mul(av,bv));
            }
            O[i*k+j] = sf32_to_f16(acc);
        }
    }
    return (long)(m*k);
}

static long sys_ai_add_f16(trap_frame_t* f, long ha, long hb, long ho, long n, long a5, long a6) {
    (void)f;(void)a5;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *a=NULL,*b=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)ha,&a)||ai_buf_get((u32)hb,&b)||ai_buf_get((u32)ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (a->dtype!=AI_DTYPE_F16||b->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u64 sz=(u64)n*2; if (sz>a->bytes||sz>b->bytes||sz>o->bytes) return -22;
    for (long i=0;i<n;i++) ((u16*)o->data)[i]=sf32_to_f16(sf32_add(sf32_from_f16(((u16*)a->data)[i]), sf32_from_f16(((u16*)b->data)[i])));
    return n;
}

static long sys_ai_silu_mul_f16(trap_frame_t* f, long hg, long hu, long ho, long n, long a5, long a6) {
    (void)f;(void)a5;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *g=NULL,*u=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)hg,&g)||ai_buf_get((u32)hu,&u)||ai_buf_get((u32)ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (g->dtype!=AI_DTYPE_F16||u->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u64 sz=(u64)n*2; if (sz>g->bytes||sz>u->bytes||sz>o->bytes) return -22;
    const u32 ONE=0x3F800000u;
    for (long i=0;i<n;i++) {
        u32 x=sf32_from_f16(((u16*)g->data)[i]);
        u32 negx = x ^ 0x80000000u;
        u32 sig = sf32_div(ONE, sf32_add(ONE, sf32_exp(negx))); /* 1/(1+exp(-x)) */
        u32 up=sf32_from_f16(((u16*)u->data)[i]);
        ((u16*)o->data)[i]=sf32_to_f16(sf32_mul(sf32_mul(x,sig),up));
    }
    return n;
}

static long sys_ai_rmsnorm_f16(trap_frame_t* f, long hx, long hw, long ho, long n, long eps_bits, long a6) {
    (void)f;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *x=NULL,*w=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)hx,&x)||ai_buf_get((u32)hw,&w)||ai_buf_get((u32)ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (x->dtype!=AI_DTYPE_F16||w->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u64 sz=(u64)n*2; if (sz>x->bytes||sz>w->bytes||sz>o->bytes) return -22;
    u32 ss=0;
    for (long i=0;i<n;i++) { u32 v=sf32_from_f16(((u16*)x->data)[i]); ss=sf32_add(ss,sf32_mul(v,v)); }
    u32 eps = sf32_from_f16((u16)eps_bits);
    u32 mean = sf32_div(ss, sf32_from_i32((i32)n));
    u32 inv = sf32_div(0x3F800000u, sf32_sqrt(sf32_add(mean,eps)));
    for (long i=0;i<n;i++) {
        u32 v=sf32_mul(sf32_from_f16(((u16*)x->data)[i]), sf32_from_f16(((u16*)w->data)[i]));
        ((u16*)o->data)[i]=sf32_to_f16(sf32_mul(v,inv));
    }
    return n;
}

static long sys_ai_softmax_f16(trap_frame_t* f, long hx, long ho, long n, long a4, long a5, long a6) {
    (void)f;(void)a4;(void)a5;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *x=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)hx,&x)||ai_buf_get((u32)ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (x->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u64 sz=(u64)n*2; if (sz>x->bytes||sz>o->bytes) return -22;
    u32 maxv = sf32_from_f16(((u16*)x->data)[0]);
    for (long i=1;i<n;i++) { u32 v=sf32_from_f16(((u16*)x->data)[i]); if(sf32_gt(v,maxv)) maxv=v; }
    u32 sum=0;
    for (long i=0;i<n;i++) { u32 e=sf32_exp(sf32_add(sf32_from_f16(((u16*)x->data)[i]), maxv ^ 0x80000000u)); ((u16*)o->data)[i]=sf32_to_f16(e); sum=sf32_add(sum,e); }
    u32 inv = sum==0 ? 0 : sf32_div(0x3F800000u, sum);
    for (long i=0;i<n;i++) ((u16*)o->data)[i]=sf32_to_f16(sf32_mul(sf32_from_f16(((u16*)o->data)[i]), inv));
    return n;
}

static long sys_ai_emb_f16(trap_frame_t* f, long htbl, long idx, long ho, long dim, long a5, long a6) {
    (void)f;(void)a5;(void)a6;
    if (dim<=0 || idx<0) return -22;
    ai_buf_t *tbl=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)htbl,&tbl)||ai_buf_get((u32)ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (tbl->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u64 off=(u64)idx*(u64)dim*2; u64 sz=(u64)dim*2;
    if (off+sz>tbl->bytes || sz>o->bytes) return -22;
    memcpy(o->data, (u8*)tbl->data+off, sz);
    return dim;
}

static inline int f16_gt(u16 a, u16 b) {
    /* Compare f16 as signed magnitude: handle sign bit. */
    int sa=a>>15, sb=b>>15;
    u16 ma=a&0x7FFF, mb=b&0x7FFF;
    if (sa!=sb) return sa==0; /* positive > negative; -0/+0 edge ok */
    if (sa==0) return ma>mb;
    return ma<mb;
}
static long sys_ai_argmax_f16(trap_frame_t* f, long hx, long n, long uidx, long uval_bits, long a5, long a6) {
    (void)f;(void)a5;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *x=NULL; ai_lock(); if (ai_buf_get((u32)hx,&x)) { ai_unlock(); return -22; } ai_unlock();
    if (x->dtype!=AI_DTYPE_F16 || (u64)n*2>x->bytes) return -22;
    u32 best_i=0; u16 best=((u16*)x->data)[0];
    for (long i=1;i<n;i++) { u16 v=((u16*)x->data)[i]; if(f16_gt(v,best)){best=v;best_i=(u32)i;} }
    if (uidx && copy_to_user((void*)uidx,&best_i,4)!=0) return -14;
    if (uval_bits && copy_to_user((void*)uval_bits,&best,2)!=0) return -14;
    return 0;
}

static long sys_ai_buf_load_file(trap_frame_t* f, long h, long off, long path_ptr, long file_off, long n, long a6) {
    (void)f;(void)a6;
    ai_buf_t* b=NULL; ai_lock(); int rcg=ai_buf_get((u32)h,&b); ai_unlock();
    if (rcg!=0 || n<=0) return -22;
    if ((u64)off + (u64)n > b->bytes) return -22;
    char path[256];
    if (ai_copy_str(path, (const char*)path_ptr, 255) != 0) return -14;
    vfs_node_t* node = vfs_open(path, 0, 0);
    if (!node) return -2;
    u64 pos = (u64)file_off;
    u64 left = (u64)n;
    u8* dst = (u8*)b->data + (u64)off;
    while (left > 0) {
        u64 chunk = left > 4096 ? 4096 : left;
        int r = vfs_read(node, dst, chunk, pos);
        if (r <= 0) { vfs_close(node); return -5; }
        dst += (u64)r; pos += (u64)r; left -= (u64)r;
        if ((u64)r < chunk) break;
    }
    vfs_close(node);
    return (long)((u64)n - left);
}

static long sys_ai_buf_info(trap_frame_t* f, long h, long ubytes, long udtype, long a4, long a5, long a6) {
    (void)f;(void)a4;(void)a5;(void)a6;
    ai_buf_t* b=NULL; ai_lock(); int rcg=ai_buf_get((u32)h,&b); ai_unlock();
    if (rcg!=0) return -22;
    u64 bytes=b->bytes; u32 dtype=b->dtype;
    if (ubytes && copy_to_user((void*)ubytes,&bytes,8)!=0) return -14;
    if (udtype && copy_to_user((void*)udtype,&dtype,4)!=0) return -14;
    return 0;
}

/* Quantized GEMV: W is int8 or int4 packed, x is f16, out is f16. f32 accum local.
 * Layout: W[row*n + col], row-major. scale buffer: f16 per group (group_size). */
static long sys_ai_gemv_q8_f16(trap_frame_t* f, long hw, long hx, long hs, long ho, long n, long m) {
    (void)f;
    if (n<=0||m<=0) return -22;
    ai_buf_t *w=NULL,*x=NULL,*sc=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)hw,&w)||ai_buf_get((u32)hx,&x)||ai_buf_get((u32)hs,&sc)||ai_buf_get((u32)ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (w->dtype!=AI_DTYPE_I8||x->dtype!=AI_DTYPE_F16||sc->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u64 wsz=(u64)m*n; if (wsz>w->bytes) return -22;
    if ((u64)n*2>x->bytes || (u64)m*2>o->bytes) return -22;
    i8* W=(i8*)w->data; u16* X=(u16*)x->data; u16* S=(u16*)sc->data; u16* O=(u16*)o->data;
    u32 groups = (u32)((sc->bytes/2) < (u64)m ? (sc->bytes/2) : (u64)m);
    for (long r=0;r<m;r++) {
        u32 acc=0;
        for (long c=0;c<n;c++) {
            i32 wi = (i32)W[r*n+c];
            u32 wf = sf32_from_i32(wi);
            acc = sf32_add(acc, sf32_mul(wf, sf32_from_f16(X[c])));
        }
        u32 scale = groups ? sf32_from_f16(S[r < groups ? r : groups-1]) : 0x3F800000u;
        O[r]=sf32_to_f16(sf32_mul(acc, scale));
    }
    return m;
}

static long sys_ai_gemv_q4_f16(trap_frame_t* f, long hw, long hx, long hs, long ho, long n, long m) {
    (void)f;
    if (n<=0||m<=0) return -22;
    ai_buf_t *w=NULL,*x=NULL,*sc=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)hw,&w)||ai_buf_get((u32)hx,&x)||ai_buf_get((u32)hs,&sc)||ai_buf_get((u32)ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (w->dtype!=AI_DTYPE_I4||x->dtype!=AI_DTYPE_F16||sc->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u64 wsz=((u64)m*n + 1)/2; if (wsz>w->bytes) return -22;
    if ((u64)n*2>x->bytes || (u64)m*2>o->bytes) return -22;
    u8* W=(u8*)w->data; u16* X=(u16*)x->data; u16* S=(u16*)sc->data; u16* O=(u16*)o->data;
    u32 groups = (u32)((sc->bytes/2) < (u64)m ? (sc->bytes/2) : (u64)m);
    for (long r=0;r<m;r++) {
        u32 acc=0;
        for (long c=0;c<n;c++) {
            u64 idx=(u64)r*n+c;
            u8 byte=W[idx/2];
            i32 wi = (idx&1) ? ((i32)(byte>>4)-8) : ((i32)(byte&0xF)-8);
            acc = sf32_add(acc, sf32_mul(sf32_from_i32(wi), sf32_from_f16(X[c])));
        }
        u32 scale = groups ? sf32_from_f16(S[r < groups ? r : groups-1]) : 0x3F800000u;
        O[r]=sf32_to_f16(sf32_mul(acc, scale));
    }
    return m;
}

/* Grouped-scale GEMV for 4B-quantized weights: scale per group along K/N dimension.
 * gs = group size (e.g. 32/64/128). scales layout: [m, ceil(n/gs)] f16. */
static long sys_ai_gemv_q8_f16_gs(trap_frame_t* f, long hw, long hx, long hs, long ho, long n, long m_gs) {
    (void)f;
    long m = m_gs & 0xFFFFFFFFL;
    long gs = (m_gs >> 32) & 0xFFFFFFFFL;
    if (n<=0||m<=0||gs<=0) return -22;
    ai_buf_t *w=NULL,*x=NULL,*sc=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)hw,&w)||ai_buf_get((u32)hx,&x)||ai_buf_get((u32)hs,&sc)||ai_buf_get((u32)ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (w->dtype!=AI_DTYPE_I8||x->dtype!=AI_DTYPE_F16||sc->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u64 wsz=(u64)m*n; if (wsz>w->bytes) return -22;
    u32 ng=(u32)((n+gs-1)/gs);
    if ((u64)m*ng*2 > sc->bytes) return -22;
    if ((u64)n*2>x->bytes || (u64)m*2>o->bytes) return -22;
    i8* W=(i8*)w->data; u16* X=(u16*)x->data; u16* S=(u16*)sc->data; u16* O=(u16*)o->data;
    for (long r=0;r<m;r++) {
        u32 acc=0;
        for (long c=0;c<n;c++) {
            u32 scale = sf32_from_f16(S[(u64)r*ng + (u64)c/(u64)gs]);
            i32 wi=(i32)W[r*n+c];
            u32 wf = sf32_mul(sf32_from_i32(wi), scale);
            acc = sf32_add(acc, sf32_mul(wf, sf32_from_f16(X[c])));
        }
        O[r]=sf32_to_f16(acc);
    }
    return m;
}

static long sys_ai_gemv_q4_f16_gs(trap_frame_t* f, long hw, long hx, long hs, long ho, long n, long m_gs) {
    (void)f;
    long m = m_gs & 0xFFFFFFFFL;
    long gs = (m_gs >> 32) & 0xFFFFFFFFL;
    if (n<=0||m<=0||gs<=0) return -22;
    ai_buf_t *w=NULL,*x=NULL,*sc=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)hw,&w)||ai_buf_get((u32)hx,&x)||ai_buf_get((u32)hs,&sc)||ai_buf_get((u32)ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (w->dtype!=AI_DTYPE_I4||x->dtype!=AI_DTYPE_F16||sc->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u64 wsz=((u64)m*n + 1)/2; if (wsz>w->bytes) return -22;
    u32 ng=(u32)((n+gs-1)/gs);
    if ((u64)m*ng*2 > sc->bytes) return -22;
    if ((u64)n*2>x->bytes || (u64)m*2>o->bytes) return -22;
    u8* W=(u8*)w->data; u16* X=(u16*)x->data; u16* S=(u16*)sc->data; u16* O=(u16*)o->data;
    for (long r=0;r<m;r++) {
        u32 acc=0;
        for (long c=0;c<n;c++) {
            u32 scale = sf32_from_f16(S[(u64)r*ng + (u64)c/(u64)gs]);
            u64 idx=(u64)r*n+c; u8 byte=W[idx/2];
            i32 wi = (idx&1) ? ((i32)(byte>>4)-8) : ((i32)(byte&0xF)-8);
            u32 wf = sf32_mul(sf32_from_i32(wi), scale);
            acc = sf32_add(acc, sf32_mul(wf, sf32_from_f16(X[c])));
        }
        O[r]=sf32_to_f16(acc);
    }
    return m;
}

static void sf32_sincos(u32 a, u32* so, u32* co) {
    /* range reduce to [-pi,pi] */
    const u32 PI=0x40490FDBu, TWO_PI=0x40C90FDBu, HALF_PI=0x3FC90FDBu;
    u32 sign_s=0, sign_c=0;
    /* normalize by subtracting/adding 2pi */
    while (sf32_gt(a, PI)) a = sf32_sub(a, TWO_PI);
    u32 neg_pi = PI ^ 0x80000000u;
    while (sf32_lt(a, neg_pi)) a = sf32_add(a, TWO_PI);
    if (a & 0x80000000u) { sign_s ^= 0x80000000u; sign_c ^= 0; a ^= 0x80000000u; }
    if (sf32_gt(a, HALF_PI)) { /* sin(pi-x)=sin, cos(pi-x)=-cos */ a = sf32_sub(PI, a); sign_c ^= 0x80000000u; }
    /* Taylor: sin x = x - x^3/6 + x^5/120 - x^7/5040, cos x = 1 - x^2/2 + x^4/24 - x^6/720 */
    u32 x2=sf32_mul(a,a), x3=sf32_mul(x2,a), x4=sf32_mul(x2,x2), x5=sf32_mul(x4,a), x6=sf32_mul(x4,x2), x7=sf32_mul(x6,a);
    u32 s = a;
    s = sf32_add(s, sf32_mul(x3, 0xBE2AAAABu)); /* -1/6 */
    s = sf32_add(s, sf32_mul(x5, 0x3C088889u)); /* 1/120 */
    s = sf32_add(s, sf32_mul(x7, 0xB9500D01u)); /* -1/5040 */
    u32 c = 0x3F800000u;
    c = sf32_add(c, sf32_mul(x2, 0xBF000000u)); /* -1/2 */
    c = sf32_add(c, sf32_mul(x4, 0x3D2AAAABu)); /* 1/24 */
    c = sf32_add(c, sf32_mul(x6, 0xBAB60B61u)); /* -1/720 */
    *so = s ^ sign_s; *co = c ^ sign_c;
}

static long sys_ai_rope_f16(trap_frame_t* f, long hx, long ho, long n, long pos, long theta_bits, long a6) {
    (void)f;(void)a6;
    if (n<=0 || (n%2)!=0) return -22;
    ai_buf_t *x=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)hx,&x)||ai_buf_get((u32)ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (x->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    if ((u64)n*2>x->bytes || (u64)n*2>o->bytes) return -22;
    u16* X=(u16*)x->data; u16* O=(u16*)o->data;
    u32 theta = theta_bits ? sf32_from_f16((u16)theta_bits) : 0x461C4000u; /* 10000 */
    u32 ln_theta = sf32_log(theta);
    for (long i=0;i<n;i+=2) {
        u32 idxf = sf32_div(sf32_from_i32((i32)i), sf32_from_i32((i32)n));
        u32 freq = sf32_exp(sf32_mul(idxf, ln_theta));
        u32 angle = sf32_mul(sf32_from_i32((i32)pos), sf32_div(0x3F800000u, freq));
        u32 sin_a, cos_a; sf32_sincos(angle, &sin_a, &cos_a);
        u32 x0=sf32_from_f16(X[i]), x1=sf32_from_f16(X[i+1]);
        O[i]   = sf32_to_f16(sf32_sub(sf32_mul(x0,cos_a), sf32_mul(x1,sin_a)));
        O[i+1] = sf32_to_f16(sf32_add(sf32_mul(x0,sin_a), sf32_mul(x1,cos_a)));
    }
    return n;
}

static long sys_ai_rope_f16_inplace(trap_frame_t* f, long hx, long n, long pos, long theta_bits, long a5, long a6) {
    (void)a5;(void)a6;
    return sys_ai_rope_f16(f, hx, hx, n, pos, theta_bits, 0);
}

static long sys_ai_cross_entropy_f16(trap_frame_t* f, long hlogits, long target, long n, long hloss, long hgrad, long a6) {
    (void)f;(void)a6;
    if (n<=0 || target<0 || target>=n) return -22;
    ai_buf_t *lg=NULL,*lo=NULL,*gr=NULL; ai_lock();
    if (ai_buf_get((u32)hlogits,&lg)) { ai_unlock(); return -22; }
    if (hloss && ai_buf_get((u32)hloss,&lo)) { ai_unlock(); return -22; }
    if (hgrad && ai_buf_get((u32)hgrad,&gr)) { ai_unlock(); return -22; }
    ai_unlock();
    if (lg->dtype!=AI_DTYPE_F16 || (u64)n*2>lg->bytes) return -22;
    if (hloss && (lo->dtype!=AI_DTYPE_F16 || lo->bytes<2)) return -22;
    if (hgrad && (gr->dtype!=AI_DTYPE_F16 || (u64)n*2>gr->bytes)) return -22;
    u16* L=(u16*)lg->data;
    u32 maxv=sf32_from_f16(L[0]);
    for (long i=1;i<n;i++){ u32 v=sf32_from_f16(L[i]); if(sf32_gt(v,maxv)) maxv=v; }
    u32 sum=0;
    for (long i=0;i<n;i++){ sum=sf32_add(sum,sf32_exp(sf32_sub(sf32_from_f16(L[i]),maxv))); }
    u32 logsum = sf32_add(maxv, sf32_log(sum));
    u32 lt = sf32_from_f16(L[target]);
    u32 loss = sf32_sub(logsum, lt); /* -log softmax(target) */
    if (hloss) ((u16*)lo->data)[0]=sf32_to_f16(loss);
    if (hgrad) {
        u32 inv_sum = sf32_div(0x3F800000u, sum);
        for (long i=0;i<n;i++) {
            u32 p = sf32_mul(sf32_exp(sf32_sub(sf32_from_f16(L[i]),maxv)), inv_sum);
            if (i==target) p = sf32_sub(p, 0x3F800000u);
            ((u16*)gr->data)[i]=sf32_to_f16(p);
        }
    }
    return 0;
}

static long sys_ai_adam_step_f16(trap_frame_t* f, long hw, long hg, long hm, long hv, long n, long lr_bits) {
    (void)f;
    /* Adam step with local f32 accumulators only. m/v are f16 buffers (small/statistical),
     * weights/grad f16. No full-model f32 arrays. */
    if (n<=0) return -22;
    ai_buf_t *w=NULL,*g=NULL,*m=NULL,*v=NULL; ai_lock();
    if (ai_buf_get((u32)hw,&w)||ai_buf_get((u32)hg,&g)||ai_buf_get((u32)hm,&m)||ai_buf_get((u32)hv,&v)) { ai_unlock(); return -22; }
    ai_unlock();
    if (w->dtype!=AI_DTYPE_F16||g->dtype!=AI_DTYPE_F16||m->dtype!=AI_DTYPE_F16||v->dtype!=AI_DTYPE_F16) return -22;
    if ((u64)n*2>w->bytes||(u64)n*2>g->bytes||(u64)n*2>m->bytes||(u64)n*2>v->bytes) return -22;
    u16 *W=(u16*)w->data,*G=(u16*)g->data,*M=(u16*)m->data,*V=(u16*)v->data;
    u32 lr = lr_bits ? sf32_from_f16((u16)lr_bits) : 0x38D1B717u; /* ~1e-4 */
    const u32 b1=0x3F666666u, b1c=0x3DCCCCCDu; /* 0.9, 0.1 */
    const u32 b2=0x3F7FBE77u, b2c=0x3A83126Fu; /* 0.999, 0.001 */
    const u32 eps=0x322BCC77u; /* 1e-8 */
    /* bias-corrected first step (t=1) approximation: m_hat=m/0.1, v_hat=v/0.001 */
    const u32 inv_b1c=0x41200000u; /* 10 */
    const u32 inv_b2c=0x447A0000u; /* 1000 */
    for (long i=0;i<n;i++) {
        u32 gi=sf32_from_f16(G[i]);
        u32 mi=sf32_add(sf32_mul(b1,sf32_from_f16(M[i])), sf32_mul(b1c,gi));
        u32 gi2=sf32_mul(gi,gi);
        u32 vi=sf32_add(sf32_mul(b2,sf32_from_f16(V[i])), sf32_mul(b2c,gi2));
        M[i]=sf32_to_f16(mi); V[i]=sf32_to_f16(vi);
        u32 m_hat = sf32_mul(mi, inv_b1c);
        u32 v_hat = sf32_mul(vi, inv_b2c);
        u32 denom=sf32_add(sf32_sqrt(v_hat), eps);
        u32 step=sf32_mul(lr, sf32_div(m_hat,denom));
        W[i]=sf32_to_f16(sf32_sub(sf32_from_f16(W[i]), step));
    }
    return n;
}

static long sys_ai_kv_copy_f16(trap_frame_t* f, long hdst, long hsrc, long dst_off, long src_off, long n, long a6) {
    (void)f;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *d=NULL,*s=NULL; ai_lock();
    if (ai_buf_get((u32)hdst,&d)||ai_buf_get((u32)hsrc,&s)) { ai_unlock(); return -22; }
    ai_unlock();
    if (d->dtype!=AI_DTYPE_F16||s->dtype!=AI_DTYPE_F16) return -22;
    u64 bytes=(u64)n*2;
    if ((u64)dst_off+bytes>d->bytes || (u64)src_off+bytes>s->bytes) return -22;
    memcpy((u8*)d->data+dst_off, (u8*)s->data+src_off, bytes);
    return n;
}

/* File-backed grouped-scale GEMV for HDD-sized 4B quantized weights.
 * Reads weight rows from file in chunks; no full weight buffer in RAM.
 * path_ptr: user path, file_off: bytes offset to weights, scales in hs buffer. */
static long sys_ai_gemv_q8_f16_gs_file(trap_frame_t* f, long path_ptr, long file_off, long hx, long hs_ho, long n, long m_gs) {
    (void)f;
    long m = m_gs & 0xFFFFFFFFL;
    long gs = (m_gs >> 32) & 0xFFFFFFFFL;
    u32 hs = (u32)(hs_ho & 0xFFFFFFFFu);
    u32 ho = (u32)(((u64)hs_ho >> 32) & 0xFFFFFFFFu);
    if (n<=0||m<=0||gs<=0) return -22;
    ai_buf_t *x=NULL,*sc=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)hx,&x)||ai_buf_get(hs,&sc)||ai_buf_get(ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (x->dtype!=AI_DTYPE_F16||sc->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u32 ng=(u32)((n+gs-1)/gs);
    if ((u64)n*2>x->bytes||(u64)m*2>o->bytes||(u64)m*ng*2>sc->bytes) return -22;
    char path[256]; if (ai_copy_str(path,(const char*)path_ptr,255)!=0) return -14;
    vfs_node_t* node=vfs_open(path,0,0); if(!node) return -2;
    u16* X=(u16*)x->data; u16* S=(u16*)sc->data; u16* O=(u16*)o->data;
    u8 rowbuf[4096];
    for (long r=0;r<m;r++) {
        u32 acc=0;
        u64 row_base=(u64)file_off + (u64)r*(u64)n;
        long c=0;
        while (c<n) {
            long chunk = n-c; if (chunk > (long)sizeof(rowbuf)) chunk = (long)sizeof(rowbuf);
            int rd = vfs_read(node, rowbuf, (u64)chunk, row_base + (u64)c);
            if (rd <= 0) { vfs_close(node); return -5; }
            for (int i=0;i<rd;i++,c++) {
                u32 scale = sf32_from_f16(S[(u64)r*ng + (u64)c/(u64)gs]);
                i32 wi=(i32)(i8)rowbuf[i];
                u32 wf = sf32_mul(sf32_from_i32(wi), scale);
                acc = sf32_add(acc, sf32_mul(wf, sf32_from_f16(X[c])));
            }
        }
        O[r]=sf32_to_f16(acc);
    }
    vfs_close(node);
    return m;
}

static long sys_ai_gemv_q4_f16_gs_file(trap_frame_t* f, long path_ptr, long file_off, long hx, long hs_ho, long n, long m_gs) {
    (void)f;
    long m = m_gs & 0xFFFFFFFFL;
    long gs = (m_gs >> 32) & 0xFFFFFFFFL;
    u32 hs = (u32)(hs_ho & 0xFFFFFFFFu);
    u32 ho = (u32)(((u64)hs_ho >> 32) & 0xFFFFFFFFu);
    if (n<=0||m<=0||gs<=0) return -22;
    ai_buf_t *x=NULL,*sc=NULL,*o=NULL; ai_lock();
    if (ai_buf_get((u32)hx,&x)||ai_buf_get(hs,&sc)||ai_buf_get(ho,&o)) { ai_unlock(); return -22; }
    ai_unlock();
    if (x->dtype!=AI_DTYPE_F16||sc->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16) return -22;
    u32 ng=(u32)((n+gs-1)/gs);
    if ((u64)n*2>x->bytes||(u64)m*2>o->bytes||(u64)m*ng*2>sc->bytes) return -22;
    char path[256]; if (ai_copy_str(path,(const char*)path_ptr,255)!=0) return -14;
    vfs_node_t* node=vfs_open(path,0,0); if(!node) return -2;
    u16* X=(u16*)x->data; u16* S=(u16*)sc->data; u16* O=(u16*)o->data;
    u8 rowbuf[4096];
    for (long r=0;r<m;r++) {
        u32 acc=0; long c=0;
        while (c<n) {
            long bytes_need=((n-c)+1)/2; if(bytes_need>(long)sizeof(rowbuf)) bytes_need=sizeof(rowbuf);
            u64 roff=(u64)file_off + ((u64)r*(u64)n + (u64)c)/2;
            int rd=vfs_read(node,rowbuf,(u64)bytes_need,roff);
            if(rd<=0){vfs_close(node); return -5;}
            for(int bi=0; bi<rd && c<n; bi++){
                u8 byte=rowbuf[bi];
                int start_nib = ((c&1)?1:0);
                for(int nib=start_nib;nib<2 && c<n;nib++,c++){
                    i32 wi = nib ? ((i32)(byte>>4)-8) : ((i32)(byte&0xF)-8);
                    u32 scale=sf32_from_f16(S[(u64)r*ng + (u64)c/(u64)gs]);
                    acc=sf32_add(acc,sf32_mul(sf32_mul(sf32_from_i32(wi),scale), sf32_from_f16(X[c])));
                }
            }
        }
        O[r]=sf32_to_f16(acc);
    }
    vfs_close(node); return m;
}

/* Attach file region to a buffer handle for paged/windowed access to huge models.
 * Buffer becomes a window cache: data holds win_bytes at win_off. */
static long sys_ai_buf_attach_file(trap_frame_t* f, long h, long path_ptr, long file_off, long win_bytes, long a5, long a6) {
    (void)f;(void)a5;(void)a6;
    ai_buf_t* b=NULL; ai_lock(); int rcg=ai_buf_get((u32)h,&b); ai_unlock();
    if (rcg!=0) return -22;
    char path[128]; if (ai_copy_str(path,(const char*)path_ptr,127)!=0) return -14;
    if (win_bytes<=0 || (u64)win_bytes>AI_MAX_BUF_BYTES) return -22;
    void* p=kmalloc((u64)win_bytes); if(!p) return -12;
    memset(p,0,(u64)win_bytes);
    vfs_node_t* node=vfs_open(path,0,0); if(!node){kfree(p); return -2;}
    u64 got=0; while(got<(u64)win_bytes){ u64 ch=(u64)win_bytes-got; if(ch>4096) ch=4096; int rd=vfs_read(node,(u8*)p+got,ch,(u64)file_off+got); if(rd<=0) break; got+=(u64)rd; if((u64)rd<ch) break; }
    vfs_close(node);
    ai_lock();
    if (b->data) kfree(b->data);
    b->data=p; b->flags|=AI_BUF_FLAG_FILEBACKED|AI_BUF_FLAG_WINDOWED;
    strncpy(b->file_path,path,127); b->file_path[127]=0;
    b->file_off=(u64)file_off; b->win_off=0; b->win_bytes=(u64)win_bytes;
    if (b->bytes < (u64)win_bytes) b->bytes=(u64)win_bytes;
    ai_unlock();
    return (long)got;
}

/* Move window inside file-backed buffer; reloads data. */
static long sys_ai_buf_set_window(trap_frame_t* f, long h, long win_off, long win_bytes, long a4, long a5, long a6) {
    (void)f;(void)a4;(void)a5;(void)a6;
    ai_buf_t* b=NULL; ai_lock(); int rcg=ai_buf_get((u32)h,&b); ai_unlock();
    if (rcg!=0 || !(b->flags&AI_BUF_FLAG_FILEBACKED)) return -22;
    if (win_bytes<=0 || (u64)win_bytes>AI_MAX_BUF_BYTES) return -22;
    void* p=kmalloc((u64)win_bytes); if(!p) return -12;
    memset(p,0,(u64)win_bytes);
    vfs_node_t* node=vfs_open(b->file_path,0,0); if(!node){kfree(p); return -2;}
    u64 got=0; u64 foff=b->file_off+(u64)win_off;
    while(got<(u64)win_bytes){ u64 ch=(u64)win_bytes-got; if(ch>4096) ch=4096; int rd=vfs_read(node,(u8*)p+got,ch,foff+got); if(rd<=0) break; got+=(u64)rd; if((u64)rd<ch) break; }
    vfs_close(node);
    ai_lock();
    if (b->data) kfree(b->data);
    b->data=p; b->win_off=(u64)win_off; b->win_bytes=(u64)win_bytes;
    ai_unlock();
    return (long)got;
}

static long sys_ai_buf_copy(trap_frame_t* f, long hdst, long dst_off, long hsrc, long src_off, long n, long a6) {
    (void)f;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *d=NULL,*s=NULL; ai_lock();
    if (ai_buf_get((u32)hdst,&d)||ai_buf_get((u32)hsrc,&s)) { ai_unlock(); return -22; }
    ai_unlock();
    if ((u64)dst_off+(u64)n>d->bytes || (u64)src_off+(u64)n>s->bytes) return -22;
    memcpy((u8*)d->data+dst_off,(u8*)s->data+src_off,(u64)n);
    return n;
}

static long sys_ai_grad_accum_f16(trap_frame_t* f, long hdst, long hsrc, long n, long a4, long a5, long a6) {
    (void)f;(void)a4;(void)a5;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *d=NULL,*s=NULL; ai_lock();
    if (ai_buf_get((u32)hdst,&d)||ai_buf_get((u32)hsrc,&s)) { ai_unlock(); return -22; }
    ai_unlock();
    if (d->dtype!=AI_DTYPE_F16||s->dtype!=AI_DTYPE_F16) return -22;
    if ((u64)n*2>d->bytes||(u64)n*2>s->bytes) return -22;
    u16* D=(u16*)d->data; u16* S=(u16*)s->data;
    for(long i=0;i<n;i++) D[i]=sf32_to_f16(sf32_add(sf32_from_f16(D[i]),sf32_from_f16(S[i])));
    return n;
}

static long sys_ai_sgd_step_f16(trap_frame_t* f, long hw, long hg, long n, long lr_bits, long a5, long a6) {
    (void)f;(void)a5;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *w=NULL,*g=NULL; ai_lock();
    if (ai_buf_get((u32)hw,&w)||ai_buf_get((u32)hg,&g)) { ai_unlock(); return -22; }
    ai_unlock();
    if (w->dtype!=AI_DTYPE_F16||g->dtype!=AI_DTYPE_F16) return -22;
    if ((u64)n*2>w->bytes||(u64)n*2>g->bytes) return -22;
    u32 lr = lr_bits ? sf32_from_f16((u16)lr_bits) : 0x38D1B717u;
    u16* W=(u16*)w->data; u16* G=(u16*)g->data;
    for(long i=0;i<n;i++) W[i]=sf32_to_f16(sf32_sub(sf32_from_f16(W[i]), sf32_mul(lr,sf32_from_f16(G[i]))));
    return n;
}

/* SNN LIF step for n neurons. All f16 buffers.
 * hv: membrane [n], hspike_in not used directly here; hI: input current [n], hspike_out: [n] 0/1.
 * params bits packed in a4: [leak_f16|thresh_f16|reset_f16|vrest_f16] as 4x16 in longs? Simplified:
 * a4=leak_bits|(thresh_bits<<16), a5=reset_bits|(vrest_bits<<16) */
static long sys_ai_snn_lif_step_f16(trap_frame_t* f, long hv, long hI, long hspike_out, long n, long p1, long p2) {
    (void)f;
    if (n<=0) return -22;
    ai_buf_t *v=NULL,*I=NULL,*so=NULL; ai_lock();
    if (ai_buf_get((u32)hv,&v)||ai_buf_get((u32)hI,&I)||ai_buf_get((u32)hspike_out,&so)) { ai_unlock(); return -22; }
    ai_unlock();
    if (v->dtype!=AI_DTYPE_F16||I->dtype!=AI_DTYPE_F16||so->dtype!=AI_DTYPE_F16) return -22;
    if ((u64)n*2>v->bytes||(u64)n*2>I->bytes||(u64)n*2>so->bytes) return -22;
    u32 leak=sf32_from_f16((u16)(p1&0xFFFF)), thresh=sf32_from_f16((u16)((p1>>16)&0xFFFF));
    u32 reset=sf32_from_f16((u16)(p2&0xFFFF)), vrest=sf32_from_f16((u16)((p2>>16)&0xFFFF));
    if (leak==0) leak=0x3F666666u; /* 0.9 */
    if (thresh==0) thresh=0x3F800000u;
    u16* V=(u16*)v->data; u16* IN=(u16*)I->data; u16* SO=(u16*)so->data;
    for(long i=0;i<n;i++){
        u32 vv=sf32_add(sf32_mul(leak,sf32_sub(sf32_from_f16(V[i]),vrest)), sf32_add(vrest,sf32_from_f16(IN[i])));
        if (sf32_gt(vv,thresh) || !(sf32_gt(thresh,vv) || sf32_gt(vv,thresh))) { SO[i]=sf32_to_f16(0x3F800000u); V[i]=sf32_to_f16(reset); }
        else { SO[i]=0; V[i]=sf32_to_f16(vv); }
    }
    return n;
}

static long sys_ai_snn_encode_rate_f16(trap_frame_t* f, long hin, long hout, long n, long scale_bits, long seed, long a6) {
    (void)f;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *in=NULL,*out=NULL; ai_lock();
    if (ai_buf_get((u32)hin,&in)||ai_buf_get((u32)hout,&out)) { ai_unlock(); return -22; }
    ai_unlock();
    if (in->dtype!=AI_DTYPE_F16||out->dtype!=AI_DTYPE_F16) return -22;
    if ((u64)n*2>in->bytes||(u64)n*2>out->bytes) return -22;
    u32 scale = scale_bits ? sf32_from_f16((u16)scale_bits) : 0x3F800000u;
    u32 s=(u32)seed? (u32)seed:1u;
    u16* I=(u16*)in->data; u16* O=(u16*)out->data;
    for(long i=0;i<n;i++){
        s = s*1664525u+1013904223u;
        u32 rnd = (s>>8) | 0x3F800000u; /* [1,2) */
        u32 r01 = sf32_sub(rnd,0x3F800000u);
        u32 p = sf32_mul(sf32_from_f16(I[i]), scale);
        O[i] = sf32_gt(p,r01) ? 0x3C00u : 0; /* f16 1.0 */
    }
    return n;
}

static inline u32 sf32_tanh_approx(u32 x) {
    /* tanh(x) = 2*sigmoid(2x)-1, sigmoid approx */
    u32 two_x = sf32_mul(0x40000000u, x);
    u32 ax = two_x & 0x7FFFFFFFu;
    u32 sig;
    if (sf32_gt(ax, 0x40A00000u)) sig = (two_x>>31)?0:0x3F800000u;
    else {
        u32 e = sf32_exp((two_x>>31)?two_x:(two_x^0x80000000u));
        sig = (two_x>>31) ? sf32_div(e, sf32_add(0x3F800000u,e)) : sf32_div(0x3F800000u, sf32_add(0x3F800000u,e));
    }
    return sf32_sub(sf32_mul(0x40000000u,sig), 0x3F800000u);
}
static inline u32 sf32_sigmoid_approx(u32 x) {
    u32 ax = x & 0x7FFFFFFFu;
    if (sf32_gt(ax, 0x40A00000u)) return (x>>31)?0:0x3F800000u;
    u32 e = sf32_exp((x>>31)?x:(x^0x80000000u));
    return (x>>31) ? sf32_div(e, sf32_add(0x3F800000u,e)) : sf32_div(0x3F800000u, sf32_add(0x3F800000u,e));
}

static long sys_ai_tanh_f16(trap_frame_t* f, long hx, long ho, long n, long a4, long a5, long a6) {
    (void)f;(void)a4;(void)a5;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *x=NULL,*o=NULL; ai_lock(); if(ai_buf_get((u32)hx,&x)||ai_buf_get((u32)ho,&o)){ai_unlock(); return -22;} ai_unlock();
    if(x->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16||(u64)n*2>x->bytes||(u64)n*2>o->bytes) return -22;
    u16* X=(u16*)x->data; u16* O=(u16*)o->data;
    for(long i=0;i<n;i++) O[i]=sf32_to_f16(sf32_tanh_approx(sf32_from_f16(X[i])));
    return n;
}
static long sys_ai_sigmoid_f16(trap_frame_t* f, long hx, long ho, long n, long a4, long a5, long a6) {
    (void)f;(void)a4;(void)a5;(void)a6;
    if (n<=0) return -22;
    ai_buf_t *x=NULL,*o=NULL; ai_lock(); if(ai_buf_get((u32)hx,&x)||ai_buf_get((u32)ho,&o)){ai_unlock(); return -22;} ai_unlock();
    if(x->dtype!=AI_DTYPE_F16||o->dtype!=AI_DTYPE_F16||(u64)n*2>x->bytes||(u64)n*2>o->bytes) return -22;
    u16* X=(u16*)x->data; u16* O=(u16*)o->data;
    for(long i=0;i<n;i++) O[i]=sf32_to_f16(sf32_sigmoid_approx(sf32_from_f16(X[i])));
    return n;
}

/* LSTM step: buffers x[ni], h[nh], c[nh], W[4*nh,ni], U[4*nh,nh], b[4*nh], ho[nh], co[nh]
 * args: hx,hh,hc,hw,hu_hb=(hu|(hb<<32)? no - use packed). Simplify: use syscall args as handles packed.
 * a1=hx, a2=hh_hc, a3=hw_hu, a4=hb_ho, a5=co_n (co|(n<<32)), a6=ni_nh (ni|(nh<<32)) */
static long sys_ai_lstm_step_f16(trap_frame_t* f, long hx, long hh_hc, long hw_hu, long hb_ho, long hco_n, long ni_nh) {
    (void)f;
    u32 hh=(u32)(hh_hc&0xFFFFFFFFu), hc=(u32)(((u64)hh_hc>>32)&0xFFFFFFFFu);
    u32 hw=(u32)(hw_hu&0xFFFFFFFFu), hu=(u32)(((u64)hw_hu>>32)&0xFFFFFFFFu);
    u32 hb=(u32)(hb_ho&0xFFFFFFFFu), ho_h=(u32)(((u64)hb_ho>>32)&0xFFFFFFFFu);
    u32 hco=(u32)(hco_n&0xFFFFFFFFu); long n=(hco_n>>32)&0xFFFFFFFFL;
    long ni=ni_nh&0xFFFFFFFFL, nh=(ni_nh>>32)&0xFFFFFFFFL;
    if(n<=0||ni<=0||nh<=0) return -22;
    ai_buf_t *X=NULL,*H=NULL,*C=NULL,*W=NULL,*U=NULL,*B=NULL,*HO=NULL,*CO=NULL; ai_lock();
    if(ai_buf_get((u32)hx,&X)||ai_buf_get(hh,&H)||ai_buf_get(hc,&C)||ai_buf_get(hw,&W)||ai_buf_get(hu,&U)||ai_buf_get(hb,&B)||ai_buf_get(ho_h,&HO)||ai_buf_get(hco,&CO)){ai_unlock();return -22;}
    ai_unlock();
    u16 *x=(u16*)X->data,*h=(u16*)H->data,*c=(u16*)C->data,*w=(u16*)W->data,*u=(u16*)U->data,*b=(u16*)B->data,*hout=(u16*)HO->data,*cout=(u16*)CO->data;
    /* 4 gates: i,f,g,o each nh */
    for(long g=0;g<4*nh && g<n;g++){
        u32 acc=sf32_from_f16(b[g]);
        for(long j=0;j<ni;j++) acc=sf32_add(acc, sf32_mul(sf32_from_f16(w[g*ni+j]), sf32_from_f16(x[j])));
        for(long j=0;j<nh;j++) acc=sf32_add(acc, sf32_mul(sf32_from_f16(u[g*nh+j]), sf32_from_f16(h[j])));
        /* store temporaries in hout/cout? use cout first 4*nh? not enough. compute on fly by recomputing? expensive but small.
         * Better: require caller provides tmp buffer? No. We'll compute gate by gate into stack arrays if small, else limit nh. */
        /* For now limit to nh<=1024 by using a small on-stack cache not possible in kernel. Use cout/hout as scratch: need 4*nh. */
        /* Fallback: do direct per-output computation not possible. Simplify: compute i,f,g,o per neuron. */
    }
    /* Simple per-neuron implementation */
    for(long i=0;i<nh;i++){
        u32 gi[4];
        for(int gg=0;gg<4;gg++){
            long gidx=gg*nh+i;
            u32 acc=sf32_from_f16(b[gidx]);
            for(long j=0;j<ni;j++) acc=sf32_add(acc,sf32_mul(sf32_from_f16(w[gidx*ni+j]),sf32_from_f16(x[j])));
            for(long j=0;j<nh;j++) acc=sf32_add(acc,sf32_mul(sf32_from_f16(u[gidx*nh+j]),sf32_from_f16(h[j])));
            gi[gg]=acc;
        }
        u32 ii=sf32_sigmoid_approx(gi[0]), ff=sf32_sigmoid_approx(gi[1]), gg_=sf32_tanh_approx(gi[2]), oo=sf32_sigmoid_approx(gi[3]);
        u32 cn=sf32_add(sf32_mul(ff,sf32_from_f16(c[i])), sf32_mul(ii,gg_));
        cout[i]=sf32_to_f16(cn);
        hout[i]=sf32_to_f16(sf32_mul(oo,sf32_tanh_approx(cn)));
    }
    return nh;
}

static long sys_ai_snn_synapse_f16(trap_frame_t* f, long hI, long hw, long hspike, long n_pre, long n_post, long a6) {
    (void)f;(void)a6;
    if (n_pre<=0||n_post<=0) return -22;
    ai_buf_t *I=NULL,*W=NULL,*S=NULL; ai_lock();
    if(ai_buf_get((u32)hI,&I)||ai_buf_get((u32)hw,&W)||ai_buf_get((u32)hspike,&S)){ai_unlock(); return -22;} ai_unlock();
    if(I->dtype!=AI_DTYPE_F16||W->dtype!=AI_DTYPE_F16||S->dtype!=AI_DTYPE_F16) return -22;
    if((u64)n_post*2>I->bytes||(u64)n_pre*2>S->bytes||(u64)n_pre*n_post*2>W->bytes) return -22;
    u16 *Ib=(u16*)I->data,*Wb=(u16*)W->data,*Sb=(u16*)S->data;
    for(long post=0;post<n_post;post++){
        u32 acc=sf32_from_f16(Ib[post]);
        for(long pre=0;pre<n_pre;pre++){
            u16 sp=Sb[pre]; if(sp==0) continue;
            acc=sf32_add(acc, sf32_mul(sf32_from_f16(Wb[pre*n_post+post]), sf32_from_f16(sp)));
        }
        Ib[post]=sf32_to_f16(acc);
    }
    return n_post;
}

void ai_tensor_init(void) {
    for (int i=0;i<AI_MAX_BUFS;i++) { g_ai_bufs[i].used=0; g_ai_bufs[i].data=NULL; }
    syscall_register(uSYS_ai_buf_create, sys_ai_buf_create);
    syscall_register(uSYS_ai_buf_destroy, sys_ai_buf_destroy);
    syscall_register(uSYS_ai_buf_write, sys_ai_buf_write);
    syscall_register(uSYS_ai_buf_read, sys_ai_buf_read);
    syscall_register(uSYS_ai_buf_fill_f16, sys_ai_buf_fill_f16);
    syscall_register(uSYS_ai_gemm_f16_f32, sys_ai_gemm_f16_f32);
    syscall_register(uSYS_ai_rmsnorm_f16, sys_ai_rmsnorm_f16);
    syscall_register(uSYS_ai_softmax_f16, sys_ai_softmax_f16);
    syscall_register(uSYS_ai_silu_mul_f16, sys_ai_silu_mul_f16);
    syscall_register(uSYS_ai_add_f16, sys_ai_add_f16);
    syscall_register(uSYS_ai_emb_f16, sys_ai_emb_f16);
    syscall_register(uSYS_ai_argmax_f16, sys_ai_argmax_f16);
    syscall_register(uSYS_ai_buf_load_file, sys_ai_buf_load_file);
    syscall_register(uSYS_ai_buf_info, sys_ai_buf_info);
    syscall_register(uSYS_ai_gemv_q8_f16, sys_ai_gemv_q8_f16);
    syscall_register(uSYS_ai_gemv_q4_f16, sys_ai_gemv_q4_f16);
    syscall_register(uSYS_ai_rope_f16, sys_ai_rope_f16);
    syscall_register(uSYS_ai_cross_entropy_f16, sys_ai_cross_entropy_f16);
    syscall_register(uSYS_ai_adam_step_f16, sys_ai_adam_step_f16);
    syscall_register(uSYS_ai_kv_copy_f16, sys_ai_kv_copy_f16);
    syscall_register(uSYS_ai_rope_f16_inplace, sys_ai_rope_f16_inplace);
    syscall_register(uSYS_ai_gemv_q8_f16_gs, sys_ai_gemv_q8_f16_gs);
    syscall_register(uSYS_ai_gemv_q4_f16_gs, sys_ai_gemv_q4_f16_gs);
    syscall_register(uSYS_ai_gemv_q8_f16_gs_file, sys_ai_gemv_q8_f16_gs_file);
    syscall_register(uSYS_ai_gemv_q4_f16_gs_file, sys_ai_gemv_q4_f16_gs_file);
    syscall_register(uSYS_ai_buf_attach_file, sys_ai_buf_attach_file);
    syscall_register(uSYS_ai_buf_set_window, sys_ai_buf_set_window);
    syscall_register(uSYS_ai_snn_lif_step_f16, sys_ai_snn_lif_step_f16);
    syscall_register(uSYS_ai_snn_encode_rate_f16, sys_ai_snn_encode_rate_f16);
    syscall_register(uSYS_ai_grad_accum_f16, sys_ai_grad_accum_f16);
    syscall_register(uSYS_ai_sgd_step_f16, sys_ai_sgd_step_f16);
    syscall_register(uSYS_ai_buf_copy, sys_ai_buf_copy);
    syscall_register(uSYS_ai_tanh_f16, sys_ai_tanh_f16);
    syscall_register(uSYS_ai_sigmoid_f16, sys_ai_sigmoid_f16);
    syscall_register(uSYS_ai_lstm_step_f16, sys_ai_lstm_step_f16);
    syscall_register(uSYS_ai_snn_synapse_f16, sys_ai_snn_synapse_f16);
    print("[AI] tensor ABI ready\n");
}
