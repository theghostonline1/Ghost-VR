// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#ifndef GV_VPKPATCH_H
#define GV_VPKPATCH_H
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct { unsigned long long files, bytes; } GvVpkPatchDone;

// Makes the files a mod builds from the player's own copy of the game (gv_vpkpatch.c). game: the folder holding vpk/;
// patches: the mod's patches/ (manifest.json and the .bsdiff files); out: an empty folder of ours. said: progress.
// 0, or 1 with the reason in error.
int gv_vpkpatch(const char *game, const char *patches, const char *out, void (*said)(unsigned long long done, unsigned long long total),
                GvVpkPatchDone *done, char *error, size_t error_size);

// gv_lzham.cpp: one compressed chunk. 0 when all of out_size came out.
int gv_lzham(unsigned char *out, size_t out_size, const unsigned char *in, size_t in_size);

#ifdef __cplusplus
}
#endif
#endif
