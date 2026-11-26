// Syscall entry points for the Wand algorithms in math_fast.w.
//
// These are deliberately thin: validate the user range, copy it into kernel
// memory, run the pure Wand function, copy the result back.  No algorithm is
// implemented here and no Wand module owns mutable state.
#include "syscall.h"
#include "memory.h"
#include "../../include/string.h"

#define MATH_MAX_ELEMS  65536u
#define MATH_MAX_PAIRS  32768u

extern u32 math_radix_u32(u32* a, u32 n, u32* tmp);
extern u32 math_sort_i32(u32* a, u32 n, u32* tmp);
extern u32 math_sort_pairs(u64* keys, u32* vals, u32 n,
                           u64* tmp_keys, u32* tmp_vals);
extern u32 math_vec_add_i32(u32* a, u32* b, u32* out, u32 n);
extern u32 math_vec_sub_i32(u32* a, u32* b, u32* out, u32 n);
extern u32 math_vec_scale_i32(u32* a, u32* out, u32 n, u32 scale);
extern u32 math_vec_relu_i32(u32* a, u32* out, u32 n);
extern u64 math_vec_dot_i64(u32* a, u32* b, u32 n);
extern u64 math_vec_sum_i64(u32* a, u32 n);
extern u32 math_vec_max_i32(u32* a, u32 n, u32* out);
extern u32 math_matvec_i32(u32* mat, u32* vec, u32* out, u32 rows, u32 cols);

static int math_copy_in(void** out, const void* user, u64 bytes) {
    void* k = kmalloc(bytes);
    if (!k) return -12;
    if (copy_from_user(k, user, bytes) != 0) {
        kfree(k);
        return -14;
    }
    *out = k;
    return 0;
}

static long sys_sort_u32(trap_frame_t* frame, long ua, long n,
                         long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (n <= 0 || n > MATH_MAX_ELEMS) return -22;
    u64 bytes = (u64)n * 4;
    u32 *a = 0, *tmp = 0;
    int rc = math_copy_in((void**)&a, (void*)ua, bytes);
    if (rc) return rc;
    tmp = (u32*)kmalloc(bytes);
    if (!tmp) { kfree(a); return -12; }
    math_radix_u32(a, (u32)n, tmp);
    rc = copy_to_user((void*)ua, a, bytes);
    kfree(a); kfree(tmp);
    return rc == 0 ? n : -14;
}

static long sys_sort_i32(trap_frame_t* frame, long ua, long n,
                         long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (n <= 0 || n > MATH_MAX_ELEMS) return -22;
    u64 bytes = (u64)n * 4;
    u32 *a = 0, *tmp = 0;
    int rc = math_copy_in((void**)&a, (void*)ua, bytes);
    if (rc) return rc;
    tmp = (u32*)kmalloc(bytes);
    if (!tmp) { kfree(a); return -12; }
    math_sort_i32(a, (u32)n, tmp);
    rc = copy_to_user((void*)ua, a, bytes);
    kfree(a); kfree(tmp);
    return rc == 0 ? n : -14;
}

static long sys_sort_pairs(trap_frame_t* frame, long uk, long uv, long n,
                           long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (n <= 0 || n > MATH_MAX_PAIRS) return -22;
    u64 kbytes = (u64)n * 8;
    u64 vbytes = (u64)n * 4;
    u64 *keys = 0, *tmpk = 0;
    u32 *vals = 0, *tmpv = 0;
    int rc = math_copy_in((void**)&keys, (void*)uk, kbytes);
    if (rc) return rc;
    rc = math_copy_in((void**)&vals, (void*)uv, vbytes);
    if (rc) { kfree(keys); return rc; }
    tmpk = (u64*)kmalloc(kbytes);
    tmpv = (u32*)kmalloc(vbytes);
    if (!tmpk || !tmpv) { kfree(tmpk); kfree(tmpv); kfree(keys); kfree(vals); return -12; }
    math_sort_pairs(keys, vals, (u32)n, tmpk, tmpv);
    if (copy_to_user((void*)uk, keys, kbytes) != 0 ||
        copy_to_user((void*)uv, vals, vbytes) != 0) rc = -14;
    kfree(tmpk); kfree(tmpv); kfree(keys); kfree(vals);
    return rc == 0 ? n : rc;
}

