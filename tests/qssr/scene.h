/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * scene.h: a small moving picture for QSSR on the Mac: a fine pattern that drifts, and a near square that moves the other
 * way over it. Drawn as a game would, one sample a pixel at the jittered place, with depth and motion; the finished picture
 * it is held to is the same scene with 64 samples a pixel. */
#ifndef QSSR_SCENE_H
#define QSSR_SCENE_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define SCENE_NEAR 0.1f
#define SCENE_FAR 1000.0f
typedef struct { uint16_t x, y; } scene_half; /* two of these for four numbers */

static inline uint16_t scene_to_half(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    const uint32_t sign = u >> 16 & 0x8000;
    int e = (int)(u >> 23 & 0xFF) - 112;
    const uint32_t m = u & 0x7FFFFF;
    if (e >= 31)
        return (uint16_t)(sign | 0x7BFF);
    if (e <= 0)
        return e < -10 ? (uint16_t)sign : (uint16_t)(sign | (m | 0x800000) >> (14 - e));
    const uint32_t r = (uint32_t)e << 10 | m >> 13;
    return (uint16_t)(sign | (r + (m >> 12 & 1)));
}
static inline float scene_halton(uint32_t i, uint32_t b)
{
    float f = 1, r = 0;
    for (; i; i /= b)
        f /= (float)b, r += f * (float)(i % b);
    return r;
}
/* where in its pixel picture n is sampled, from the middle, in the game's pixels */
static inline void scene_jitter(uint32_t n, float *x, float *y)
{
    *x = scene_halton(n % 32 + 1, 2) - 0.5f, *y = scene_halton(n % 32 + 1, 3) - 0.5f;
}
/* movement a picture, as a share of the height */
#define SCENE_BACK_X 0.0031f
#define SCENE_BACK_Y 0.0017f
#ifndef SCENE_NEAR_X
#define SCENE_NEAR_X -0.0047f
#endif
#define SCENE_NEAR_Y 0.0011f

static inline bool scene_front(float u, float v, float n)
{
    const float x = u - 1.05f - SCENE_NEAR_X * n, y = v - 0.45f - SCENE_NEAR_Y * n;
    const float s = 0.9553f * x + 0.2955f * y, t = -0.2955f * x + 0.9553f * y;
    return fabsf(s) < 0.22f && fabsf(t) < 0.22f;
}
static float scene_bright __attribute__((unused)) = 1;
static bool scene_reversed __attribute__((unused));
/* u, v: the place as a share of the height; n: the picture's number */
static inline void scene_at(float u, float v, float n, float c[3])
{
    if (scene_front(u, v, n)) {
        const float x = u - SCENE_NEAR_X * n, y = v - SCENE_NEAR_Y * n;
        const bool on = ((int)floorf(x * 28) + (int)floorf(y * 28)) & 1;
        c[0] = on ? 0.85f : 0.15f, c[1] = on ? 0.45f : 0.08f, c[2] = on ? 0.10f : 0.05f;
        return;
    }
    const float x = u - SCENE_BACK_X * n, y = v - SCENE_BACK_Y * n;
    const float ring = 0.5f + 0.5f * sinf(420.0f * (x * x + y * y) * 0.35f);
    const float line = fabsf(fmodf(x * 0.8f + y * 0.6f + 8, 0.05f) - 0.025f) < 0.0016f ? 1.0f : 0.0f; /* thin wires */
    c[0] = 0.10f + 0.35f * ring, c[1] = 0.20f + 0.30f * (1 - ring), c[2] = 0.35f + 0.2f * v;
    for (int i = 0; i < 3; i++)
        c[i] += line * (0.95f - c[i]);
}
static inline void scene_draw(uint32_t n, uint32_t w, uint32_t h, float jx, float jy, scene_half *color, scene_half *motion, float *depth)
{
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            const float u = ((float)x + 0.5f + jx) / (float)h, v = ((float)y + 0.5f + jy) / (float)h;
            float c[3];
            scene_at(u, v, (float)n, c);
            const size_t i = (size_t)y * w + x;
            color[2 * i].x = scene_to_half(c[0] * scene_bright), color[2 * i].y = scene_to_half(c[1] * scene_bright);
            color[2 * i + 1].x = scene_to_half(c[2] * scene_bright), color[2 * i + 1].y = scene_to_half(1);
            const bool f = scene_front(u, v, (float)n);
            /* from here to where it was a picture ago, in the game's pixels, as games give it to DLSS and FSR */
            motion[i].x = scene_to_half(-(f ? SCENE_NEAR_X : SCENE_BACK_X) * (float)h);
            motion[i].y = scene_to_half(-(f ? SCENE_NEAR_Y : SCENE_BACK_Y) * (float)h);
            const float z = f ? 2.0f : 20.0f; /* the usual depth: 0 near, 1 far */
            depth[i] = scene_reversed ? 1 - SCENE_FAR / (SCENE_FAR - SCENE_NEAR) * (1 - SCENE_NEAR / z) : SCENE_FAR / (SCENE_FAR - SCENE_NEAR) * (1 - SCENE_NEAR / z);
        }
}

#endif
