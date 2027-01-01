/*
 * QSSR in every VR game: Sony's upscaler for the standard PS5 (from the player's own file, pc/upscale/qssr) on the
 * pictures a game hands to the headset, for games that have no upscaler of their own. The game draws fewer pixels, its
 * frustum a little elsewhere in each frame, and what the library wants beside a picture is found in the pictures and the
 * head's turn (shaders/qssr.comp).
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 */
#pragma once
#include "xr_internal.h"

typedef struct { /* what the compositor shows in place of the game's layer */
    XrCompositionLayerProjection layer; /* two views, or a quad-view game's four */
    XrCompositionLayerProjectionView views[4];
    bool part;    /* views 2 and 3 are the sharp part of an ordinary game's two pictures, whatever viewCount says */
    bool drawn;   /* qsr_give() has to go into the compositor's commands */
    bool timed;   /* the frame's "the game is done" timestamp went into this stage's commands */
} qsr_frame;

/* The size a game is told for a picture it would draw at w x h, with the setting on and the library there; else as it is. */
void qsr_size(uint32_t *w, uint32_t *h);
/* A new display time: where in the pixel its picture is to be drawn. */
void qsr_shift(ps5xr_session *s, head_sample *h);
/* The game's layer through QSSR; quad: it has four views. The GPU is done with everything sent before. False: show the
 * game's own, nothing was changed. */
bool qsr_stage(ps5xr_session *s, const XrFrameEndInfo *info, const XrCompositionLayerProjection *proj, bool quad, qsr_frame *out);
void qsr_give(ps5xr_session *s, VkCommandBuffer cb); /* the finished pictures to where the compositor reads them */
void qsr_free(ps5xr_session *s);                     /* the GPU is idle */

/* -- the arithmetic, for its test (tests/pc/test_qssr_stage.c) -- tangents as everywhere: {left, right, up, down} */
#define QSR_LAGS 4 /* a picture follows the shift it was given, that of the frame before, of the one before that; or none */
typedef struct { /* which of those a game's pictures do, told by how still things move between two frames */
    int lag;       /* QSR_LAGS - 1: none */
    float given[QSR_LAGS][2]; /* the newest first: the shifts handed out, tangents */
    float was[QSR_LAGS][2], used[2]; /* pixels, for the frame before: each guess, and the one taken */
    float last[QSR_LAGS][2], sum[QSR_LAGS];
    int seen, have, frames;
} qsr_follow;
void qsr_window(float out[4], const float whole[4], const float px[2], const int32_t rect[4]);
int qsr_follows(qsr_follow *f, const float moved[2], const float guess[QSR_LAGS][2], const float used[2]);
