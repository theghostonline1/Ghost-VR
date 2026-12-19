/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * stand_in.h: what the stand-in upscaler has seen (its exported `stand`). */
#ifndef STAND_IN_H
#define STAND_IN_H
#include <stdint.h>
typedef struct {
    int32_t creates, alive, dispatches, resets, key;
    uint32_t flags, cap[2], in[2], out[2];
    float jitter[2], mv_scale[2], fov;
    void *output;
} stand_seen;
#endif
