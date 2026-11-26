#include "uzaleat.h"
#include "../../lib/libc.h"

#ifndef AI_DTYPE_F16
#define AI_DTYPE_F16 1
#define AI_DTYPE_I8  2
#define AI_DTYPE_I4  3
#define AI_DTYPE_F32 4
#endif

typedef struct {
    char name[96];
    uint32_t dtype;
    uint32_t ndim;
    uint64_t dims[8];
    uint64_t bytes;
    int buf_handle;
} uz_loaded_tensor_t;

typedef struct {
    int loaded;
    uint32_t n_tensors;
    uint32_t n_meta;
    uz_loaded_tensor_t* tensors;
    char model_path[256];
} uz_model_t;

extern long utms_ai_buf_create(unsigned long bytes, int dtype);
extern long utms_ai_buf_destroy(int h);
extern long utms_ai_buf_write(int h, unsigned long off, const void* src, unsigned long n);
extern long utms_ai_buf_load_file(int h, unsigned long off, const char* path, unsigned long file_off, unsigned long n);


/* Minimal UTMS/host-portable shim. Wand code calls into these helpers.
 * This file avoids kernel changes and keeps byte parsing in C.
 */

static uint32_t rd_u32_le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t rd_u64_le(const uint8_t* p) {
    return (uint64_t)rd_u32_le(p) | ((uint64_t)rd_u32_le(p + 4) << 32);
}
static void wr_u32_le(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xff); p[1] = (uint8_t)((v >> 8) & 0xff);
    p[2] = (uint8_t)((v >> 16) & 0xff); p[3] = (uint8_t)((v >> 24) & 0xff);
}
static void wr_u64_le(uint8_t* p, uint64_t v) {
    wr_u32_le(p, (uint32_t)(v & 0xffffffffu));
    wr_u32_le(p + 4, (uint32_t)(v >> 32));
}

int uz_read_file(const char* path, uint8_t** out, size_t* out_len) {
    *out = NULL; *out_len = 0;
    int fd = open(path, O_RDONLY, 0);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) < 0) { close(fd); return -1; }
    size_t sz = (size_t)st.st_size;
    uint8_t* buf = (uint8_t*)malloc(sz ? sz : 1);
    if (!buf) { close(fd); return -1; }
    size_t off = 0;
    while (off < sz) {
        ssize_t r = read(fd, buf + off, sz - off);
        if (r <= 0) { free(buf); close(fd); return -1; }
        off += (size_t)r;
    }
    close(fd);
    *out = buf; *out_len = sz;
    return 0;
}

int uz_write_file(const char* path, const uint8_t* data, size_t len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w <= 0) { close(fd); return -1; }
        off += (size_t)w;
    }
    close(fd);
    return 0;
}

void uz_free(void* p) { if (p) free(p); }

/* IEEE754 f32->f16 (round-to-nearest-even). */
uint16_t uz_f32_to_f16(float v) {
    union { float f; uint32_t u; } x;
    x.f = v;
    uint32_t u = x.u;
    uint32_t sign = (u >> 16) & 0x8000u;
    uint32_t mant = u & 0x007fffffu;
    int32_t exp = (int32_t)((u >> 23) & 0xff) - 127 + 15;

    if (exp >= 0x1f) {
        if (exp == 128 + 15 && mant) return (uint16_t)(sign | 0x7e00u); /* NaN */
        return (uint16_t)(sign | 0x7c00u); /* Inf */
    }
    if (exp <= 0) {
        if (exp < -10) return (uint16_t)sign;
        mant = (mant | 0x00800000u) >> (1 - exp);
        if (mant & 0x00001000u) mant += 0x00002000u;
        return (uint16_t)(sign | (mant >> 13));
    }
    if (mant & 0x00001000u) {
        mant += 0x00002000u;
        if (mant & 0x00800000u) { mant = 0; exp++; if (exp >= 0x1f) return (uint16_t)(sign | 0x7c00u); }
    }
    return (uint16_t)(sign | (((uint32_t)exp & 0x1f) << 10) | (mant >> 13));
}