typedef u32 (*vec2_fn)(u32*, u32*, u32*, u32);

static long vec2_syscall(trap_frame_t* frame, long ua, long ub, long uout,
                         long n, vec2_fn fn) {
    (void)frame;
    if (n <= 0 || n > MATH_MAX_ELEMS) return -22;
    u64 bytes = (u64)n * 4;
    u32 *a = 0, *b = 0, *out = 0;
    int rc = math_copy_in((void**)&a, (void*)ua, bytes);
    if (rc) return rc;
    rc = math_copy_in((void**)&b, (void*)ub, bytes);
    if (rc) { kfree(a); return rc; }
    out = (u32*)kmalloc(bytes);
    if (!out) { kfree(a); kfree(b); return -12; }
    fn(a, b, out, (u32)n);
    rc = copy_to_user((void*)uout, out, bytes);
    kfree(a); kfree(b); kfree(out);
    return rc == 0 ? n : -14;
}

static long sys_vec_add_i32(trap_frame_t* f, long a, long b, long o, long n,
                            long a5, long a6) {
    (void)a5; (void)a6;
    return vec2_syscall(f, a, b, o, n, math_vec_add_i32);
}

static long sys_vec_sub_i32(trap_frame_t* f, long a, long b, long o, long n,
                            long a5, long a6) {
    (void)a5; (void)a6;
    return vec2_syscall(f, a, b, o, n, math_vec_sub_i32);
}

static long sys_vec_scale_i32(trap_frame_t* frame, long ua, long uout, long n,
                              long scale, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    if (n <= 0 || n > MATH_MAX_ELEMS) return -22;
    u64 bytes = (u64)n * 4;
    u32 *a = 0, *out = 0;
    int rc = math_copy_in((void**)&a, (void*)ua, bytes);
    if (rc) return rc;
    out = (u32*)kmalloc(bytes);
    if (!out) { kfree(a); return -12; }
    math_vec_scale_i32(a, out, (u32)n, (u32)scale);
    rc = copy_to_user((void*)uout, out, bytes);
    kfree(a); kfree(out);
    return rc == 0 ? n : -14;
}

static long sys_vec_relu_i32(trap_frame_t* frame, long ua, long uout, long n,
                             long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (n <= 0 || n > MATH_MAX_ELEMS) return -22;
    u64 bytes = (u64)n * 4;
    u32 *a = 0, *out = 0;
    int rc = math_copy_in((void**)&a, (void*)ua, bytes);
    if (rc) return rc;
    out = (u32*)kmalloc(bytes);
    if (!out) { kfree(a); return -12; }
    math_vec_relu_i32(a, out, (u32)n);
    rc = copy_to_user((void*)uout, out, bytes);
    kfree(a); kfree(out);
    return rc == 0 ? n : -14;
}

static long dot_syscall(trap_frame_t* frame, long ua, long ub, long n,
                        long uout, u64 (*fn)(u32*, u32*, u32)) {
    (void)frame;
    if (n <= 0 || n > MATH_MAX_ELEMS) return -22;
    u64 bytes = (u64)n * 4;
    u32 *a = 0, *b = 0;
    int rc = math_copy_in((void**)&a, (void*)ua, bytes);
    if (rc) return rc;
    rc = math_copy_in((void**)&b, (void*)ub, bytes);
    if (rc) { kfree(a); return rc; }
    u64 result = fn(a, b, (u32)n);
    rc = copy_to_user((void*)uout, &result, sizeof(result));
    kfree(a); kfree(b);
    return rc == 0 ? 0 : -14;
}

