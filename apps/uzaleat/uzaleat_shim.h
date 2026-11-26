#ifndef UZALEAT_SHIM_H
#define UZALEAT_SHIM_H
#include <stdint.h>
#include <stddef.h>

int uz_read_file(const char* path, uint8_t** out, size_t* out_len);
int uz_write_file(const char* path, const uint8_t* data, size_t len);
void uz_free(void* p);
uint16_t uz_f32_to_f16(float v);
float uz_f16_to_f32(uint16_t h);
int uz_uleat_to_uleat2(const char* in_path, const char* out_path);
int uz_uleat2_info(const char* path);

int uz_puts(const char* s);
int uz_put_u64(uint64_t v);
int uz_put_i64(int64_t v);
int uz_streq(const char* a, const char* b);
int uz_file_exists(const char* path);
int uz_read_line(int fd, char* buf, int max);
int uz_open_rd(const char* path);
int uz_open_wr(const char* path);
int uz_close(int fd);
int uz_read(int fd, void* buf, uint32_t n);
int uz_write_fd(int fd, const void* buf, uint32_t n);

/* Tokenizer blob handle API (Wand-friendly, no out-pointers needed). */
int uz_tok_load_handle(const char* path);
uint64_t uz_tok_handle_ptr(int h);
uint32_t uz_tok_handle_count(int h);
void uz_tok_handle_free(int h);
int uz_tok_save(const char* path, const uint8_t* merges, uint32_t merge_count);

/* ULEAT2 -> ai buffer loader (uses uSYS_ai_buf_* 1050-1063) */
typedef struct {
    char name[96];
    uint32_t dtype;
    uint32_t ndim;
    uint64_t dims[8];
    uint64_t bytes;
    int buf_handle; /* UTMS ai_buf handle, -1 if not loaded */
} uz_loaded_tensor_t;

typedef struct {
    int loaded;
    uint32_t n_tensors;
    uint32_t n_meta;
    uz_loaded_tensor_t* tensors;
    char model_path[256];
} uz_model_t;

int uz_model_load_uleat2(const char* path, uz_model_t* m);
void uz_model_unload(uz_model_t* m);
int uz_model_find_tensor(uz_model_t* m, const char* name);
int uz_model_buf(uz_model_t* m, int idx);
#endif
