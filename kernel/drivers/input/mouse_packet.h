#ifndef MOUSE_PACKET_H
#define MOUSE_PACKET_H

#include "../include/types.h"

u64 mouse_parse_btn(u64 b0);
u64 mouse_x_sign(u64 b0);
u64 mouse_y_sign(u64 b0);
u64 mouse_apply_delta(u64 pos, u64 delta, u64 sign, u64 limit);
u64 mouse_inv_y(u64 delta, u64 sign);

#endif
