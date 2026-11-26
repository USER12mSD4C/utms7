#ifndef UTMS_LZ4_H
#define UTMS_LZ4_H
#include "../../include/types.h"

/* Small LZ4 block codec for in-kernel RAM compression. */
int lz4_compress_bound(int isize);
int lz4_compress(const void* src, int src_size, void* dst, int dst_capacity);
int lz4_decompress_safe(const void* src, int src_size, void* dst, int dst_capacity);

#endif