float uz_f16_to_f32(uint16_t h) {
    uint32_t sign = ((uint32_t)h & 0x8000u) << 16;
    uint32_t exp = (h >> 10) & 0x1fu;
    uint32_t mant = h & 0x03ffu;
    uint32_t u;
    if (exp == 0) {
        if (mant == 0) { u = sign; }
        else {
            exp = 127 - 15 + 1;
            while ((mant & 0x0400u) == 0) { mant <<= 1; exp--; }
            mant &= 0x03ffu;
            u = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 0x1f) {
        u = sign | 0x7f800000u | (mant << 13);
    } else {
        u = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    }
    union { uint32_t u; float f; } x;
    x.u = u;
    return x.f;
}

/* Legacy .uleat is inspected from uzaLEAT slesa_flettohm.cpp format:
 * magic u32 0x554C4541, version u32, tensor_count u64, metadata_kv_count u64,
 * metadata entries: key_len u32, key bytes, type u8, value_len u64, value bytes
 * tensor entries: name_len u32, name bytes, nd u32, dims u64[nd], f32 data
 * This converter is intentionally conservative: it copies metadata, converts
 * float tensor payloads to f16, and emits ULEAT2.
 */
int uz_uleat_to_uleat2(const char* in_path, const char* out_path) {
    uint8_t* in = NULL; size_t in_len = 0;
    if (uz_read_file(in_path, &in, &in_len) < 0) return -1;
    if (in_len < 24) { uz_free(in); return -2; }
    uint32_t magic = rd_u32_le(in);
    if (magic != UZALEAT_MAGIC_ULEAT) { uz_free(in); return -3; }
    /* uint32_t version = rd_u32_le(in+4); */
    uint64_t tensor_count = rd_u64_le(in + 8);
    uint64_t meta_count = rd_u64_le(in + 16);
    size_t off = 24;

    /* Pass 1: parse metadata/tensors locations */
    typedef struct { uint32_t k_off,k_len,v_off,v_len; uint8_t type; } meta_tmp_t;
    meta_tmp_t* metas = (meta_tmp_t*)malloc(sizeof(meta_tmp_t) * (meta_count ? meta_count : 1));
    if (!metas) { uz_free(in); return -4; }
    for (uint64_t i = 0; i < meta_count; i++) {
        if (off + 4 > in_len) { free(metas); uz_free(in); return -5; }
        uint32_t kl = rd_u32_le(in + off); off += 4;
        if (off + kl + 1 + 8 > in_len) { free(metas); uz_free(in); return -5; }
        metas[i].k_off = (uint32_t)off; metas[i].k_len = kl; off += kl;
        metas[i].type = in[off++];
        uint64_t vl = rd_u64_le(in + off); off += 8;
        if (off + vl > in_len) { free(metas); uz_free(in); return -5; }
        metas[i].v_off = (uint32_t)off; metas[i].v_len = (uint32_t)vl; off += (size_t)vl;
    }

    typedef struct { uint32_t name_off,name_len,nd; uint64_t dims[8]; uint64_t f32_off,f32_bytes; } ten_tmp_t;
    ten_tmp_t* tens = (ten_tmp_t*)malloc(sizeof(ten_tmp_t) * (tensor_count ? tensor_count : 1));
    if (!tens) { free(metas); uz_free(in); return -4; }
    for (uint64_t i = 0; i < tensor_count; i++) {
        if (off + 4 > in_len) { free(tens); free(metas); uz_free(in); return -6; }
        uint32_t nl = rd_u32_le(in + off); off += 4;
        if (off + nl + 4 > in_len) { free(tens); free(metas); uz_free(in); return -6; }
        tens[i].name_off = (uint32_t)off; tens[i].name_len = nl; off += nl;
        tens[i].nd = rd_u32_le(in + off); off += 4;
        if (tens[i].nd > 8) { free(tens); free(metas); uz_free(in); return -6; }
        uint64_t count = 1;
        for (uint32_t d = 0; d < 8; d++) tens[i].dims[d] = 0;
        for (uint32_t d = 0; d < tens[i].nd; d++) {
            if (off + 8 > in_len) { free(tens); free(metas); uz_free(in); return -6; }
            tens[i].dims[d] = rd_u64_le(in + off); off += 8;
            count *= tens[i].dims[d] ? tens[i].dims[d] : 1;
        }
        tens[i].f32_off = (uint64_t)off;
        tens[i].f32_bytes = count * 4;
        if (off + tens[i].f32_bytes > in_len) { free(tens); free(metas); uz_free(in); return -6; }
        off += (size_t)tens[i].f32_bytes;
    }

    /* Build ULEAT2: header + tensor table + meta table + string/blob/data */
    size_t header_sz = sizeof(uz_u2_header_t);
    size_t tensor_table_sz = sizeof(uz_u2_tensor_t) * (size_t)tensor_count;
    size_t meta_table_sz = sizeof(uz_u2_meta_t) * (size_t)meta_count;
    size_t names_sz = 0;
    for (uint64_t i = 0; i < tensor_count; i++) names_sz += tens[i].name_len + 1;
    for (uint64_t i = 0; i < meta_count; i++) names_sz += metas[i].k_len + 1 + metas[i].v_len;
    size_t data_sz = 0;
    for (uint64_t i = 0; i < tensor_count; i++) data_sz += (size_t)(tens[i].f32_bytes / 2);

    size_t tensor_table_off = header_sz;
    size_t meta_off = tensor_table_off + tensor_table_sz;
    size_t blob_off = meta_off + meta_table_sz;
    size_t data_off = blob_off + names_sz;
    size_t total = data_off + data_sz;

    uint8_t* out = (uint8_t*)malloc(total ? total : 1);
    if (!out) { free(tens); free(metas); uz_free(in); return -4; }
    memset(out, 0, total);

    uz_u2_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = UZALEAT_MAGIC_UL2;
    hdr.version = UZALEAT_ULEAT2_VERSION;
    hdr.flags = 0;
    hdr.n_tensors = (uint32_t)tensor_count;
    hdr.n_meta = (uint32_t)meta_count;
    hdr.tensor_table_off = (uint64_t)tensor_table_off;
    hdr.meta_off = (uint64_t)meta_off;
    hdr.data_off = (uint64_t)data_off;
    hdr.total_size = (uint64_t)total;
    memcpy(out, &hdr, sizeof(hdr));

    size_t blob_cur = blob_off;
    size_t data_cur = data_off;

    for (uint64_t i = 0; i < tensor_count; i++) {
        uz_u2_tensor_t te;
        memset(&te, 0, sizeof(te));
        te.name_off = (uint32_t)blob_cur;
        te.name_len = tens[i].name_len;
        memcpy(out + blob_cur, in + tens[i].name_off, tens[i].name_len);
        blob_cur += tens[i].name_len;
        out[blob_cur++] = 0;
        te.dtype = UZ_DTYPE_F16;
        te.ndim = tens[i].nd;
        for (uint32_t d = 0; d < 8; d++) te.dims[d] = tens[i].dims[d];
        te.data_off = (uint64_t)data_cur;
        te.data_bytes = tens[i].f32_bytes / 2;
        te.quant_group = 0;
        te.flags = 0;
        /* convert f32->f16 */
        uint64_t n = tens[i].f32_bytes / 4;
        for (uint64_t j = 0; j < n; j++) {
            uint32_t u = rd_u32_le(in + (size_t)tens[i].f32_off + j * 4);
            union { uint32_t u; float f; } fv; fv.u = u;
            uint16_t h = uz_f32_to_f16(fv.f);
            out[data_cur++] = (uint8_t)(h & 0xff);
            out[data_cur++] = (uint8_t)((h >> 8) & 0xff);
        }
        memcpy(out + tensor_table_off + i * sizeof(uz_u2_tensor_t), &te, sizeof(te));
    }

    for (uint64_t i = 0; i < meta_count; i++) {
        uz_u2_meta_t me;
        memset(&me, 0, sizeof(me));
        me.key_off = (uint32_t)blob_cur; me.key_len = metas[i].k_len;
        memcpy(out + blob_cur, in + metas[i].k_off, metas[i].k_len); blob_cur += metas[i].k_len;
        out[blob_cur++] = 0;
        me.val_off = (uint32_t)blob_cur; me.val_len = metas[i].v_len;
        memcpy(out + blob_cur, in + metas[i].v_off, metas[i].v_len); blob_cur += metas[i].v_len;
        memcpy(out + meta_off + i * sizeof(uz_u2_meta_t), &me, sizeof(me));
    }

    int rc = uz_write_file(out_path, out, total);
    free(out); free(tens); free(metas); uz_free(in);
    return rc;
}

int uz_uleat2_info(const char* path) {
    uint8_t* buf = NULL; size_t len = 0;
    if (uz_read_file(path, &buf, &len) < 0) return -1;
    if (len < sizeof(uz_u2_header_t)) { uz_free(buf); return -2; }
    uz_u2_header_t hdr;
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != UZALEAT_MAGIC_UL2) { uz_free(buf); return -3; }
    printf("uleat2 magic=UL2 version=%u tensors=%u meta=%u total=%llu\n",
           hdr.version, hdr.n_tensors, hdr.n_meta, (unsigned long long)hdr.total_size);
    for (uint32_t i = 0; i < hdr.n_tensors && i < 64; i++) {
        uz_u2_tensor_t te;
        memcpy(&te, buf + (size_t)hdr.tensor_table_off + i * sizeof(te), sizeof(te));
        char name[128];
        uint32_t nl = te.name_len < 127 ? te.name_len : 127;
        memcpy(name, buf + te.name_off, nl); name[nl] = 0;
        printf("  [%u] %s dtype=%u nd=%u bytes=%llu dims=", i, name, te.dtype, te.ndim,
               (unsigned long long)te.data_bytes);
        for (uint32_t d = 0; d < te.ndim && d < 8; d++) printf("%llu%s", (unsigned long long)te.dims[d], d+1<te.ndim?"x":"");
        printf("\n");
    }
    uz_free(buf);
    return 0;
}

