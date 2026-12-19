/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * up_plan.h: where the AI's sharp part lies, and which eye a picture is. Plain C, tested on the Mac
 * (tests/pc/test_upscale_plan.c). */
#ifndef UP_PLAN_H
#define UP_PLAN_H

#include <math.h>
#include <stdint.h>
#include <string.h>

/* One axis of a sharp part: in the game's pixels and in the finished picture's. `slip`: how far, in the game's pixels, its
 * first finished pixel lies past the place its first game pixel says (0 where both grids meet). */
typedef struct {
    int32_t in0, in_n, out0, out_n;
    float slip;
} up_axis;

/* The step, in the game's pixels, at which both grids meet: 2 for 1.5x, 1 for 2x, 10 for 1.7x. 8 when none is near. */
static inline int32_t up_step(int32_t in, int32_t out)
{
    const double s = (double)out / in;
    for (int32_t k = 1; k <= 24; k++)
        if (fabs(k * s - floor(k * s + 0.5)) < 0.004)
            return k;
    return 8;
}

/* `share` of the axis around `at` (0..1). `was` is the last frame's first game pixel (-1 for none): the part stays until
 * the eyes are a tenth of it away from its middle, so it doesn't creep with every tremble. */
static inline up_axis up_axis_for(int32_t in, int32_t out, float at, float share, int32_t was)
{
    up_axis a = {0, in, 0, out, 0.0f};
    const int32_t step = up_step(in, out);
    const double s = (double)out / in;
    int32_t n = (int32_t)((double)in * share / step + 0.999) * step;
    n = n < 32 ? (32 + step - 1) / step * step : n;
    if (n >= in)
        return a;
    const int32_t most = (in - n) / step * step;
    double want = (double)at * in - 0.5 * n;
    if (was >= 0 && was <= most && was % step == 0 && fabs(want - was) < 0.1 * n)
        want = was;
    int32_t at0 = (int32_t)floor(want / step + 0.5) * step;
    at0 = at0 < 0 ? 0 : at0 > most ? most : at0;
    a.in0 = at0, a.in_n = n;
    a.out0 = (int32_t)floor(at0 * s + 0.5), a.out_n = (int32_t)floor(n * s + 0.5);
    a.out_n = a.out0 + a.out_n > out ? out - a.out0 : a.out_n;
    a.slip = (float)(a.out0 / s - at0);
    return a;
}

/* -- which eye a picture is ---------------------------------------------------------------------------------------------
 * The upscaler's interface doesn't say. Both eyes look straight ahead from a place left or right of their picture's middle
 * (a lens shows less toward the nose), by about a fifth of the picture between them, so the left eye's picture has the same
 * scene further right. Pictures are told apart as 64 x 8 cells of brightness (shaders/cells.hlsl): of two drawn one after
 * the other by different contexts, the one whose scene lies further right is the left eye's. */
enum { UP_CELLS_X = 64, UP_CELLS_Y = 8, UP_CELLS = UP_CELLS_X * UP_CELLS_Y, UP_LOOK = 22, UP_EYES_CTX = 8, UP_EYES_SURE = 3 };

/* How many cells further right `b`'s scene lies than `a`'s, 0 when that can't be told */
static inline int up_shift(const float *a, const float *b)
{
    float best = -2.0f, still = -2.0f;
    int at = 0;
    for (int s = -UP_LOOK; s <= UP_LOOK; s++) { /* a[x] against b[x + s] */
        double sab = 0, saa = 0, sbb = 0;
        for (int y = 0; y < UP_CELLS_Y; y++) {
            const int x0 = s < 0 ? -s : 0, x1 = s > 0 ? UP_CELLS_X - s : UP_CELLS_X, n = x1 - x0;
            double ma = 0, mb = 0;
            for (int x = x0; x < x1; x++)
                ma += a[y * UP_CELLS_X + x], mb += b[y * UP_CELLS_X + x + s];
            ma /= n, mb /= n;
            for (int x = x0; x < x1; x++) {
                const double p = a[y * UP_CELLS_X + x] - ma, q = b[y * UP_CELLS_X + x + s] - mb;
                sab += p * q, saa += p * p, sbb += q * q;
            }
        }
        const double n = UP_CELLS_Y * (UP_CELLS_X - (s < 0 ? -s : s));
        if (saa / n < 4e-6 || sbb / n < 4e-6) /* a plain wall, a black screen */
            return 0;
        const float r = (float)(sab / sqrt(saa * sbb));
        if (r > best)
            best = r, at = s;
        if (s == 0)
            still = r;
    }
    return best > 0.6f && best > still + 0.05f ? at : 0;
}

typedef struct {
    const void *ctx[UP_EYES_CTX];
    int8_t score[UP_EYES_CTX]; /* above 0 the left eye's, below the right's */
    const void *last;
    float cells[UP_CELLS];
} up_eyes;

