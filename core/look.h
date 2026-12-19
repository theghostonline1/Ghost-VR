/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * look.h: the colour controls' maths, one text for both compositors: TGOVR's (ps4/gpu/compose.c, C built for the
 * PS4's GPU) and PS5XR's (pc/ps5xr/runtime/shaders/layer.comp, GLSL), so a step looks the same in every game.
 * Only what both languages read: float functions, no pointers, no structs. The C side defines LOOK_FN,
 * LOOK_POW, LOOK_FLOOR and LOOK_SQRT before including it when the defaults don't fit (GLSL: float, pow, floor, sqrt).
 *
 * Everything works on display-encoded values (sRGB, 0..1), one channel at a time, in this order: gain, contrast,
 * mid tones, dark lift, black level. Saturation comes last and needs all three (look_sat). Black stays black
 * through every step but the black level, which is there to lift it: PS VR2's OLED pixels that are fully off are
 * slow to light, which smears dark edges on head turns.
 * White stays white except through the gain, so nothing clips that the game didn't clip. */
#ifndef GV_LOOK_H
#define GV_LOOK_H

#ifndef LOOK_FN
#define LOOK_FN static inline float
#endif
#ifndef LOOK_POW
#define LOOK_POW __builtin_powf
#endif
#ifndef LOOK_FLOOR
#define LOOK_FLOOR __builtin_floorf
#endif
#ifndef LOOK_SQRT
#define LOOK_SQRT __builtin_sqrtf
#endif

LOOK_FN look_sat01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

/* One channel. contrast -1..1 (0 = none): an S curve with its ends fixed, or the opposite one. inv_gamma 1 = none.
 * lift 0..1: up to 2.5 times the slope at black, gone by the bright half. black 0..0.05: the lowest value shown. */
LOOK_FN look_tone(float v, float gain, float contrast, float inv_gamma, float lift, float black)
{
    v = look_sat01(v * gain);
    v = v + contrast * (v * v * (3.0f - 2.0f * v) - v);
    if (inv_gamma != 1.0f)
        v = v > 0.0f ? LOOK_POW(v, inv_gamma) : 0.0f;
    v = v + 1.5f * lift * v * (1.0f - v) * (1.0f - v) * (1.0f - v);
    return look_sat01(black + v * (1.0f - black));
}

LOOK_FN look_luma(float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }

LOOK_FN look_sat(float v, float luma, float saturation) { return look_sat01(luma + (v - luma) * saturation); }

/* Linear light above `knee` (0..1) rolled off towards 1 instead of cut there: a float picture's highlights keep
 * some of their shape. knee >= 1 = the plain cut. The slope is 1 at the knee. 1 - u/(1+u) rather than exp: the
 * same shape, no transcendental. */
LOOK_FN look_knee(float x, float knee)
{
    if (knee >= 1.0f || x <= knee)
        return x;
    float u = (x - knee) / (1.0f - knee);
    return knee + (1.0f - knee) * (u / (1.0f + u));
}

/* Interleaved gradient noise (Jimenez 2014), -0.5..0.5, the same for a pixel every frame: dither for the last bit. */
LOOK_FN look_noise(float x, float y)
{
    float a = 0.06711056f * x + 0.00583715f * y;
    a = 52.9829189f * (a - LOOK_FLOOR(a));
    return a - LOOK_FLOOR(a) - 0.5f;
}

/* The sharp area: how much (0..1) a pixel gets of the sharpening and the better upscaler, by the angle between the
 * way to it, (x, y, 1) in tangents, and the area's middle: 1 in the middle, 0 past the rim, smooth between.
 * n and edge come from core/gaze.h gaze_cone; n = 0 and edge = -1 is the whole picture. */
LOOK_FN look_area(float x, float y, float nx, float ny, float nz, float edge)
{
    float c = look_sat01((x * nx + y * ny + nz) / LOOK_SQRT(x * x + y * y + 1.0f) - edge);
    return c * c * (3.0f - 2.0f * c);
}

#endif
