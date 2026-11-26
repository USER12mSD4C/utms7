sc.false

// ULEAT2: little-endian, f16/int8/int4 weights. Magic 'UL2\0' = 0x00324C55.
// No f32/f64 full-model training payloads.

const UZ_MAGIC_UL2 = 0x00324C55;
const UZ_MAGIC_ULEAT_LEGACY = 0x554C4541;
const UZ_ULEAT2_VERSION = 1;
const UZ_DTYPE_F16 = 1;
const UZ_DTYPE_I8 = 2;
const UZ_DTYPE_I4 = 3;
const UZ_DTYPE_BF16 = 4;

struct UzU2Header {
    u32 magic;
    u32 ver;
    u32 flags;
    u32 n_tensors;
    u32 n_meta;
    u32 reserved;
    u64 tensor_table_off;
    u64 meta_off;
    u64 data_off;
    u64 total_size;
}

struct UzU2Tensor {
    u32 name_off;
    u32 name_len;
    u32 dtype;
    u32 ndim;
    u64 dims[8];
    u64 data_off;
    u64 data_bytes;
    u32 quant_group;
    u32 flags;
}

struct UzU2Meta {
    u32 key_off;
    u32 key_len;
    u32 val_off;
    u32 val_len;
}

fn uz_u2_header_valid(UzU2Header* h) -> u32 {
    if (h.magic != UZ_MAGIC_UL2) { return(0); }
    if (h.ver != UZ_ULEAT2_VERSION) { return(0); }
    if (h.tensor_table_off == 0 || h.data_off == 0) { return(0); }
    if (h.data_off > h.total_size) { return(0); }
    return(1);
}

fn uz_u2_dtype_ok(u32 dtype) -> u32 {
    if (dtype == UZ_DTYPE_F16) { return(1); }
    if (dtype == UZ_DTYPE_I8) { return(1); }
    if (dtype == UZ_DTYPE_I4) { return(1); }
    if (dtype == UZ_DTYPE_BF16) { return(1); }
    return(0);
}
