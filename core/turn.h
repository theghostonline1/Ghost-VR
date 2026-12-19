/* What made pictures (frame generation) need on both tracks before and after the GPU's passes: how the head's turn moves
 * a picture, and when two pictures are of different scenes. The passes: pc/ps5xr/runtime/shaders/made.comp for PC VR,
 * flat and Quest games, ps4/gpu/made.c for PS4 games.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#pragma once

#define TURN_GRID 33  /* points across and down an eye */
#define TURN_LUT 512  /* steps of a warp's inverse */

/* What the finest level's cells saw: all of them; badly matched; with something to see in them, and of those the ones
 * whose match isn't one (off by more than half of their own contrast). */
typedef struct { unsigned cells, lost, seen, wrong; } turn_found;

/* Another scene: this share of what there is to see matches nothing (recordings, 33 ms apart: 86% at most within one,
 * 98% at least across a cut). A picture with next to nothing in it is none. */
static inline int turn_is_cut(const turn_found *f) { return f->seen > f->cells / 50 && (float)f->wrong > 0.93f * (float)f->seen; }

/* q = a* b: from b's view into a's (unit quaternions) */
static inline void turn_between(const float a[4], const float b[4], float q[4])
{
    const float x = -a[0], y = -a[1], z = -a[2], w = a[3];
    q[0] = w * b[0] + x * b[3] + y * b[2] - z * b[1];
    q[1] = w * b[1] - x * b[2] + y * b[3] + z * b[0];
    q[2] = w * b[2] + x * b[1] - y * b[0] + z * b[3];
    q[3] = w * b[3] - x * b[0] - y * b[1] - z * b[2];
}

static inline float turn_w_of(const float *t, float u) /* past the picture's edge as it goes, so what leaves it is outside */
{
    if (!t || u <= 0.0f || u >= 1.0f)
        return u;
    const float at = u * TURN_LUT;
    const int i = (int)at;
    return t[i] + (t[i + 1] - t[i]) * (at - (float)i);
}

/* One eye: where each point of the newer view lies in the older one, the head's turn (and another field of view) alone.
 * at: the tangents right and down of the grid's points in the newer view; q: turn_between(older, newer); was: the older
 * view's edges (left, right, up, down, all positive); w_of_u: its warp's inverse across and down, 0 without one; w, h:
 * the picture. out: pixels to add, two floats a point, `stride` points a row. Back: the farthest any of them moved. */
static inline float turn_grid(float *out, int stride, const float at[2][TURN_GRID], const float q[4], const float was[4],
                              const float *const w_of_u[2], float w, float h)
{
    float most = 0;
    for (int y = 0; y < TURN_GRID; y++)
        for (int x = 0; x < TURN_GRID; x++) {
            const float d[3] = {at[0][x], -at[1][y], -1.0f};
            float *t = out + (y * stride + x) * 2;
            const float c[3] = {2 * (q[1] * d[2] - q[2] * d[1]), 2 * (q[2] * d[0] - q[0] * d[2]), 2 * (q[0] * d[1] - q[1] * d[0])};
            const float o[3] = {d[0] + q[3] * c[0] + q[1] * c[2] - q[2] * c[1], d[1] + q[3] * c[1] + q[2] * c[0] - q[0] * c[2],
                                d[2] + q[3] * c[2] + q[0] * c[1] - q[1] * c[0]};
            if (o[2] > -0.05f) { /* behind */
                t[0] = t[1] = 1e5f;
                continue;
            }
            const float ux = (o[0] / -o[2] + was[0]) / (was[0] + was[1]), uy = (o[1] / o[2] + was[2]) / (was[2] + was[3]);
            t[0] = (turn_w_of(w_of_u[0], ux) - (float)x / (TURN_GRID - 1)) * w;
            t[1] = (turn_w_of(w_of_u[1], uy) - (float)y / (TURN_GRID - 1)) * h;
            const float a = t[0] < 0 ? -t[0] : t[0], b = t[1] < 0 ? -t[1] : t[1], far = a > b ? a : b;
            if (far > most && far < 1e4f)
                most = far;
        }
    return most;
}
