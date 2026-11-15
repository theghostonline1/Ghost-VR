/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * The console's capture encoder (Avcap2, gv_avcap.h) as the remote backend uses it. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int res;          /* 3 720p, 4 1080p, 5 1440p, 6 2160p */
    int fps;          /* 30 or 60 */
    int hevc;         /* needs the encoder memory functions, which a title may not reach */
    unsigned kbps;
    int audio;        /* the system mix as float PCM */
    int no_system_ui; /* leave notifications and the home menu out */
} gv_avcap_config;
typedef void (*gv_avcap_log_fn)(const char *line);

int gv_avcap_open(const gv_avcap_config *c, gv_avcap_log_fn log);
/* Annex B VPS/SPS/PPS, to go in front of each key frame */
const uint8_t *gv_avcap_params(size_t *len);
/* Nonblocking: >0 bytes of one access unit (slices only), 0 nothing yet, <0 the session is gone. */
int gv_avcap_read_video(uint8_t *dst, size_t cap, int *key, uint64_t *age_us, uint32_t *width, uint32_t *height);
/* Nonblocking: stereo float frames read (48 kHz), 0 nothing yet. */
int gv_avcap_read_pcm(float *dst, size_t frames_cap);
int gv_avcap_request_key(void);
void gv_avcap_close(void);

#ifdef __cplusplus
}
#endif
