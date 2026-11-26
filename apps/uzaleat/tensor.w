sc.false

// Tensor descriptor wrapper. Adapts to future handle-based UTMS tensor/buffer
// syscalls. Current UTMS AI syscalls are i32 copy-in/out, 64K elem max.

const UZ_DTYPE_F16 = 1;
const UZ_DTYPE_I8 = 2;
const UZ_DTYPE_I4 = 3;
const UZ_DTYPE_BF16 = 4;
const UZ_DTYPE_F32_LEGACY = 16;

struct UzTensorDesc {
    u32 dtype;
    u32 ndim;
    u32 flags;
    u32 reserved;
    u64 dims[8];
    u64 strides[8];
    u64 byte_off;
    u64 byte_len;
    u64 buf_handle;   // 0 = host ptr/file-backed; future UTMS handle
    u64 host_ptr;
}

fn uz_dtype_nbytes(u32 dtype) -> u32 {
    if (dtype == UZ_DTYPE_F16) { return(2); }
    if (dtype == UZ_DTYPE_BF16) { return(2); }
    if (dtype == UZ_DTYPE_I8) { return(1); }
    if (dtype == UZ_DTYPE_I4) { return(0); }
    if (dtype == UZ_DTYPE_F32_LEGACY) { return(4); }
    return(0);
}

fn uz_tensor_numel(UzTensorDesc* t) -> u64 {
    u64 n = 1;
    for (u32 i = 0; i < t.ndim && i < 8; i++) {
        u64 d = t.dims[i];
        if (d == 0) { return(0); }
        n = n * d;
    }
    return(n);
}

fn uz_tensor_nbytes(UzTensorDesc* t) -> u64 {
    u64 n = uz_tensor_numel(t);
    if (t.dtype == UZ_DTYPE_I4) { return((n + 1) / 2); }
    u32 b = uz_dtype_nbytes(t.dtype);
    return(n * (u64)b);
}

fn uz_tensor_init(UzTensorDesc* t, u32 dtype, u32 ndim, u64* dims, u64 buf_handle, u64 host_ptr, u64 byte_off) -> u32 {
    t.dtype = dtype;
    t.ndim = ndim;
    t.flags = 0;
    t.reserved = 0;
    t.buf_handle = buf_handle;
    t.host_ptr = host_ptr;
    t.byte_off = byte_off;
    for (u32 i = 0; i < 8; i++) { t.dims[i] = 0; t.strides[i] = 0; }
    for (u32 i = 0; i < ndim && i < 8; i++) { t.dims[i] = dims[i]; }
    u64 stride = 1;
    i32 j = (i32)ndim - 1;
    while (j >= 0) {
        t.strides[(u32)j] = stride;
        stride = stride * t.dims[(u32)j];
        j = j - 1;
    }
    t.byte_len = uz_tensor_nbytes(t);
    return(1);
}
