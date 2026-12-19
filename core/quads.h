/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * quads.h: quad views, the sizes and places of their four pictures. A game that can draws each eye twice: all of the
 * view with few pixels, and a part of it sharp, where the player looks or in the middle. The compositor lays the sharp
 * one into the wide one with a soft rim.
 *
 * Tangents as everywhere here: out from straight ahead, {left, right, up, down}, all positive for an ordinary eye. The
 * sharp part's can be negative (a part all on one side of straight ahead). Freestanding C11 (no libc, no libm). */
#ifndef GV_QUADS_H
#define GV_QUADS_H

#include <stdint.h>

enum { QUADS_OFF, QUADS_EYES, QUADS_MIDDLE }; /* VRSET_QUADS */

/* How many pixels of the full picture's width the wide one gets, and how much of the view (across and down, in
 * tangents) the sharp one covers at the full picture's density. Work left of a full picture's pixels: where you look
 * 41 % (balanced), 27 %, 67 %; the middle, which the eyes leave, bigger: 50 %, 34 %, 78 %. */
typedef struct {
    float wide, part;
} quads_plan;

static inline quads_plan quads_for(int how, int detail)
{
    static const quads_plan eyes[3] = {{0.5f, 0.4f}, {0.4f, 0.33f}, {0.65f, 0.5f}};
    static const quads_plan middle[3] = {{0.5f, 0.5f}, {0.4f, 0.42f}, {0.65f, 0.6f}};
    const int i = detail < 0 || detail > 2 ? 0 : detail;
    return how == QUADS_MIDDLE ? middle[i] : eyes[i];
}

/* A picture's side: whole steps of 16, as games like them. */
static inline uint32_t quads_px(uint32_t full, float share)
{
    const uint32_t px = ((uint32_t)((float)full * share) + 8u) & ~15u;
    return px < 64u ? 64u : px;
}

/* One axis: `part` of the view lo + hi around `at` (positive toward hi), moved to stay inside the view, not cut. It moves
 * in whole texels of its own (px of them), so a texel keeps looking in the same direction while the part follows the
 * eyes: still things don't crawl. out[0] toward lo, out[1] toward hi. */
static inline void quads_axis(float out[2], float lo, float hi, float at, float part, uint32_t px)
{
    const float w = (lo + hi) * part, step = w / (float)(px ? px : 1);
    float a = at - 0.5f * w;
    a = a < -lo ? -lo : a > hi - w ? hi - w : a;
    const float n = a / step;
    int32_t k = (int32_t)(n < 0.0f ? n - 0.5f : n + 0.5f);
    if ((float)k * step < -lo)
        k++;
    if ((float)k * step + w > hi)
        k--;
    if ((float)k * step >= -lo) /* (a part that leaves less than a texel of room stays where it is) */
        a = (float)k * step;
    out[0] = -a;
    out[1] = a + w;
}

/* The sharp part of an eye's view `tan` around `at` (x right, y up), px x py texels. */
static inline void quads_part(float out[4], const float tan[4], const float at[2], float part, uint32_t px, uint32_t py)
{
    float v[2];
    quads_axis(out, tan[0], tan[1], at[0], part, px);
    quads_axis(v, tan[3], tan[2], at[1], part, py); /* down to up */
    out[2] = v[1], out[3] = v[0];
}

#endif
