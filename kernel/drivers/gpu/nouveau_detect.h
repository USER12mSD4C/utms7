#ifndef NOUVEAU_DETECT_H
#define NOUVEAU_DETECT_H

#include "../../../include/types.h"

u64 nouveau_is_gp107(u64 did);
u64 nouveau_is_supported(u64 vendor, u64 did);
u64 nouveau_is_gtx1050ti(u64 did);
u64 nouveau_mmio_bar(u64 did);
u64 nouveau_fb_bar(u64 did);
u64 nouveau_mmio_map_size(void);

#endif
