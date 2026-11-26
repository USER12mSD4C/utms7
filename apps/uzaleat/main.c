#include "uzaleat.h"
#include "../../lib/libc.h"

int uz_tok_load_handle(const char* path);
uint64_t uz_tok_handle_ptr(int h);
uint32_t uz_tok_handle_count(int h);
void uz_tok_handle_free(int h);

typedef struct {
    char name[96];
    uint32_t dtype; uint32_t ndim; uint64_t dims[8]; uint64_t bytes;
    int buf_handle;
} uz_loaded_tensor_t;
typedef struct {
    int loaded; uint32_t n_tensors; uint32_t n_meta;
    uz_loaded_tensor_t* tensors; char model_path[256];
} uz_model_t;
int uz_model_load_uleat2(const char* path, uz_model_t* m);
void uz_model_unload(uz_model_t* m);
int uz_model_find_tensor(uz_model_t* m, const char* name);

static void usage(void) {
    printf("uzaleat - UTMS7/Wand uzaLEAT port\n");
    printf("usage:\n");
    printf("  uzaleat convert <in.uleat> <out.uleat2>\n");
    printf("  uzaleat info <model.uleat2>\n");
    printf("  uzaleat load <model.uleat2>\n");
    printf("  uzaleat tokinfo <tokenizer.bin>\n");
    printf("  uzaleat probe\n");
    printf("notes: no f32/f64 full-model training; 4B f16/int4 weights; f32 accum local only\n");
}

extern long utms_ai_rmsnorm_i32(const int* in, const int* w, int* out, unsigned int n, int scale);
extern long utms_ai_buf_create(unsigned long bytes, int dtype);
extern long utms_ai_buf_destroy(int h);
extern long utms_ai_buf_write(int h, unsigned long off, const void* src, unsigned long n);
extern long utms_ai_buf_read(int h, unsigned long off, void* dst, unsigned long n);
extern long utms_ai_buf_fill_f16(int h, unsigned long n, unsigned short bits);
extern long utms_ai_gemm_f16_f32(int ha,int hb,int ho,int m,int n,int k);
extern long utms_ai_rmsnorm_f16(int hx,int hw,int ho,int n,unsigned short eps_bits);
extern long utms_ai_softmax_f16(int hx,int ho,int n);
extern long utms_ai_silu_mul_f16(int hg,int hu,int ho,int n);
extern long utms_ai_add_f16(int ha,int hb,int ho,int n);
extern long utms_ai_emb_f16(int htbl,int idx,int ho,int dim);
extern long utms_ai_argmax_f16(int hx,int n,unsigned int* idx,unsigned short* val_bits);
extern long utms_ai_buf_load_file(int h, unsigned long off, const char* path, unsigned long file_off, unsigned long n);

static uint16_t f32_to_f16_local(float v) {
    union { float f; uint32_t u; } x; x.f = v;
    uint32_t u=x.u, sign=(u>>16)&0x8000u, mant=u&0x007fffffu;
    int32_t exp=(int32_t)((u>>23)&0xff)-127+15;
    if (exp>=0x1f) { if (exp==128+15 && mant) return (uint16_t)(sign|0x7e00u); return (uint16_t)(sign|0x7c00u); }
    if (exp<=0) { if (exp<-10) return (uint16_t)sign; mant=(mant|0x00800000u)>>(1-exp); if (mant&0x00001000u) mant+=0x00002000u; return (uint16_t)(sign|(mant>>13)); }
    if (mant&0x00001000u) { mant+=0x00002000u; if (mant&0x00800000u){ mant=0; exp++; if (exp>=0x1f) return (uint16_t)(sign|0x7c00u);} }
    return (uint16_t)(sign|(((uint32_t)exp&0x1f)<<10)|(mant>>13));
}
static float f16_to_f32_local(uint16_t h) {
    uint32_t sign=((uint32_t)h&0x8000u)<<16, exp=(h>>10)&0x1fu, mant=h&0x03ffu, u;
    if (exp==0) { if (mant==0) u=sign; else { exp=127-15+1; while((mant&0x0400u)==0){mant<<=1;exp--;} mant&=0x03ffu; u=sign|(exp<<23)|(mant<<13);} }
    else if (exp==0x1f) u=sign|0x7f800000u|(mant<<13);
    else u=sign|((exp+(127-15))<<23)|(mant<<13);
    union{uint32_t u; float f;}o; o.u=u; return o.f;
}

