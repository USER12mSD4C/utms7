// Userspace wrappers for the UTMS Wand-backed math/sort fast paths.
#include "libc.h"

long utms_sort_u32(unsigned int* a, unsigned int n) {
    return syscall(uSYS_sort_u32, (long)a, n, 0, 0, 0, 0);
}

long utms_sort_i32(int* a, unsigned int n) {
    return syscall(uSYS_sort_i32, (long)a, n, 0, 0, 0, 0);
}

long utms_sort_pairs(unsigned long long* keys, unsigned int* vals,
                     unsigned int n) {
    return syscall(uSYS_sort_pairs, (long)keys, (long)vals, n, 0, 0, 0);
}

long utms_vec_add_i32(const int* a, const int* b, int* out, unsigned int n) {
    return syscall(uSYS_vec_add_i32, (long)a, (long)b, (long)out, n, 0, 0);
}

long utms_vec_sub_i32(const int* a, const int* b, int* out, unsigned int n) {
    return syscall(uSYS_vec_sub_i32, (long)a, (long)b, (long)out, n, 0, 0);
}

long utms_vec_scale_i32(const int* a, int scale, int* out, unsigned int n) {
    return syscall(uSYS_vec_scale_i32, (long)a, (long)out, n, scale, 0, 0);
}

long utms_vec_relu_i32(const int* a, int* out, unsigned int n) {
    return syscall(uSYS_vec_relu_i32, (long)a, (long)out, n, 0, 0, 0);
}

long utms_vec_dot_i64(const int* a, const int* b, unsigned int n,
                      long long* out) {
    return syscall(uSYS_vec_dot_i64, (long)a, (long)b, n, (long)out, 0, 0);
}

long utms_vec_sum_i64(const int* a, unsigned int n, long long* out) {
    return syscall(uSYS_vec_sum_i64, (long)a, n, (long)out, 0, 0, 0);
}

long utms_vec_max_i32(const int* a, unsigned int n, int* out) {
    return syscall(uSYS_vec_max_i32, (long)a, n, (long)out, 0, 0, 0);
}

long utms_matvec_i32(const int* mat, const int* vec, int* out,
                     unsigned int rows, unsigned int cols) {
    return syscall(uSYS_matvec_i32, (long)mat, (long)vec, (long)out,
                   rows, cols, 0);
}


long utms_ai_dot_i32(const int* a, const int* b, unsigned int n, int* out) {
    return syscall(uSYS_ai_dot_i32, (long)a, (long)b, n, (long)out, 0, 0);
}
long utms_ai_sum_u32(const unsigned int* a, unsigned int n, unsigned int* out) {
    return syscall(uSYS_ai_sum_u32, (long)a, n, (long)out, 0, 0, 0);
}
long utms_ai_axpy_i32(int* dst, const int* src, unsigned int n, int a) {
    return syscall(uSYS_ai_axpy_i32, (long)dst, (long)src, n, a, 0, 0);
}
long utms_ai_vec_mul_i32(const int* a, const int* b, int* out, unsigned int n) {
    return syscall(uSYS_ai_vec_mul_i32, (long)a, (long)b, (long)out, n, 0, 0);
}
long utms_ai_vec_fill_i32(int* out, unsigned int n, int v) {
    return syscall(uSYS_ai_vec_fill_i32, (long)out, n, v, 0, 0, 0);
}
long utms_ai_argmax_i32(const int* a, unsigned int n, unsigned int* idx, int* val) {
    return syscall(uSYS_ai_argmax_i32, (long)a, n, (long)idx, (long)val, 0, 0);
}
long utms_ai_matmul_i32(const int* a, const int* b, int* out, unsigned int m, unsigned int n, unsigned int k) {
    return syscall(uSYS_ai_matmul_i32, (long)a, (long)b, (long)out, m, n, k);
}
long utms_ai_transpose_i32(const int* in, int* out, unsigned int rows, unsigned int cols) {
    return syscall(uSYS_ai_transpose_i32, (long)in, (long)out, rows, cols, 0, 0);
}
long utms_ai_rmsnorm_i32(const int* in, const int* w, int* out, unsigned int n, int scale) {
    return syscall(uSYS_ai_rmsnorm_i32, (long)in, (long)w, (long)out, n, scale, 0);
}