static inline int8_t *up_eyes_score(up_eyes *e, const void *ctx)
{
    int free_at = -1;
    for (int i = 0; i < UP_EYES_CTX; i++) {
        if (e->ctx[i] == ctx)
            return &e->score[i];
        if (!e->ctx[i] && free_at < 0)
            free_at = i;
    }
    if (free_at < 0)
        return NULL;
    e->ctx[free_at] = ctx, e->score[free_at] = 0;
    return &e->score[free_at];
}
/* a context's picture, in the order they were drawn */
static inline void up_eyes_saw(up_eyes *e, const void *ctx, const float *cells)
{
    if (e->last && e->last != ctx) {
        const int s = up_shift(e->cells, cells); /* this one's scene further right: the left eye's */
        int8_t *me = up_eyes_score(e, ctx), *it = up_eyes_score(e, e->last);
        if (me && it && (s >= 3 || s <= -3)) {
            const int d = s > 0 ? 1 : -1;
            *me = (int8_t)(*me + d > 8 ? 8 : *me + d < -8 ? -8 : *me + d);
            *it = (int8_t)(*it - d > 8 ? 8 : *it - d < -8 ? -8 : *it - d);
        }
    }
    e->last = ctx;
    memcpy(e->cells, cells, sizeof e->cells);
}
/* 0 left, 1 right, -1 not known: one context that draws both eyes in turn, or too little seen yet */
static inline int up_eyes_which(up_eyes *e, const void *ctx)
{
    const int8_t *s = up_eyes_score(e, ctx);
    return !s ? -1 : *s >= UP_EYES_SURE ? 0 : *s <= -UP_EYES_SURE ? 1 : -1;
}
static inline void up_eyes_gone(up_eyes *e, const void *ctx)
{
    for (int i = 0; i < UP_EYES_CTX; i++)
        if (e->ctx[i] == ctx)
            e->ctx[i] = NULL, e->score[i] = 0;
    if (e->last == ctx)
        e->last = NULL;
}

/* -- the parts of a picture ------------------------------------------------------------------------------------------- */
typedef struct {
    int n; /* 0: no part (the whole picture, or none of it), 1, or 2 for both eyes side by side */
    up_axis x[2], y[2];
} up_parts;

/* A picture of `in` drawn for `out`. at[eye] as in gvr_upscale; which: up_eyes_which(). `was`: the last frame's. */
static inline up_parts up_parts_for(const int32_t in[2], const int32_t out[2], const float at[2][2], float share, float aspect,
                                    int which, const up_parts *was)
{
    up_parts p = {0};
    const float is = (float)out[0] / (float)out[1];
    if (!(share > 0.0f) || share >= 0.9f || !(aspect > 0.0f))
        return p;
    if (fabsf(is - aspect * 2.0f) < aspect * 0.12f && !(in[0] & 1) && !(out[0] & 1)) { /* side by side; 16:9 is 1.8 of the headset's */
        for (int e = 0; e < 2; e++) {
            const int32_t half = out[0] / 2, ih = in[0] / 2;
            p.x[e] = up_axis_for(ih, half, at[e][0], share, was && was->n == 2 ? was->x[e].in0 - (e ? ih : 0) : -1);
            p.y[e] = up_axis_for(in[1], out[1], at[e][1], share, was && was->n == 2 ? was->y[e].in0 : -1);
            p.x[e].in0 += e ? ih : 0, p.x[e].out0 += e ? half : 0;
        }
        p.n = 2;
        return p;
    }
    if (is > aspect * 1.3f || is < aspect / 1.3f) /* a flat screen, a scope, a mirror: not an eye's picture */
        return p;
    float mx = at[which == 1][0], my = at[which == 1][1], wide = share;
    if (which < 0) { /* either eye's place */
        mx = 0.5f * (at[0][0] + at[1][0]), my = 0.5f * (at[0][1] + at[1][1]);
        wide += fabsf(at[0][0] - at[1][0]);
    }
    p.x[0] = up_axis_for(in[0], out[0], mx, wide, was && was->n == 1 ? was->x[0].in0 : -1);
    p.y[0] = up_axis_for(in[1], out[1], my, share, was && was->n == 1 ? was->y[0].in0 : -1);
    p.n = p.x[0].in_n < in[0] || p.y[0].in_n < in[1];
    return p;
}

/* What our passes multiply a game's colours by. Their curve holds up to a thousand times white, and a game that lights in
 * real units goes far past it: the exposure follows down, and back up to 1. `cells`: the curve's means, at exposure `at`. */
static inline float up_expose(const float *cells, float at, float now)
{
    double sum = 0;
    for (int i = 0; i < UP_CELLS; i++) {
        const double v = cells[i] < 0 ? 0 : cells[i] > 0.999f ? 0.999 : (double)cells[i];
        sum += log(v / (1 - v) + 1e-4);
    }
    const float mean = (float)exp(sum / UP_CELLS) / at; /* of the game's own colours */
    if (mean * now <= 1.0f && (mean * now >= 0.05f || now >= 1.0f))
        return now;
    const float want = 0.4f / mean;
    return want > 1.0f ? 1.0f : want < 1e-6f ? 1e-6f : want;
}

/* FidelityFX's own jitter: Halton 2 and 3, 8 places for every finished pixel a game pixel covers */
static inline float up_halton(int32_t i, int32_t base)
{
    float f = 1.0f, r = 0.0f;
    for (; i > 0; i /= base)
        f /= (float)base, r += f * (float)(i % base);
    return r;
}

#endif
