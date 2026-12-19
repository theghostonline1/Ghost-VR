/*
 * The headset's refreshes between the game's frames (VRSET_FRAMES): a thread of their own hands the headset a picture
 * every refresh, the game's own ones and the ones made from them (xr_made.h), each at the time it is for. Off, none of
 * this runs and every frame goes to the headset from xrEndFrame as before.
 *
 * "Between": a made picture lies between two of the game's, so the newer one waits until its turn; the game is told
 * that later time and predicts for it. "Ahead": the game's picture is shown at once and the made ones guess how it goes
 * on. Either way the head's turn is as fresh as ever: the headset turns every picture to where the head is.
 *
 * One eye at a time (VRSET_EYES, eye_turns.h): the two eyes of such a game's frame show two moments. Nothing of it is
 * shown as it comes; every picture is made, for one moment, of which one eye has its own picture and the other one made
 * from its pictures before and after: two of them for every two eyes the game draws, so twice its frames.
 *
 * Turbo (VRSET_TURBO): xrEndFrame no longer waits for the GPU, so the game works on its next frame meanwhile; the
 * thread shows each picture when the GPU has finished it. More frames where game and GPU took turns, a little later.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 */
#pragma once
#include "xr_internal.h"

int frames_buffers(ps5xr_session *s);          /* before the output starts: how many output buffers it wants; OUT_BUFFERS = off */
void frames_start(ps5xr_session *s);           /* the output started with more than OUT_BUFFERS: the thread runs */
void frames_stop(void);                        /* before the output stops and before any Vulkan object goes */
void frames_halt(void);                        /* the thread alone, when the process or the headset goes: no Vulkan call */
bool frames_on(void);                          /* the thread has the headset: nobody else begins, submits or repeats */
bool frames_wanted(void);                      /* and the player has made pictures on now */
int frames_most(void);                         /* refreshes a frame of the game's may take and still be filled */
bool frames_clock(uint64_t *display_us);       /* a display time on the headset's beat: the last refresh begun */
double frames_cost_us(void);                   /* from a frame handed in to the first picture of it there: the GPU takes at
                                                * least that for a frame, and the game's own time doesn't hold it */
double frames_need_us(const ps5xr_session *s, uint64_t latency); /* from a frame's start to its refresh, at least */
uint64_t frames_wait(ps5xr_session *s, double refresh_us, uint64_t latency); /* xrWaitFrame: the display time for the next */
int frames_take(void);                         /* xrEndFrame: an output buffer nobody looks at */
void frames_drop(void);                        /* the one taken last wasn't filled after all */
/* the game's picture in buf, drawn for display_us: shown then, with what is made from it and the one before. eyes: which
 * way the eyes of that head look; a game that draws one eye at a time (VRSET_EYES, s->turns) drew the other for an older */
void frames_put(ps5xr_session *s, int buf, uint64_t display_us, const psvr2_pose *dev, const float eyes[2][4], const float tan[2][4]);
void frames_cut(void);                         /* the next picture doesn't go on from the last one (a turn in steps) */
typedef struct { uint64_t real, made, again, cuts, late; float gpu_ms; } frames_count;
void frames_counts(frames_count *out);         /* since the start; gpu_ms: the last made pictures' */
