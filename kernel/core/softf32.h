#ifndef SOFTF32_H
#define SOFTF32_H
#include "../include/types.h"
u32 sf32_from_f16(u16 h);
u16 sf32_to_f16(u32 f);
u32 sf32_add(u32 a,u32 b);
u32 sf32_sub(u32 a,u32 b);
u32 sf32_mul(u32 a,u32 b);
u32 sf32_div(u32 a,u32 b);
u32 sf32_sqrt(u32 a);
u32 sf32_exp(u32 a);
u32 sf32_log(u32 a);
int sf32_gt(u32 a,u32 b);
int sf32_lt(u32 a,u32 b);
u32 sf32_from_i32(i32 v);
#endif
