#ifndef UZALEAT_H
#define UZALEAT_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UZALEAT_MAGIC_UL2 0x00324C55u /* 'UL2\0' */
#define UZALEAT_MAGIC_ULEAT 0x554C4541u /* legacy */
#define UZALEAT_ULEAT2_VERSION 1u

enum uz_dtype {
    UZ_DTYPE_F16 = 1,
    UZ_DTYPE_I8  = 2,
    UZ_DTYPE_I4  = 3,
    UZ_DTYPE_BF16 = 4,
    UZ_DTYPE_F32 = 5,
    UZ_DTYPE_F32_LEGACY = 16
};

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t flags;
    uint32_t n_tensors;
    uint32_t n_meta;
    uint32_t reserved;
    uint64_t tensor_table_off;
    uint64_t meta_off;
    uint64_t data_off;
    uint64_t total_size;
} uz_u2_header_t;

typedef struct {
    uint32_t name_off;
    uint32_t name_len;
    uint32_t dtype;
    uint32_t ndim;
    uint64_t dims[8];
    uint64_t data_off;
    uint64_t data_bytes;
    uint32_t quant_group;
    uint32_t flags;
} uz_u2_tensor_t;

typedef struct {
    uint32_t key_off;
    uint32_t key_len;
    uint32_t val_off;
    uint32_t val_len;
} uz_u2_meta_t;

typedef struct {
    uint32_t hidden;
    uint32_t layers;
    uint32_t vocab;
    uint32_t ctx;
    uint32_t tt_rank;
    uint32_t num_experts;
    uint32_t window;
    uint32_t update_interval;
} uz_model_config_t;

/* shim helpers */
int uz_read_file(const char* path, uint8_t** out, size_t* out_len);
int uz_write_file(const char* path, const uint8_t* data, size_t len);
void uz_free(void* p);
uint16_t uz_f32_to_f16(float v);
float uz_f16_to_f32(uint16_t h);
int uz_uleat_to_uleat2(const char* in_path, const char* out_path);
int uz_uleat2_info(const char* path);

#ifdef __cplusplus
}
#endif

#endif