static int cmd_probe(void) {
    printf("probe: legacy i32 rmsnorm...\n");
    int x[4]={100,200,300,400}, w[4]={1,1,1,1}, o[4]={0,0,0,0};
    long rc = utms_ai_rmsnorm_i32(x,w,o,4,1024);
    printf("  rmsnorm_i32 rc=%ld out=[%d,%d,%d,%d]\n", rc, o[0],o[1],o[2],o[3]);

    printf("probe: f16 buf/gemm/rmsnorm/softmax/argmax...\n");
    int ha = (int)utms_ai_buf_create(8, 1); /* 4 f16 */
    int hb = (int)utms_ai_buf_create(8, 1);
    int ho = (int)utms_ai_buf_create(8, 1);
    if (ha<0||hb<0||ho<0) { printf("  buf_create failed\n"); return -1; }
    uint16_t a[4]={f32_to_f16_local(1.0f),f32_to_f16_local(2.0f),f32_to_f16_local(3.0f),f32_to_f16_local(4.0f)};
    uint16_t b[4]={f32_to_f16_local(1.0f),f32_to_f16_local(1.0f),f32_to_f16_local(1.0f),f32_to_f16_local(1.0f)};
    utms_ai_buf_write(ha,0,a,8); utms_ai_buf_write(hb,0,b,8);
    rc = utms_ai_add_f16(ha,hb,ho,4);
    uint16_t out[4]={0}; utms_ai_buf_read(ho,0,out,8);
    printf("  add_f16 rc=%ld out=[%.2f %.2f %.2f %.2f]\n", rc, f16_to_f32_local(out[0]),f16_to_f32_local(out[1]),f16_to_f32_local(out[2]),f16_to_f32_local(out[3]));
    rc = utms_ai_softmax_f16(ha,ho,4); utms_ai_buf_read(ho,0,out,8);
    printf("  softmax_f16 rc=%ld out=[%.3f %.3f %.3f %.3f]\n", rc, f16_to_f32_local(out[0]),f16_to_f32_local(out[1]),f16_to_f32_local(out[2]),f16_to_f32_local(out[3]));
    unsigned int idx=99; uint16_t vb=0; rc = utms_ai_argmax_f16(ha,4,&idx,&vb);
    printf("  argmax_f16 rc=%ld idx=%u val=%.2f\n", rc, idx, f16_to_f32_local(vb));
    utms_ai_buf_destroy(ha); utms_ai_buf_destroy(hb); utms_ai_buf_destroy(ho);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 1; }
    if (strcmp(argv[1], "convert") == 0) {
        if (argc != 4) { usage(); return 1; }
        int rc = uz_uleat_to_uleat2(argv[2], argv[3]);
        if (rc != 0) { printf("convert failed: %d\n", rc); return 1; }
        printf("converted %s -> %s\n", argv[2], argv[3]);
        return 0;
    }
    if (strcmp(argv[1], "info") == 0) {
        if (argc != 3) { usage(); return 1; }
        int rc = uz_uleat2_info(argv[2]);
        if (rc != 0) { printf("info failed: %d\n", rc); return 1; }
        return 0;
    }
    if (strcmp(argv[1], "load") == 0) {
        if (argc != 3) { usage(); return 1; }
        uz_model_t m;
        int rc = uz_model_load_uleat2(argv[2], &m);
        if (rc != 0) { printf("load failed: %d\n", rc); return 1; }
        printf("loaded tensors=%u meta=%u\n", m.n_tensors, m.n_meta);
        for (uint32_t i=0; i<m.n_tensors && i<32; i++) {
            printf("  %s dtype=%u nd=%u bytes=%llu handle=%d\n", m.tensors[i].name, m.tensors[i].dtype, m.tensors[i].ndim, (unsigned long long)m.tensors[i].bytes, m.tensors[i].buf_handle);
        }
        uz_model_unload(&m);
        return 0;
    }
    if (strcmp(argv[1], "tokinfo") == 0) {
        if (argc != 3) { usage(); return 1; }
        int h = uz_tok_load_handle(argv[2]);
        if (h < 0) { printf("tok load failed\n"); return 1; }
        printf("tokenizer merges=%u vocab=%u\n", uz_tok_handle_count(h), 256u + uz_tok_handle_count(h));
        uz_tok_handle_free(h);
        return 0;
    }
    if (strcmp(argv[1], "probe") == 0) {
        return cmd_probe() < 0 ? 1 : 0;
    }
    usage();
    return 1;
}