/* Handle-based f16 tensor ABI wrappers (1050-1061). */
long utms_ai_buf_create(unsigned long bytes, int dtype) { return syscall(uSYS_ai_buf_create, (long)bytes, dtype, 0,0,0,0); }
long utms_ai_buf_destroy(int h) { return syscall(uSYS_ai_buf_destroy, h,0,0,0,0,0); }
long utms_ai_buf_write(int h, unsigned long off, const void* src, unsigned long n) { return syscall(uSYS_ai_buf_write, h, (long)off, (long)src, (long)n,0,0); }
long utms_ai_buf_read(int h, unsigned long off, void* dst, unsigned long n) { return syscall(uSYS_ai_buf_read, h, (long)off, (long)dst, (long)n,0,0); }
long utms_ai_buf_fill_f16(int h, unsigned long n, unsigned short bits) { return syscall(uSYS_ai_buf_fill_f16, h, (long)n, bits,0,0,0); }
long utms_ai_gemm_f16_f32(int ha,int hb,int ho,int m,int n,int k) { return syscall(uSYS_ai_gemm_f16_f32, ha,hb,ho,m,n,k); }
long utms_ai_rmsnorm_f16(int hx,int hw,int ho,int n,unsigned short eps_bits){ return syscall(uSYS_ai_rmsnorm_f16,hx,hw,ho,n,eps_bits,0); }
long utms_ai_softmax_f16(int hx,int ho,int n){ return syscall(uSYS_ai_softmax_f16,hx,ho,n,0,0,0); }
long utms_ai_silu_mul_f16(int hg,int hu,int ho,int n){ return syscall(uSYS_ai_silu_mul_f16,hg,hu,ho,n,0,0); }
long utms_ai_add_f16(int ha,int hb,int ho,int n){ return syscall(uSYS_ai_add_f16,ha,hb,ho,n,0,0); }
long utms_ai_emb_f16(int htbl,int idx,int ho,int dim){ return syscall(uSYS_ai_emb_f16,htbl,idx,ho,dim,0,0); }
long utms_ai_argmax_f16(int hx,int n,unsigned int* idx,unsigned short* val_bits){ return syscall(uSYS_ai_argmax_f16,hx,n,(long)idx,(long)val_bits,0,0); }
long utms_ai_buf_load_file(int h, unsigned long off, const char* path, unsigned long file_off, unsigned long n){ return syscall(uSYS_ai_buf_load_file,h,(long)off,(long)path,(long)file_off,(long)n,0); }
long utms_ai_buf_info(int h, unsigned long* bytes, unsigned int* dtype){ return syscall(uSYS_ai_buf_info,h,(long)bytes,(long)dtype,0,0,0); }
long utms_ai_gemv_q8_f16(int hw,int hx,int hs,int ho,int n,int m){ return syscall(uSYS_ai_gemv_q8_f16,hw,hx,hs,ho,n,m); }
long utms_ai_gemv_q4_f16(int hw,int hx,int hs,int ho,int n,int m){ return syscall(uSYS_ai_gemv_q4_f16,hw,hx,hs,ho,n,m); }
long utms_ai_rope_f16(int hx,int ho,int n,int pos,unsigned short theta_bits){ return syscall(uSYS_ai_rope_f16,hx,ho,n,pos,theta_bits,0); }
long utms_ai_rope_f16_inplace(int hx,int n,int pos,unsigned short theta_bits){ return syscall(uSYS_ai_rope_f16_inplace,hx,n,pos,theta_bits,0,0); }
long utms_ai_cross_entropy_f16(int hlogits,int target,int n,int hloss,int hgrad){ return syscall(uSYS_ai_cross_entropy_f16,hlogits,target,n,hloss,hgrad,0); }
long utms_ai_adam_step_f16(int hw,int hg,int hm,int hv,int n,unsigned short lr_bits){ return syscall(uSYS_ai_adam_step_f16,hw,hg,hm,hv,n,lr_bits); }
long utms_ai_kv_copy_f16(int hdst,int hsrc,unsigned long dst_off,unsigned long src_off,int n){ return syscall(uSYS_ai_kv_copy_f16,hdst,hsrc,(long)dst_off,(long)src_off,n,0); }
long utms_ai_gemv_q8_f16_gs(int hw,int hx,int hs,int ho,int n,int m,int gs){ return syscall(uSYS_ai_gemv_q8_f16_gs,hw,hx,hs,ho,n,((long)gs<<32)|(unsigned int)m); }
long utms_ai_gemv_q4_f16_gs(int hw,int hx,int hs,int ho,int n,int m,int gs){ return syscall(uSYS_ai_gemv_q4_f16_gs,hw,hx,hs,ho,n,((long)gs<<32)|(unsigned int)m); }
long utms_ai_gemv_q8_f16_gs_file(const char* path,unsigned long file_off,int hx,int hs,int ho,int n,int m,int gs){ return syscall(uSYS_ai_gemv_q8_f16_gs_file,(long)path,(long)file_off,hx,((long)ho<<32)|(unsigned int)hs,n,((long)gs<<32)|(unsigned int)m); }
long utms_ai_gemv_q4_f16_gs_file(const char* path,unsigned long file_off,int hx,int hs,int ho,int n,int m,int gs){ return syscall(uSYS_ai_gemv_q4_f16_gs_file,(long)path,(long)file_off,hx,((long)ho<<32)|(unsigned int)hs,n,((long)gs<<32)|(unsigned int)m); }
long utms_ai_buf_attach_file(int h,const char* path,unsigned long file_off,unsigned long win_bytes){ return syscall(uSYS_ai_buf_attach_file,h,(long)path,(long)file_off,(long)win_bytes,0,0); }
long utms_ai_buf_set_window(int h,unsigned long win_off,unsigned long win_bytes){ return syscall(uSYS_ai_buf_set_window,h,(long)win_off,(long)win_bytes,0,0,0); }
long utms_ai_snn_lif_step_f16(int hv,int hI,int hspike_out,int n,unsigned int p1,unsigned int p2){ return syscall(uSYS_ai_snn_lif_step_f16,hv,hI,hspike_out,n,p1,p2); }
long utms_ai_snn_encode_rate_f16(int hin,int hout,int n,unsigned short scale_bits,unsigned int seed){ return syscall(uSYS_ai_snn_encode_rate_f16,hin,hout,n,scale_bits,seed,0); }
long utms_ai_grad_accum_f16(int hdst,int hsrc,int n){ return syscall(uSYS_ai_grad_accum_f16,hdst,hsrc,n,0,0,0); }
long utms_ai_sgd_step_f16(int hw,int hg,int n,unsigned short lr_bits){ return syscall(uSYS_ai_sgd_step_f16,hw,hg,n,lr_bits,0,0); }
long utms_ai_buf_copy(int hdst,unsigned long dst_off,int hsrc,unsigned long src_off,unsigned long n){ return syscall(uSYS_ai_buf_copy,hdst,(long)dst_off,hsrc,(long)src_off,(long)n,0); }
long utms_ai_tanh_f16(int hx,int ho,int n){ return syscall(uSYS_ai_tanh_f16,hx,ho,n,0,0,0); }
long utms_ai_sigmoid_f16(int hx,int ho,int n){ return syscall(uSYS_ai_sigmoid_f16,hx,ho,n,0,0,0); }
long utms_ai_lstm_step_f16(int hx,int hh,int hc,int hw,int hu,int hb,int ho,int hco,int n,int ni,int nh){ return syscall(uSYS_ai_lstm_step_f16,hx,((long)hc<<32)|(unsigned int)hh,((long)hu<<32)|(unsigned int)hw,((long)ho<<32)|(unsigned int)hb,((long)n<<32)|(unsigned int)hco,((long)nh<<32)|(unsigned int)ni); }
long utms_ai_snn_synapse_f16(int hI,int hw,int hspike,int n_pre,int n_post){ return syscall(uSYS_ai_snn_synapse_f16,hI,hw,hspike,n_pre,n_post,0); }
