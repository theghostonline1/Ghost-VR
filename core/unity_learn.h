/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * unity_learn.h: when a PS4 Unity game's end says its graphics memory couldn't take TGOVR's raised render
 * scale, so its next start keeps the game's own (profile flag 0x8000, OUT_DIR/profiles/<TITLEID>).
 *
 * The raise (core/engine_scan.h es_unity_stub_capped) multiplies the scale a game sets by 1.5, up to 2.1. Games
 * that set 1.8 themselves died seconds after their first VR frame: at 2.7 (Shadow Legend VR 401: heap error in
 * mspace ALLOC_GFX 0.4 s after it; Racket Fury 145: UnityGfxDeviceWorker reads 0x30), and Shadow Legend again at
 * 2.1 on 1.0.10 (417: layer 0 4032x2268, its own 1.8 layer 3456x1944, the same heap error 0.4 s after the first
 * frame, abort 2 s after). Racket Fury ran before the raise existed (73, 0.9.5). How much more such a game's
 * heap takes isn't known, and the stub can only raise, never test the game's own scale (three 13-byte slots of
 * min/max), so the game says it: a crash this soon after VR started, with the raise in, turns it off for that
 * title. A crash later on, or one with the game's own scale, changes nothing. */
#ifndef GV_UNITY_LEARN_H
#define GV_UNITY_LEARN_H

#include <stdint.h>
#include <string.h>

#define UL_PROFILE_OWN_SIZE 0x8000u /* agent.h's "the game's own render size" */
#define UL_WINDOW_MS 15000u          /* first VR frame to the game's end */

/* 1 when a line of the kernel's report about the game's end says it crashed (kernel_end.c's lines). */
static inline int ul_crash_line(const char *line) {
  return strstr(line, "# A user thread receives a fatal signal") || strstr(line, "App Crash :") ||
         strstr(line, "AppCrash:");
}

/* The game's next profile, or 0 to leave it: `raised` = the Unity stub went in this run, `crashed` = the kernel
 * said so, vr_start_ms / gone_ms = its first VR frame and its end on one clock (vr_start_ms 0: none). */
static inline uint32_t ul_next_profile(uint32_t profile, int raised, int crashed, uint64_t vr_start_ms,
                                       uint64_t gone_ms) {
  if (!raised || !crashed || !vr_start_ms || gone_ms < vr_start_ms || gone_ms - vr_start_ms > UL_WINDOW_MS)
    return 0;
  if (profile & UL_PROFILE_OWN_SIZE)
    return 0;
  return profile | UL_PROFILE_OWN_SIZE;
}

#endif