static long sys_vec_dot_i64(trap_frame_t* f, long a, long b, long n, long o,
                            long a5, long a6) {
    (void)a5; (void)a6;
    return dot_syscall(f, a, b, n, o, math_vec_dot_i64);
}

static long sys_vec_sum_i64(trap_frame_t* frame, long ua, long n, long uout,
                            long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (n <= 0 || n > MATH_MAX_ELEMS) return -22;
    u32* a = 0;
    int rc = math_copy_in((void**)&a, (void*)ua, (u64)n * 4);
    if (rc) return rc;
    u64 result = math_vec_sum_i64(a, (u32)n);
    kfree(a);
    rc = copy_to_user((void*)uout, &result, sizeof(result));
    return rc == 0 ? 0 : -14;
}

static long sys_vec_max_i32(trap_frame_t* frame, long ua, long n, long uout,
                            long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (n <= 0 || n > MATH_MAX_ELEMS) return -22;
    u32* a = 0;
    int rc = math_copy_in((void**)&a, (void*)ua, (u64)n * 4);
    if (rc) return rc;
    u32 result = 0;
    math_vec_max_i32(a, (u32)n, &result);
    kfree(a);
    rc = copy_to_user((void*)uout, &result, sizeof(result));
    return rc == 0 ? 1 : -14;
}

static long sys_matvec_i32(trap_frame_t* frame, long um, long uv, long uout,
                           long rows, long cols, long a6) {
    (void)frame; (void)a6;
    if (rows <= 0 || cols <= 0 || rows > MATH_MAX_ELEMS ||
        cols > MATH_MAX_ELEMS || (u64)rows * cols > MATH_MAX_ELEMS) return -22;
    u64 mbytes = (u64)rows * cols * 4;
    u64 vbytes = (u64)cols * 4;
    u64 obytes = (u64)rows * 4;
    u32 *m = 0, *v = 0, *out = 0;
    int rc = math_copy_in((void**)&m, (void*)um, mbytes);
    if (rc) return rc;
    rc = math_copy_in((void**)&v, (void*)uv, vbytes);
    if (rc) { kfree(m); return rc; }
    out = (u32*)kmalloc(obytes);
    if (!out) { kfree(m); kfree(v); return -12; }
    math_matvec_i32(m, v, out, (u32)rows, (u32)cols);
    rc = copy_to_user((void*)uout, out, obytes);
    kfree(m); kfree(v); kfree(out);
    return rc == 0 ? rows : -14;
}

extern u32 math_dot_i32(u32* a, u32* b, u32 n);
extern u32 math_sum_u32(u32* buf, u32 n);
extern u32 math_axpy_i32(u32* dst, u32* src, u32 n, u32 a);
extern u32 math_vec_add_i32(u32* a, u32* b, u32* out, u32 n);
extern u32 math_vec_mul_i32(u32* a, u32* b, u32* out, u32 n);
extern u32 math_vec_fill_i32(u32* out, u32 n, u32 v);
extern u32 math_vec_argmax_i32(u32* a, u32 n, u32* out_idx, u32* out_val);
extern u32 math_matmul_i32(u32* a, u32* b, u32* out, u32 m, u32 n, u32 k);
extern u32 math_transpose_i32(u32* in, u32* out, u32 rows, u32 cols);
extern u32 math_rmsnorm_i32(u32* in, u32* weight, u32* out, u32 n, u32 scale);

static long sys_ai_dot_i32(trap_frame_t* frame, long ua, long ub, long n,
                           long uout, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    if (n <= 0 || n > MATH_MAX_ELEMS) return -22;
    u64 bytes = (u64)n * 4;
    u32 *a = 0, *b = 0;
    int rc = math_copy_in((void**)&a, (void*)ua, bytes);
    if (rc) return rc;
    rc = math_copy_in((void**)&b, (void*)ub, bytes);
    if (rc) { kfree(a); return rc; }
    u32 res = math_dot_i32(a, b, (u32)n);
    kfree(a); kfree(b);
    if (uout) {
        if (copy_to_user((void*)uout, &res, 4) != 0) return -14;
    }
    return (long)res;
}

