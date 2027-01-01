/*
 * Made pictures (shaders/made.comp): what the game would have shown between two of its finished pictures, or a little
 * after the newer one, from the two pictures alone. Both eyes at once, the head's turn between them taken out first.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 */
#pragma once
#include "turn.h" /* core/ */
#include "xr_internal.h"

#define MADE_MAX 4   /* made pictures for one of the game's */

typedef struct {
    VkBuffer older, newer;     /* the two finished pictures, eye_w x eye_h each, side by side (the output buffers' layout) */
    uint32_t older_id, newer_id; /* a number for each picture: one seen before isn't taken in again */
    const float (*turn)[TURN_GRID][TURN_GRID][2]; /* [eye][down][across]: what to add to a pixel of the newer view to
                                                   * find its direction in the older one; NULL: the head didn't turn */
    const float (*seen)[TURN_GRID][TURN_GRID][2]; /* the same from a pixel of the made picture to the newer view, for an eye
                                                   * that was drawn for an older head than the other; NULL: both go together */
    float m;                   /* where the motion is looked for: 0.5, or 1 for pictures after the newer */
    int count;                 /* pictures to make */
    float t[MADE_MAX][2];      /* each one's time, an eye each: 0 the older, 1 the newer, more after it */
    VkBuffer out[MADE_MAX];
    VkQueryPool ts;            /* NULL, or a time after each part of the work goes to MADE_TIMES of its queries from ts_at on */
    uint32_t ts_at;
} made_job;

enum { MADE_SMALL, MADE_MOTION, MADE_DRAWN, MADE_TIMES }; /* the pictures made small; the motion found; the new ones drawn */

bool made_ready(ps5xr_session *s); /* its pipelines and pictures, made at the first call; false = this device can't */
void made_record(ps5xr_session *s, VkCommandBuffer cb, const made_job *j); /* the passes; the caller syncs around them */
turn_found made_read(ps5xr_session *s); /* after the GPU is done: what the matching saw, in cells of 16 x 16 pixels */
void made_forget(ps5xr_session *s);     /* the pictures seen so far don't count */
void made_free(ps5xr_session *s);

/* The same search on pictures of another size, for the motion alone (xr_qssr.c): a job with no pictures to make. */
typedef struct { /* what it leaves behind, in VK_IMAGE_LAYOUT_GENERAL, an eye a layer; good until the next job */
    VkImageView half_a, half_b;  /* the two pictures at half size: brightness, two colour differences; the older as the newer
                                  * view sees it, with 1 beside them where it has a picture at all */
    VkImageView slopes, older;   /* the newer and the older at a quarter: brightness, its slope across and down */
    VkImageView field, calm;     /* a cell of 16 x 16 pixels: its motion from the older to the newer, how badly it fits; its surroundings' */
    VkImageView spare;           /* RGBA8, nobody reads it */
    VkBuffer turn;               /* the job's turn[] */
} made_motion;
made_state *made_new(ps5xr_session *s, uint32_t w, uint32_t h); /* 8-bit pictures; NULL = this device can't */
void made_find(ps5xr_session *s, made_state *m, VkCommandBuffer cb, const made_job *j, made_motion *out);
turn_found made_saw(const made_state *m);
void made_lose(made_state *m); /* the pictures seen so far don't count */
void made_end(ps5xr_session *s, made_state *m);
