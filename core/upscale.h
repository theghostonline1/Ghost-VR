/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * upscale.h: what the upscaler DLL (pc/upscale, inside a PC game) and PS5XR tell each other, once for every picture the
 * game hands over. The DLL finds it as wineopenxr.dll's gvrUpscale(); PS5XR answers from the player's settings and eyes
 * (xr_upscale.c). Both sides are 64-bit and read the first `size` bytes. Freestanding. */
#ifndef GV_UPSCALE_H
#define GV_UPSCALE_H

#include <stdint.h>
#include "qssr_ask.h"

/* The back ends. All of them speak AMD's FidelityFX interface, so one more is one more file beside the DLL. */
enum {
    UP_LIGHT, /* ours: no AI, every game and GPU */
    UP_FSR4,
    UP_FSR3,
    UP_DLSS, /* from the player's own files */
    UP_QSSR, /* Sony's for the standard PS5, from the player's own copy of its library */
    UP_BACKENDS
};
enum { UP_EYES, UP_MIDDLE, UP_WHOLE }; /* where the AI draws */

typedef struct {
    uint32_t size;
    /* from PS5XR */
    uint32_t running;   /* a headset session shows the game's pictures */
    int32_t backend;    /* the player's pick, as up_picked() reads it: 0 the best there is */
    int32_t where;      /* UP_EYES... */
    float part;         /* the sharp part's share of a picture's side */
    float at[2][2];     /* left and right eye: its middle in the eye's picture, 0..1 from the top left corner */
    float aspect;       /* an eye's picture, width over height */
    /* from the DLL */
    int32_t used;       /* the back end that drew the last picture, -1 before one */
    uint32_t has;       /* the back ends there are, 1 << UP_... */
    uint32_t in[2], out[2]; /* the game's picture and the finished one */
    uint32_t parts;     /* sharp parts in it, 0 for none or all of it */
    float ms;           /* GPU time of a picture, 0 unknown */
    char say[200];      /* a line for the log, empty for none */
} gvr_upscale;

/* the player's pick to a back end: the settings list is "best", FSR 4, FSR 3, DLSS, light, QSSR (the newest last: a pick is
 * stored as its number) */
static inline int up_picked(int pick)
{
    static const int8_t b[6] = {-1, UP_FSR4, UP_FSR3, UP_DLSS, UP_LIGHT, UP_QSSR};
    return pick < 0 || pick > 5 ? -1 : b[pick];
}
/* The one to draw with: the pick if it's there and hasn't failed, else the best one left. Light always is. QSSR only as a
 * pick: it hasn't run in a game on a console yet, and nobody's game changes unasked. Then it goes first in `best`. */
static inline int up_choose(int pick, uint32_t has, uint32_t failed)
{
    static const int8_t best[3] = {UP_FSR4, UP_DLSS, UP_FSR3};
    const int p = up_picked(pick);
    has &= ~failed;
    if (p == UP_LIGHT || (p > 0 && (has >> p & 1)))
        return p;
    for (int i = 0; i < 3; i++)
        if (has >> best[i] & 1)
            return best[i];
    return UP_LIGHT;
}
/* Whether a back end draws a picture of that size at all. QSSR has limits of its own: the game's picture is a fifth of a
 * side at least, and no bigger than what QSSR draws, which ends at 3840x2160 (qssr_size). */
static inline int up_fits(int b, const int32_t in[2], const int32_t out[2])
{
    uint32_t drawn[2];
    if (b != UP_QSSR)
        return 1;
    if (in[0] < 1 || in[1] < 1 || in[0] > out[0] || in[1] > out[1])
        return 0;
    qssr_size((const uint32_t[2]){(uint32_t)out[0], (uint32_t)out[1]}, drawn);
    return in[0] <= (int32_t)drawn[0] && in[1] <= (int32_t)drawn[1] && in[0] * QSSR_LEAST_SHARE >= (int32_t)drawn[0] && in[1] * QSSR_LEAST_SHARE >= (int32_t)drawn[1];
}
/* The sharp part's share of a side, by VRSET_UPPART: balanced, smaller, bigger. The middle, which the eyes leave, is
 * bigger. Of the AI's work that leaves 16 %, 9 % and 30 %, in the middle 25 %, 16 % and 42 %. */
static inline float up_share(int where, int size)
{
    static const float s[2][3] = {{0.4f, 0.3f, 0.55f}, {0.5f, 0.4f, 0.65f}};
    return s[where == UP_MIDDLE][size < 0 || size > 2 ? 0 : size];
}

#endif
