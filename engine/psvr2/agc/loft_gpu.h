/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "../draw.h"

typedef struct loft_gpu loft_gpu;
enum { LOFT_GPU_TIMEOUT=-90 };
size_t loft_gpu_bytes(void);
// Memory belongs to the display worker, including every indirect register.
// No command may retain it after a successful draw or a clean failure.
int loft_gpu_start(loft_gpu *gpu,const loft_map *map,void *const images[3]);
int loft_gpu_draw(loft_gpu *gpu,int slot,const gw_view views[2],const gh_home *home,
                  const loft_layout *layout,const uint32_t *picture,uint64_t serial);
int loft_gpu_target(uint32_t out[8],const void *address);