/* ULEAT2 loader wired to UTMS ai_buf ABI (1050-1063). No full f32/f64 model.
 * Weights are f16/quantized on disk; buf_load_file keeps load kernel-side. */
static int uz_dtype_to_ai(int dtype) {
    if (dtype == UZ_DTYPE_F16) return 1; /* AI_DTYPE_F16 */
    if (dtype == UZ_DTYPE_I8)  return 2;
    if (dtype == UZ_DTYPE_I4)  return 3;
    return 1;
}

int uz_model_find_tensor(uz_model_t* m, const char* name) {
    if (!m || !m->loaded || !m->tensors) return -1;
    for (uint32_t i = 0; i < m->n_tensors; i++) {
        if (strcmp(m->tensors[i].name, name) == 0) return (int)i;
    }
    return -1;
}
int uz_model_buf(uz_model_t* m, int idx) {
    if (!m || !m->loaded || idx < 0 || (uint32_t)idx >= m->n_tensors) return -1;
    return m->tensors[idx].buf_handle;
}

void uz_model_unload(uz_model_t* m) {
    if (!m) return;
    if (m->tensors) {
        for (uint32_t i = 0; i < m->n_tensors; i++) {
            if (m->tensors[i].buf_handle >= 0) {
                utms_ai_buf_destroy(m->tensors[i].buf_handle);
                m->tensors[i].buf_handle = -1;
            }
        }
        free(m->tensors);
        m->tensors = NULL;
    }
    m->loaded = 0; m->n_tensors = 0; m->n_meta = 0; m->model_path[0] = 0;
}

