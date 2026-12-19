/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * upscale.h: what the upscaler DLL (pc/upscale, inside a PC game) and PS5XR tell each other, once for every picture the
 * game hands over. The DLL finds it as wineopenxr.dll's gvrUpscale(); PS5XR answers from the player's settings and eyes
 * (xr_upscale.c). Both sides are 64-bit and read the first `size` bytes. Freestanding. */
#ifndef GV_UPSCALE_H
#define GV_UPSCALE_H

#include <stdint.h>

/* The back ends. All of them speak AMD's FidelityFX interface, so one more is one more file beside the DLL. */
enum {
    UP_LIGHT, /* ours: no AI, every game and GPU */
    UP_FSR4,
    UP_FSR3,
    UP_DLSS, /* from the player's own files */
    UP_QSSR, /* Sony's for the base PS5: its slot, empty until a console can load the library (firmware 14.00) */
    UP_BACKENDS
};
enum { UP_EYES, UP_MIDDLE, UP_WHOLE }; /* where the AI draws */

typedef struct {
    uint32_t size;
    /* from PS5XR */
    uint32_t running;   /* a headset session shows the game's pictures */
    int32_t backend;    /* the player's pick: 0 the best there is, else UP_FSR4... as 1..., the last one UP_LIGHT */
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

/* the player's pick to a back end: the settings list is "best", FSR 4, FSR 3, DLSS, light */
static inline int up_picked(int pick)
{
    static const int8_t b[5] = {-1, UP_FSR4, UP_FSR3, UP_DLSS, UP_LIGHT};
    return pick < 0 || pick > 4 ? -1 : b[pick];
}
/* The one to draw with: the pick if it's there and hasn't failed, else the best one left. Light always is. */
static inline int up_choose(int pick, uint32_t has, uint32_t failed)
{
    static const int8_t best[4] = {UP_QSSR, UP_FSR4, UP_DLSS, UP_FSR3};
    const int p = up_picked(pick);
    has &= ~failed;
    if (p == UP_LIGHT || (p > 0 && (has >> p & 1)))
        return p;
    for (int i = 0; i < 4; i++)
        if (has >> best[i] & 1)
            return best[i];
    return UP_LIGHT;
}
/* The sharp part's share of a side, by VRSET_UPPART: balanced, smaller, bigger. The middle, which the eyes leave, is
 * bigger. Of the AI's work that leaves 16 %, 9 % and 30 %, in the middle 25 %, 16 % and 42 %. */
static inline float up_share(int where, int size)
{
    static const float s[2][3] = {{0.4f, 0.3f, 0.55f}, {0.5f, 0.4f, 0.65f}};
    return s[where == UP_MIDDLE][size < 0 || size > 2 ? 0 : size];
}

#endif
