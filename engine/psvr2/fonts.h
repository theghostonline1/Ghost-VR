/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * The interface's letters at the loft's sizes. They are 1.5 times the TV's, so 2.25 times the memory, and the engine
 * takes 16 sizes a family: the ones baked into the app stay the TV's, and a start for the loft reads these from
 * data/loft/fonts.bin in their place (tools/loft/pack_fonts.mjs writes it). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "font_bitmap.h"
#ifdef __cplusplus
extern "C" {
#endif

/* One entry of the file, after "GVRFONT1" and a count. Offsets are from the start of the file. */
typedef struct {
    char family[32];
    uint32_t bitmap,bitmap_bytes,glyphs,extras;
    uint16_t extras_count,first,last,pixel_size,line_height,baseline,format,_pad;
} gv_font_entry;
enum { GV_FONTS_MAX=128 };

typedef struct {
    int count;
    BitmapFont font[GV_FONTS_MAX];
    const char *family[GV_FONTS_MAX];
} gv_fonts;

/* Points `fonts` into `data`, which has to stay. False, with nothing to use, unless every letter lies inside it. */
bool gv_fonts_read(gv_fonts *fonts,const uint8_t *data,size_t bytes);
#ifdef __cplusplus
}
#endif
