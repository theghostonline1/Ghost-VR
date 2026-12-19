/* A game that draws one eye at a time (UEVR's Alternating, REFramework's Use AFR and other mods that turn flat games into
 * VR that way): which eye's picture came when, seen from the frames it hands over alone.
 *  - ET_PAIR: both eyes' pictures are new in a frame, but one came a good part of a frame before the other: they show two
 *    moments of the game, so whatever moves stands in two places (UEVR, REFramework: a frame for every two game ticks)
 *  - ET_EACH: every frame brings one eye's picture, by turns, and the other eye's old one again
 * Each eye's own pictures, two of them, are enough to make the one that is missing (xr_frames.c).
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#pragma once
#include <stdint.h>

enum { ET_BOTH, ET_PAIR, ET_EACH };
#define ET_AFTER 8      /* so many frames in a row say so before it counts, and before it doesn't any more */
#define ET_LEAST 0.15f  /* a game that draws one eye after the other within a frame: its pictures come closer together */

typedef struct {
    int mode, last;        /* ET_*; the eye whose picture came last */
    float lag;             /* how much older the other eye's is, in an eye's own frames (one of its pictures to the next) */
    uint32_t seen[2];
    uint64_t frame_at, last_at; /* the frame before; its last eye's picture */
    int like, votes;       /* what the last frames looked like, how many in a row */
} eye_turns;

/* Once a frame. released[e]: how many pictures eye e's swapchain has had, at[e]: when the last one came (any clock in
 * microseconds), one: both eyes are in one swapchain. Back: the mode. */
static inline int et_frame(eye_turns *t, const uint32_t released[2], const uint64_t at[2], int one, uint64_t now)
{
    const int new0 = released[0] != t->seen[0], new1 = released[1] != t->seen[1];
    const uint64_t frame = now > t->frame_at ? now - t->frame_at : 0;
    int like = t->like, last = t->last;
    float lag = 0.5f;
    t->seen[0] = released[0], t->seen[1] = released[1];
    t->frame_at = now;
    if (one || (new0 && new1)) {
        last = at[1] > at[0];
        const uint64_t apart = last ? at[1] - at[0] : at[0] - at[1], own = at[last] > t->last_at ? at[last] - t->last_at : 0;
        const float part = own ? (float)apart / (float)own : 0;
        like = !one && frame < 200000 && part > ET_LEAST && part < 1 - ET_LEAST ? ET_PAIR : ET_BOTH;
        lag = part;
    } else if (new0 || new1) {
        like = t->last != new1 || t->like != ET_EACH ? ET_EACH : ET_BOTH; /* the same eye twice is no turn */
        last = new1;
    } /* neither: nothing to learn */
    t->last = last;
    t->last_at = at[last];
    t->votes = like == t->like ? t->votes + 1 : 1;
    t->like = like;
    if (t->votes >= ET_AFTER && t->mode != like)
        t->mode = like, t->lag = 0.5f;
    if (t->mode == ET_PAIR && like == ET_PAIR)
        t->lag += (lag - t->lag) * 0.1f;
    return t->mode == like ? t->mode : ET_BOTH; /* a frame that is unlike the others is taken as it comes */
}

/* A made picture shows one moment in both eyes: `part` of the way from the older to the newer picture of the eye that was
 * drawn first is `part` less the lag on the other eye's way. */
static inline void et_times(const eye_turns *t, float part, float out[2])
{
    out[!t->last] = part;
    out[t->last] = part - t->lag;
}
