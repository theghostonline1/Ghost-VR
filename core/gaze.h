/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gaze.h: what follows the eyes, for both tracks (PS5XR and TGOVR's agent): the tracker's samples smoothed, held
 * through a blink, and given up for the middle of the view when they stop; and the cone around that direction as the
 * shaders want it (look.h look_area).
 *
 * The smoothing is mtp's for SummerLessonVR2 (GPL-3.0, agent/multiview.c inset_gaze, tuned on the headset there): a
 * "1 euro" filter (Casiez et al. 2012), slow while the eyes rest so the tracker's scatter (about 0.03 of tangent)
 * doesn't move the area, faster with their speed, and a jump (a saccade) taken at once.
 *
 * Directions are tangents in headset space: x right, y up, straight ahead 0. Freestanding C11 (no libc, no libm). */
#ifndef GV_GAZE_H
#define GV_GAZE_H

#include <stdint.h>

#define GAZE_HOLD_US 300000 /* no sample for this long (more than a blink): lost */
#define GAZE_LEAVE_S 0.5f   /* lost: to the middle in this time */
#define GAZE_COME_S 0.1f    /* found again: back in this time */
#define GAZE_WIDER 8.0f     /* degrees: the area in the middle is bigger by this while the eyes are lost */
#define GAZE_RIM 6.0f       /* degrees: the soft rim outside the area */
#define GAZE_JUMP 0.1f      /* of tangent: a saccade */

typedef struct {
    float at[2], speed[2]; /* the smoothed direction and its speed, a second */
    float follow;          /* 1 = on the gaze, 0 = in the middle */
    uint64_t sample_us, step_us;
    int seen;              /* a sample has come at all */
} gaze_state;

/* Once a frame. t: the newest sample (tangents), or 0 when none is new since the last frame. */
static inline void gaze_step(gaze_state *g, const float t[2], uint64_t now_us)
{
    float dt = g->step_us && now_us > g->step_us ? (float)(now_us - g->step_us) * 1e-6f : 1.0f / 90.0f;
    g->step_us = now_us;
    dt = dt < 0.001f ? 0.001f : dt > 0.1f ? 0.1f : dt;
    if (t && t[0] > -4.0f && t[0] < 4.0f && t[1] > -4.0f && t[1] < 4.0f) { /* (false for a NaN) */
        const float jx = t[0] - g->at[0], jy = t[1] - g->at[1];
        const int back = !g->seen || now_us - g->sample_us > GAZE_HOLD_US;
        if (back || jx * jx + jy * jy > GAZE_JUMP * GAZE_JUMP) {
            g->at[0] = t[0], g->at[1] = t[1], g->speed[0] = g->speed[1] = 0.0f;
        } else {
            const float tau = 6.2831853f * dt, as = tau * 0.3f / (tau * 0.3f + 1.0f); /* the speed at 0.3 Hz */
            g->speed[0] += as * (jx / dt - g->speed[0]), g->speed[1] += as * (jy / dt - g->speed[1]);
            const float v = __builtin_sqrtf(g->speed[0] * g->speed[0] + g->speed[1] * g->speed[1]);
            const float cut = tau * (0.1f + v), a = cut / (cut + 1.0f); /* 0.1 Hz at rest, 1 Hz more a tangent a second */
            g->at[0] += a * jx, g->at[1] += a * jy;
        }
        g->seen = 1, g->sample_us = now_us;
    }
    const int live = g->seen && now_us - g->sample_us <= GAZE_HOLD_US;
    g->follow += live ? dt / GAZE_COME_S : -dt / GAZE_LEAVE_S;
    g->follow = g->follow < 0.0f ? 0.0f : g->follow > 1.0f ? 1.0f : g->follow;
}

static inline float gaze_cos(float degrees)
{
    const float r = degrees * 0.017453293f, q = r * r;
    return 1.0f - q * (0.5f - q * (1.0f / 24 - q * (1.0f / 720 - q / 40320))); /* good to 1e-6 under 60 degrees */
}

/* look_area's n and edge for a cone of `size` degrees around tangents (x, y), soft over the rim. */
static inline void gaze_cone_at(float out[4], float x, float y, float size)
{
    const float in = gaze_cos(size), rim = gaze_cos(size + GAZE_RIM), k = 1.0f / (in - rim);
    const float l = k / __builtin_sqrtf(x * x + y * y + 1.0f);
    out[0] = x * l, out[1] = y * l, out[2] = l, out[3] = rim * k;
}

/* Hmd2's reading, sceHmd2GazeGetResult(param, result) (PS5VR's and mtp's layouts): the parameter 0x10 bytes (its size,
 * Hmd2's handle at +4), the result 0x38 (its size first): +4 the status (0 ok), +8 looks like the sample's time,
 * +0x10 1 = valid, +0x14 a unit direction in headset space, -z ahead. Valid results come only after
 * sceHmd2InternalGazeStart. gaze_sample: 1 and the tangents when a new valid sample is there (new: another time or
 * another direction, in case +8 isn't a time). */
typedef struct {
    uint64_t stamp;
    float dir[3];
} gaze_last;

static inline void gaze_ask(uint8_t param[0x10], uint8_t r[0x38], int32_t hmd)
{
    const uint32_t ps = 0x10, rs = 0x38;
    for (int i = 0; i < 0x10; i++)
        param[i] = 0;
    for (int i = 0; i < 0x38; i++)
        r[i] = 0;
    __builtin_memcpy(param, &ps, 4), __builtin_memcpy(param + 4, &hmd, 4), __builtin_memcpy(r, &rs, 4);
}

static inline int gaze_sample(int rc, const uint8_t r[0x38], gaze_last *last, float t[2])
{
    int32_t status;
    uint32_t valid;
    uint64_t stamp;
    float d[3];
    __builtin_memcpy(&status, r + 4, 4), __builtin_memcpy(&stamp, r + 8, 8);
    __builtin_memcpy(&valid, r + 0x10, 4), __builtin_memcpy(d, r + 0x14, 12);
    const int same = stamp == last->stamp && d[0] == last->dir[0] && d[1] == last->dir[1] && d[2] == last->dir[2];
    last->stamp = stamp, last->dir[0] = d[0], last->dir[1] = d[1], last->dir[2] = d[2];
    if (rc != 0 || status != 0 || valid != 1 || same || !(d[2] < -0.05f))
        return 0;
    t[0] = d[0] / -d[2], t[1] = d[1] / -d[2];
    return 1;
}

/* When the eye tracker may start: the headset worn for 5 s, and no start of hand tracking within the last 5 (both set
 * up the headset's cameras). calm: 0 at first. cameras_us: the last start of the other one, 0 = none. */
#define GAZE_SETTLE_US 5000000
static inline int gaze_may_start(uint64_t *calm, int worn, uint64_t cameras_us, uint64_t now_us)
{
    if (!worn || (cameras_us && now_us < cameras_us + GAZE_SETTLE_US)) {
        *calm = 0;
        return 0;
    }
    if (!*calm)
        *calm = now_us;
    return now_us - *calm >= GAZE_SETTLE_US;
}

/* 1 once, when the tracker has run for 30 s on a head and not one sample has come: eye tracking is off in the PS5's
 * settings or was never set up, and the player should hear it. since: 0 at first. */
#define GAZE_NONE_US 30000000
#define GAZE_NONE_SAY "Where you look: eye tracking is off. Turn it on in the PS5's Settings > Accessories > PlayStation VR2."
static inline int gaze_never(uint64_t *since, int worn, int sample, uint64_t now_us)
{
    if (sample || *since == UINT64_MAX) {
        *since = UINT64_MAX; /* it works (or it was said) */
        return 0;
    }
    if (!worn || !*since) {
        *since = worn ? now_us : 0;
        return 0;
    }
    if (now_us - *since < GAZE_NONE_US)
        return 0;
    *since = UINT64_MAX;
    return 1;
}

/* The area for the settings VRSET_AREA and VRSET_AREASIZE: 0 the whole picture, 1 the gaze (g; 0 = not tracked: the
 * middle), 2 the middle. down: tangents run down the view, as TGOVR's do. */
static inline void gaze_cone(float out[4], float area, float size, const gaze_state *g, int down)
{
    if (area < 1.0f) {
        out[0] = out[1] = out[2] = 0.0f, out[3] = -1.0f;
        return;
    }
    const float f = area < 2.0f ? (g ? g->follow : 0.0f) : 1.0f, on = area < 2.0f && g ? f : 0.0f;
    const float s = f * f * (3.0f - 2.0f * f);
    gaze_cone_at(out, on > 0.0f ? g->at[0] * s : 0.0f, on > 0.0f ? (down ? -g->at[1] : g->at[1]) * s : 0.0f,
                 size + GAZE_WIDER * (1.0f - s));
}

#endif