int uz_model_load_uleat2(const char* path, uz_model_t* m) {
    if (!m) return -1;
    memset(m, 0, sizeof(*m));
    uint8_t* buf = NULL; size_t len = 0;
    if (uz_read_file(path, &buf, &len) < 0) return -1;
    if (len < sizeof(uz_u2_header_t)) { uz_free(buf); return -2; }
    uz_u2_header_t hdr; memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != UZALEAT_MAGIC_UL2) { uz_free(buf); return -3; }
    m->n_tensors = hdr.n_tensors; m->n_meta = hdr.n_meta;
    strncpy(m->model_path, path, sizeof(m->model_path)-1);
    m->tensors = (uz_loaded_tensor_t*)malloc(sizeof(uz_loaded_tensor_t) * (hdr.n_tensors ? hdr.n_tensors : 1));
    if (!m->tensors) { uz_free(buf); return -4; }
    memset(m->tensors, 0, sizeof(uz_loaded_tensor_t) * (hdr.n_tensors ? hdr.n_tensors : 1));
    for (uint32_t i = 0; i < hdr.n_tensors; i++) m->tensors[i].buf_handle = -1;

    for (uint32_t i = 0; i < hdr.n_tensors; i++) {
        uz_u2_tensor_t te;
        memcpy(&te, buf + (size_t)hdr.tensor_table_off + i * sizeof(te), sizeof(te));
        uz_loaded_tensor_t* lt = &m->tensors[i];
        uint32_t nl = te.name_len < sizeof(lt->name)-1 ? te.name_len : (uint32_t)sizeof(lt->name)-1;
        memcpy(lt->name, buf + te.name_off, nl); lt->name[nl] = 0;
        lt->dtype = te.dtype; lt->ndim = te.ndim; lt->bytes = te.data_bytes;
        for (uint32_t d=0; d<8; d++) lt->dims[d] = te.dims[d];

        /* Create ai buffer and load tensor bytes directly from file (kernel-side). */
        int h = (int)utms_ai_buf_create((unsigned long)te.data_bytes, uz_dtype_to_ai((int)te.dtype));
        if (h < 0) {
            printf("uzaleat: buf_create failed for %s bytes=%llu rc=%d\n", lt->name, (unsigned long long)te.data_bytes, h);
            uz_model_unload(m); uz_free(buf); return -5;
        }
        lt->buf_handle = h;
        long rc = utms_ai_buf_load_file(h, 0, path, (unsigned long)te.data_off, (unsigned long)te.data_bytes);
        if (rc < 0) {
            /* Fallback: read via userspace then buf_write */
            uint8_t* tmp = (uint8_t*)malloc((size_t)te.data_bytes);
            if (!tmp) { uz_model_unload(m); uz_free(buf); return -6; }
            memcpy(tmp, buf + (size_t)te.data_off, (size_t)te.data_bytes);
            rc = utms_ai_buf_write(h, 0, tmp, (unsigned long)te.data_bytes);
            free(tmp);
            if (rc < 0) { printf("uzaleat: buf load failed %s rc=%ld\n", lt->name, rc); uz_model_unload(m); uz_free(buf); return -7; }
        }
    }
    m->loaded = 1;
    uz_free(buf);
    printf("uzaleat: loaded uleat2 %s tensors=%u\n", path, hdr.n_tensors);
    return 0;
}

