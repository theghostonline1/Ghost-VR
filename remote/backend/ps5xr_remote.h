/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * What the PS5 title (the PC tile's audio path, tests) gives the WiVRn remote
 * backend besides the psvr2.h surface. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The title's sound for the headset: `frames` interleaved S16 frames of
 * `channels` channels at `rate` Hz (5.1/7.1 folded to stereo). Sent in 5 ms
 * packets as WiVRn's own server sends them. Returns the frames taken; 0 when no
 * headset with a speaker is connected or its rate differs (logged once). */
int ps5xr_remote_audio(const int16_t *pcm, uint32_t frames, uint32_t channels, uint32_t rate);

#ifdef __cplusplus
}
#endif