static long sys_ai_sum_u32(trap_frame_t* frame, long ua, long n,
                           long uout, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (n <= 0 || n > MATH_MAX_ELEMS) return -22;
    u64 bytes = (u64)n * 4;
    u32 *a = 0;
    int rc = math_copy_in((void**)&a, (void*)ua, bytes);
    if (rc) return rc;
    u32 res = math_sum_u32(a, (u32)n);
    kfree(a);
    if (uout) {
        if (copy_to_user((void*)uout, &res, 4) != 0) return -14;
    }
    return (long)res;
}

static long sys_ai_axpy_i32(trap_frame_t* frame, long udst, long usrc, long n,
                            long a, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    if (n <= 0 || n > MATH_MAX_ELEMS) return -22;
    u64 bytes = (u64)n * 4;
    u32 *dst = 0, *src = 0;
    int rc = math_copy_in((void**)&dst, (void*)udst, bytes);
    if (rc) return rc;
    rc = math_copy_in((void**)&src, (void*)usrc, bytes);
    if (rc) { kfree(dst); return rc; }
    math_axpy_i32(dst, src, (u32)n, (u32)a);
    rc = copy_to_user((void*)udst, dst, bytes);
    kfree(dst); kfree(src);
    return rc == 0 ? n : -14;
}