int uz_puts(const char* s) { return (int)write(1, s, strlen(s)); }
int uz_put_u64(uint64_t v) {
    char buf[32]; int i = 0;
    if (v == 0) { buf[i++] = '0'; }
    else { char t[32]; int j = 0; while (v > 0) { t[j++] = '0' + (char)(v % 10); v /= 10; } while (j > 0) buf[i++] = t[--j]; }
    buf[i] = 0; return uz_puts(buf);
}
int uz_put_i64(int64_t v) { if (v < 0) { uz_puts("-"); return uz_put_u64((uint64_t)(-v)); } return uz_put_u64((uint64_t)v); }
int uz_streq(const char* a, const char* b) { while (*a && *b) { if (*a != *b) return 0; a++; b++; } return *a == *b; }
int uz_file_exists(const char* path) { struct stat st; return stat(path, &st) == 0; }
int uz_open_rd(const char* path) { return open(path, O_RDONLY, 0); }
int uz_open_wr(const char* path) { return open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644); }
int uz_close(int fd) { return close(fd); }
int uz_read(int fd, void* buf, uint32_t n) { return (int)read(fd, buf, n); }
int uz_write_fd(int fd, const void* buf, uint32_t n) { return (int)write(fd, buf, n); }
int uz_read_line(int fd, char* buf, int max) {
    int i = 0; if (max <= 1) return 0;
    while (i < max - 1) {
        char c; ssize_t r = read(fd, &c, 1);
        if (r <= 0) break;
        if (c == '\n') break;
        buf[i++] = c;
    }
    buf[i] = 0;
    return i;
}

/* Tokenizer format: "count\n" then "a b\n" per merge.
 * Packed record: u16 a_len, u16 b_len, a bytes, b bytes. */
typedef struct { uint8_t* ptr; uint32_t count; } uz_tok_blob_t;
static uz_tok_blob_t g_tok_blobs[8];

