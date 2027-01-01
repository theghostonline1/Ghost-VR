/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * qssr_ask.h: what the QSSR back end inside a PC game (pc/upscale/gvr_qssr.c, Windows code) asks of its half on the
 * console's side (pc/upscale/qssr/qssr.c, in wineopenxr.prx), through wineopenxr.dll's gvrQssr(). Both are 64-bit and read
 * the first `size` bytes. Freestanding.
 * The library's limits and option flags are JohninNL's findings (the QSSR manual, PS5_QSSRProbe); the smallest network
 * (QSSR_LEAST) and its time are mtp's (qssr-bridge, core/qssr_sizes.h and docs/FF7-REBIRTH.md). */
#ifndef GV_QSSR_ASK_H
#define GV_QSSR_ASK_H

#include <stdint.h>

enum {
    QSSR_OPEN,  /* path: the player's libScePsmlMfsr2b.prx -> nothing; again is free */
    QSSR_NEED,  /* out, in, work -> bytes: GPU memory a context for pictures of that size takes */
    QSSR_MAKE,  /* out, in, work, space -> handle. Where its size hangs on the game's picture (`work`) and `in` is 0, or there is
                 * no memory for all of it, the context itself is made with the first picture */
    QSSR_DRAW,  /* handle, words, room, the picture -> used: GPU commands that draw it. No words: they join a list of this
                 * side's own, for QSSR_SEND */
    QSSR_FREE,  /* handle: the GPU is done with it */
    QSSR_SEND,  /* that list to the GPU, after everything the Vulkan driver has sent off and before what it sends next. The
                 * next submission starts it (the driver's suspend point). 0 used: there was nothing in it */
    QSSR_WATCH, /* from here on: what this thread hands to the driver */
    QSSR_WATCHED /* -> done when the driver has sent that off, so QSSR_SEND may come; else QSSR_E_LATE: when the GPU is
                  * through with it, which is started now */
};
enum { /* `result`, 0 for done */
    QSSR_E_ASK = -1,     /* a wrong question */
    QSSR_E_FILE = -2,    /* the library isn't there or isn't one */
    QSSR_E_CONSOLE = -3, /* a PS5 Pro: it has PSSR, the library refuses it */
    QSSR_E_MEMORY = -4,
    QSSR_E_LIBRARY = -5, /* the library said no: `code` */
    QSSR_E_LATE = -6     /* the driver still holds the commands */
};
enum { /* textures: 8 words each, the GPU's own image descriptor; all zeros for none */
    QSSR_T_OUT, QSSR_T_COLOR, QSSR_T_MOTION, QSSR_T_DEPTH, QSSR_T_EXPOSURE,
    QSSR_T_LOST, /* 8 bits a pixel, not 0 where the motion isn't known: less of the past there (the library's "small
                  * particles"). +1.8 dB on a thing whose motion is wrong, -2.4 on one whose motion is right */
    QSSR_TEXTURES
};
enum { QSSR_F_INVERTED = 1, QSSR_F_AUTO_EXPOSURE = 2, QSSR_F_SHARPEN = 8 }; /* the library's own option flags */
enum { /* its limits: the finished picture's sides are multiples of 8, the game's is at least 1/5 of it and not bigger */
    QSSR_ROOM = 0x3010, /* the library takes 0x3000 */ QSSR_MOST_W = 3840, QSSR_MOST_H = 2160, QSSR_LEAST_SHARE = 5, QSSR_STEP = 8
};

/* What the player picked (VRSET_UPWORK), and what there still is when the memory is too small for it; 0: nothing. Measured
 * with the real library, a game's picture of half the sides: 33.9 dB with all of it, 31.1 with less, 27.3 with the least (plain
 * scaling 25.4). On a PS5, 1080p to 4K: 4.2 ms with all of it, 1.4 with the least (mtp-24/qssr-bridge) */
