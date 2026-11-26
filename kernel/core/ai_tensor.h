#ifndef AI_TENSOR_H
#define AI_TENSOR_H

#include "../include/types.h"
#include "syscall.h"

#define AI_BUF_FLAG_FILEBACKED 1u
#define AI_BUF_FLAG_WINDOWED   2u

typedef struct {
    char path[256];
    u64 file_off;
    u64 file_len;
    u64 window_off; /* offset within buffer/file region currently mapped */
    u64 window_len;
} ai_buf_file_t;

void ai_tensor_init(void);

#endif