int uz_tok_load_handle(const char* path) {
    int h = -1;
    for (int i=0;i<8;i++) if (!g_tok_blobs[i].ptr) { h=i; break; }
    if (h < 0) return -1;
    uint8_t* buf = NULL; size_t len = 0;
    if (uz_read_file(path, &buf, &len) < 0) return -1;
    size_t i = 0; uint32_t count = 0;
    while (i < len && buf[i] >= '0' && buf[i] <= '9') { count = count * 10 + (buf[i] - '0'); i++; }
    while (i < len && (buf[i] == '\n' || buf[i] == '\r' || buf[i] == ' ')) i++;
    uint8_t* out = (uint8_t*)malloc(4 + len * 2 + count * 4);
    if (!out) { uz_free(buf); return -1; }
    uint32_t off = 0; uint32_t got = 0;
    for (uint32_t m = 0; m < count && i < len; m++) {
        size_t a0 = i;
        while (i < len && buf[i] != ' ' && buf[i] != '\n' && buf[i] != '\r') i++;
        size_t al = i - a0;
        while (i < len && buf[i] == ' ') i++;
        size_t b0 = i;
        while (i < len && buf[i] != '\n' && buf[i] != '\r') i++;
        size_t bl = i - b0;
        while (i < len && (buf[i] == '\n' || buf[i] == '\r')) i++;
        if (al == 0 && bl == 0) continue;
        out[off++] = (uint8_t)(al & 0xff); out[off++] = (uint8_t)((al >> 8) & 0xff);
        out[off++] = (uint8_t)(bl & 0xff); out[off++] = (uint8_t)((bl >> 8) & 0xff);
        for (size_t k = 0; k < al; k++) out[off++] = buf[a0 + k];
        for (size_t k = 0; k < bl; k++) out[off++] = buf[b0 + k];
        got++;
    }
    uz_free(buf);
    g_tok_blobs[h].ptr = out;
    g_tok_blobs[h].count = got;
    return h;
}
uint64_t uz_tok_handle_ptr(int h) { if (h<0||h>=8||!g_tok_blobs[h].ptr) return 0; return (uint64_t)(uintptr_t)g_tok_blobs[h].ptr; }
uint32_t uz_tok_handle_count(int h) { if (h<0||h>=8) return 0; return g_tok_blobs[h].count; }
void uz_tok_handle_free(int h) { if (h<0||h>=8||!g_tok_blobs[h].ptr) return; free(g_tok_blobs[h].ptr); g_tok_blobs[h].ptr=NULL; g_tok_blobs[h].count=0; }

int uz_tok_save(const char* path, const uint8_t* merges, uint32_t merge_count) {
    /* estimate size */
    size_t sz = 32;
    uint32_t off = 0;
    for (uint32_t m = 0; m < merge_count; m++) {
        uint16_t al = (uint16_t)(merges[off] | (merges[off+1] << 8));
        uint16_t bl = (uint16_t)(merges[off+2] | (merges[off+3] << 8));
        sz += (size_t)al + (size_t)bl + 4;
        off += 4 + al + bl;
    }
    char* out = (char*)malloc(sz);
    if (!out) return -1;
    int pos = 0;
    /* count */
    char tmp[16]; int ti=0; uint32_t v=merge_count; if(v==0) tmp[ti++]='0'; else { char r[16]; int rj=0; while(v){r[rj++]='0'+(v%10);v/=10;} while(rj) tmp[ti++]=r[--rj]; }
    for(int k=0;k<ti;k++) out[pos++]=tmp[k]; out[pos++]='\n';
    off = 0;
    for (uint32_t m = 0; m < merge_count; m++) {
        uint16_t al = (uint16_t)(merges[off] | (merges[off+1] << 8));
        uint16_t bl = (uint16_t)(merges[off+2] | (merges[off+3] << 8));
        off += 4;
        for (uint16_t k = 0; k < al; k++) out[pos++] = (char)merges[off++];
        out[pos++] = ' ';
        for (uint16_t k = 0; k < bl; k++) out[pos++] = (char)merges[off++];
        out[pos++] = '\n';
    }
    int rc = uz_write_file(path, (uint8_t*)out, (size_t)pos);
    free(out);
    return rc;
}