static long sys_ai_vec_mul_i32(trap_frame_t* f,long ua,long ub,long uout,long n,long a5,long a6){
    (void)f;(void)a5;(void)a6; if(n<=0||n>MATH_MAX_ELEMS) return -22; u64 bytes=(u64)n*4;
    u32 *a=0,*b=0,*out=0; int rc=math_copy_in((void**)&a,(void*)ua,bytes); if(rc) return rc;
    rc=math_copy_in((void**)&b,(void*)ub,bytes); if(rc){kfree(a); return rc;} out=kmalloc(bytes);
    if(!out){kfree(a);kfree(b);return -12;} math_vec_mul_i32(a,b,out,(u32)n);
    rc=copy_to_user((void*)uout,out,bytes); kfree(a);kfree(b);kfree(out); return rc==0?n:-14;
}
static long sys_ai_vec_fill_i32(trap_frame_t* f,long uout,long n,long v,long a4,long a5,long a6){
    (void)f;(void)a4;(void)a5;(void)a6; if(n<=0||n>MATH_MAX_ELEMS) return -22; u64 bytes=(u64)n*4;
    u32 *out=kmalloc(bytes); if(!out) return -12; math_vec_fill_i32(out,(u32)n,(u32)v);
    int rc=copy_to_user((void*)uout,out,bytes); kfree(out); return rc==0?n:-14;
}
static long sys_ai_argmax_i32(trap_frame_t* f,long ua,long n,long uidx,long uval,long a5,long a6){
    (void)f;(void)a5;(void)a6; if(n<=0||n>MATH_MAX_ELEMS) return -22; u32 *a=0;
    int rc=math_copy_in((void**)&a,(void*)ua,(u64)n*4); if(rc) return rc;
    u32 idx=0,val=0; math_vec_argmax_i32(a,(u32)n,&idx,&val); kfree(a);
    if(uidx && copy_to_user((void*)uidx,&idx,4)!=0) return -14;
    if(uval && copy_to_user((void*)uval,&val,4)!=0) return -14; return 0;
}
static long sys_ai_matmul_i32(trap_frame_t* f,long ua,long ub,long uout,long m,long n,long k){
    (void)f; if(m<=0||n<=0||k<=0) return -22;
    u64 asz=(u64)m*n, bsz=(u64)n*k, osz=(u64)m*k;
    if(asz>MATH_MAX_ELEMS||bsz>MATH_MAX_ELEMS||osz>MATH_MAX_ELEMS) return -22;
    u32 *a=0,*b=0,*out=0; int rc=math_copy_in((void**)&a,(void*)ua,asz*4); if(rc) return rc;
    rc=math_copy_in((void**)&b,(void*)ub,bsz*4); if(rc){kfree(a); return rc;}
    out=kmalloc(osz*4); if(!out){kfree(a);kfree(b);return -12;}
    math_matmul_i32(a,b,out,(u32)m,(u32)n,(u32)k);
    rc=copy_to_user((void*)uout,out,osz*4); kfree(a);kfree(b);kfree(out); return rc==0?(long)osz:-14;
}
static long sys_ai_transpose_i32(trap_frame_t* f,long uin,long uout,long rows,long cols,long a5,long a6){
    (void)f;(void)a5;(void)a6; if(rows<=0||cols<=0) return -22; u64 sz=(u64)rows*cols; if(sz>MATH_MAX_ELEMS) return -22;
    u32 *in=0,*out=0; int rc=math_copy_in((void**)&in,(void*)uin,sz*4); if(rc) return rc;
    out=kmalloc(sz*4); if(!out){kfree(in);return -12;} math_transpose_i32(in,out,(u32)rows,(u32)cols);
    rc=copy_to_user((void*)uout,out,sz*4); kfree(in);kfree(out); return rc==0?(long)sz:-14;
}
static long sys_ai_rmsnorm_i32(trap_frame_t* f,long uin,long uw,long uout,long n,long scale,long a6){
    (void)f;(void)a6; if(n<=0||n>MATH_MAX_ELEMS) return -22; u64 bytes=(u64)n*4;
    u32 *in=0,*w=0,*out=0; int rc=math_copy_in((void**)&in,(void*)uin,bytes); if(rc) return rc;
    rc=math_copy_in((void**)&w,(void*)uw,bytes); if(rc){kfree(in); return rc;} out=kmalloc(bytes);
    if(!out){kfree(in);kfree(w);return -12;} math_rmsnorm_i32(in,w,out,(u32)n,(u32)scale);
    rc=copy_to_user((void*)uout,out,bytes); kfree(in);kfree(w);kfree(out); return rc==0?n:-14;
}
void math_fast_init(void) {
#ifdef CONFIG_AI_SYSCALLS
    syscall_register(uSYS_sort_u32, sys_sort_u32);
    syscall_register(uSYS_sort_i32, sys_sort_i32);
    syscall_register(uSYS_sort_pairs, sys_sort_pairs);
    syscall_register(uSYS_vec_add_i32, sys_vec_add_i32);
    syscall_register(uSYS_vec_sub_i32, sys_vec_sub_i32);
    syscall_register(uSYS_vec_scale_i32, sys_vec_scale_i32);
    syscall_register(uSYS_vec_dot_i64, sys_vec_dot_i64);
    syscall_register(uSYS_vec_max_i32, sys_vec_max_i32);
    syscall_register(uSYS_vec_relu_i32, sys_vec_relu_i32);
    syscall_register(uSYS_matvec_i32, sys_matvec_i32);
    syscall_register(uSYS_vec_sum_i64, sys_vec_sum_i64);
    syscall_register(uSYS_ai_dot_i32, sys_ai_dot_i32);
    syscall_register(uSYS_ai_sum_u32, sys_ai_sum_u32);
    syscall_register(uSYS_ai_axpy_i32, sys_ai_axpy_i32);
    syscall_register(uSYS_ai_vec_mul_i32, sys_ai_vec_mul_i32);
    syscall_register(uSYS_ai_vec_fill_i32, sys_ai_vec_fill_i32);
    syscall_register(uSYS_ai_argmax_i32, sys_ai_argmax_i32);
    syscall_register(uSYS_ai_matmul_i32, sys_ai_matmul_i32);
    syscall_register(uSYS_ai_transpose_i32, sys_ai_transpose_i32);
    syscall_register(uSYS_ai_rmsnorm_i32, sys_ai_rmsnorm_i32);
#else
    (void)0;
#endif
}