enum { QSSR_ALL = 100, QSSR_LESS = 75, QSSR_LEAST = 1 /* the game's own size */ };
static inline uint32_t qssr_work(float picked) { return picked >= 1.5f ? QSSR_LEAST : picked >= 0.5f ? QSSR_LESS : QSSR_ALL; }
static inline uint32_t qssr_lighter(uint32_t work) { return !work || work >= QSSR_ALL ? QSSR_LESS : work > QSSR_LEAST ? QSSR_LEAST : 0; }

/* The size QSSR draws a finished picture of out[] at: the next step up, or for one bigger than it can (an eye's picture is
 * soon higher than 2160) the biggest of the same shape. That one is stretched the rest of the way. */
static inline void qssr_size(const uint32_t out[2], uint32_t drawn[2])
{
    const uint32_t most[2] = {QSSR_MOST_W, QSSR_MOST_H};
    uint64_t up = 1, down = 1; /* the share of a side that is left */
    for (int i = 0; i < 2; i++)
        if ((uint64_t)out[i] * up > most[i] * down)
            up = most[i], down = out[i];
    for (int i = 0; i < 2; i++)
        drawn[i] = up == down ? (out[i] + QSSR_STEP - 1) / QSSR_STEP * QSSR_STEP
                              : (uint32_t)((out[i] * up / down + QSSR_STEP / 2) / QSSR_STEP * QSSR_STEP);
}

/* The GPU's own words for a picture that lies in plain memory (GFX10: an image that is 2D, one level, not tiled). `at` and
 * its rows, which follow from the width, are in steps of 256 bytes. */
enum { QSSR_RGBA16F, QSSR_RG16F, QSSR_R32F, QSSR_R8 };
static inline uint32_t qssr_bytes(int kind) { return kind == QSSR_RGBA16F ? 8 : kind == QSSR_R8 ? 1 : 4; }
static inline uint32_t qssr_row(int kind, uint32_t w) { return (w * qssr_bytes(kind) + 255) & ~255u; }
static inline void qssr_texture(uint32_t t[8], uint64_t at, int kind, uint32_t w, uint32_t h)
{
    static const struct { uint8_t format; uint16_t sel; } k[4] = { /* the format's number; where red, green, blue and alpha are from */
        {71, 4 | 5 << 3 | 6 << 6 | 7 << 9}, {29, 4 | 5 << 3 | 0 << 6 | 1 << 9}, {22, 4 | 0 << 3 | 0 << 6 | 1 << 9}, {1, 4 | 0 << 3 | 0 << 6 | 1 << 9}};
    for (int i = 4; i < 8; i++)
        t[i] = 0;
    t[0] = (uint32_t)(at >> 8);
    t[1] = ((uint32_t)(at >> 40) & 0xFF) | (uint32_t)k[kind].format << 20 | ((w - 1) & 3) << 30;
    t[2] = (w - 1) >> 2 | (h - 1) << 14 | 1u << 31;
    t[3] = k[kind].sel | 9u << 28;
}

typedef struct {
    uint32_t size;
    int32_t op, result;
    uint32_t code;        /* the library's own error */
    uint64_t handle, bytes;
    uint32_t out[2];      /* the finished picture */
    uint32_t in[2];       /* the game's, from the top left corner. NEED, MAKE: the biggest it gets, 0 for not known */
    uint64_t words;       /* where the commands go: GPU memory, at least `room` words; it stays until the GPU is done */
    uint32_t room, used;
    uint32_t t[QSSR_TEXTURES][8];
    float pre_exposure, jitter[2], mv_scale[2], mv_add[2], near_z, far_z, sharpness;
    uint32_t flags;       /* QSSR_F_... */
    uint32_t space;       /* the library's inputColorSpace: 0, or 1 (made no difference to see). The colours are linear light either way */
    uint32_t reset;       /* forget the pictures before this one */
    uint32_t work;        /* how much of the finished picture's side its network draws, in percent (qssr_work); the rest is
                           * stretched, as FSR 1 does it. Never less than the game's picture, which the library refuses.
                           * 0 or 100 all of it; a library that can't draws all of it. DRAW: 0 stays as it was made */
    char path[512];       /* the console's path, UTF-8 */
    char say[160];        /* a line for the log: what went wrong, or what was loaded */
} qssr_ask;

#endif
