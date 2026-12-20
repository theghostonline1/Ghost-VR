/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * unity_learn.h: which PS4 Unity games get TGOVR's raised render scale (core/engine_scan.h es_unity_stub_capped: the
 * scale a game sets x 1.5, up to 2.1). Kept per title in its profile (OUT_DIR/profiles/<TITLEID>).
 *
 * Until 1.4.1 every Unity game got it, and only a crash within 15 s of the first VR frame took it away. Over the
 * reports' logs (12-19): 14 of 21 sessions with the raise ended in a crash, about 3 of 33 Unity sessions without it.
 * Their ends look alike: memory beside the graphics heap overwritten (Shadow Legend VR 401/417 and Darkness
 * Rollercoaster 510: SceLibc's heap error in ALLOC_GFX; Rush VR 151/188/468/641, To The Top 502, Arca's Path 519,
 * Brain Beats 414: a pointer or an index replaced by other numbers; Ultrawings 397: a GPU fault), 0.4 s to 253 s after
 * the first VR frame. Every game that draws both eyes into ONE double-wide texture ended that way at the raised size
 * (4032x2268, 5184x2916; Fate/Grand Order 355 is the one that didn't); No Heroes Allowed and the other games with a
 * texture per eye ran on. What in those games doesn't follow the size isn't known, so they keep their own.
 *
 * So: a game's first start is at its own size, the agent's line about its eye pictures says which kind it is, and the
 * kind with a texture per eye gets the raise from its next start. A crash with the raise in, however late, takes it
 * away for good. The player's own Picture size on the game's page comes before all of this (payload main.c). */
#ifndef GV_UNITY_LEARN_H
#define GV_UNITY_LEARN_H

#include <stdint.h>
#include <string.h>

#define UL_PROFILE_OWN_SIZE 0x8000u  /* agent.h PROFILE_OWN_RENDER_SIZE: never raised */
#define UL_PROFILE_PER_EYE 0x800000u /* agent.h PROFILE_EYE_TEXTURES: seen drawing each eye into its own texture */
#define UL_EYES_LINE "vr2: the game's eye pictures are " /* vr2.c note_eye_size */
#define UL_EYES_SHARED "one shared texture"

enum { UL_EYES_UNKNOWN, UL_EYES_OWN, UL_EYES_ONE };

/* 1 when a line of the kernel's report about the game's end says it crashed (kernel_end.c's lines). */
static inline int ul_crash_line(const char *line) {
  return strstr(line, "# A user thread receives a fatal signal") || strstr(line, "App Crash :") ||
         strstr(line, "AppCrash:");
}

/* Does this start get the raise? */
static inline int ul_raise(uint32_t profile) {
  return (profile & UL_PROFILE_PER_EYE) && !(profile & UL_PROFILE_OWN_SIZE);
}

/* What the agent's log text says about the game's eye pictures: the last such line in the n bytes at p that is whole
 * (p needn't end in 0). */
static inline int ul_eyes(const char *p, size_t n) {
  const size_t k = sizeof UL_EYES_LINE - 1, s = sizeof UL_EYES_SHARED - 1;
  int got = UL_EYES_UNKNOWN;
  for (size_t i = 0; i + k <= n; i++) {
    if (p[i] != 'v' || memcmp(p + i, UL_EYES_LINE, k))
      continue;
    size_t e = i + k;
    while (e < n && p[e] != '\n')
      e++;
    if (e == n)
      break; /* the rest comes with the next piece */
    int one = 0;
    for (size_t j = i + k; j + s <= e; j++)
      one |= !memcmp(p + j, UL_EYES_SHARED, s);
    got = one ? UL_EYES_ONE : UL_EYES_OWN;
    i = e;
  }
  return got;
}

/* The game's next profile once its eye pictures are known, or `profile` itself when nothing changes. A player's drawn
 * size may change the size, never the kind. */
static inline uint32_t ul_eyes_profile(uint32_t profile, int eyes) {
  return eyes == UL_EYES_OWN ? profile | UL_PROFILE_PER_EYE : eyes == UL_EYES_ONE ? profile & ~UL_PROFILE_PER_EYE : profile;
}

/* The game's next profile after its end, or 0 to leave it: `raised` = the Unity stub went in this run, `crashed` = the
 * kernel said so, vr_start_ms = its first VR frame (0: none; a crash before it isn't the eye pictures'). */
static inline uint32_t ul_next_profile(uint32_t profile, int raised, int crashed, uint64_t vr_start_ms) {
  return raised && crashed && vr_start_ms && !(profile & UL_PROFILE_OWN_SIZE) ? profile | UL_PROFILE_OWN_SIZE : 0;
}

#endif
