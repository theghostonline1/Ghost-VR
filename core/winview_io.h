/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * winview_io.h: what wineopenxr.dll and PS5XR hand each other for the game's window in the headset (core/winview.h):
 * gvrWindow's argument, which part of the window is shown, and its picture as RGBA8 from what the game presents.
 * Freestanding C11, no Windows or Vulkan headers (the DLL and the runtime both take it); tests/core/test_winview.c. */
#ifndef GV_WINVIEW_IO_H
#define GV_WINVIEW_IO_H

#include <stdint.h>

enum { WV_MAX_W = 768, WV_MAX_H = 696 }; /* the largest picture: the panel's width, its height less the strip below */
enum { WV_NONE = 0, WV_WINDOW = 1, WV_REFRAMEWORK = 2 };

/* gvrWindow's argument, filled by both sides once a frame (wineopenxr.dll's w_EndFrame) */
typedef struct {
    uint32_t size;       /* sizeof(wv_io), from the DLL */
    uint32_t offer;      /* DLL: WV_*: what there is to show (0: nothing, the menu has no line for it) */
    const uint8_t *px;   /* DLL: a new picture, RGBA8, top row first; 0: the last one stays */
    int32_t w, h, pitch; /* its size (at most WV_MAX_W x WV_MAX_H) and bytes a row */
    uint32_t shown;      /* PS5XR: the panel shows the window */
    uint32_t button;     /* PS5XR: the left button is down */
    float u, v;          /* PS5XR: the pointer on the picture, 0..1 from its top left; -1 when it is off it */
    int32_t wheel;       /* PS5XR: wheel steps since the last call, up > 0 */
} wv_io;

/* A part of the window, in its pixels. */
typedef struct { int x, y, w, h; } wv_box;

/* What of a w x h window is shown. The whole of it, except with REFramework: its menu opens at 50,50, 300 x 500
 * (REFramework::draw_ui, SetNextWindowPos/Size FirstUseEver) and its letters are 16 pixels at 1080 lines, which the
 * whole window on 768 pixels would make 6. So the top left, at least 1:1 up to 1080 lines and 60 % of the height above. */
static inline wv_box wv_crop(int kind, int w, int h)
{
    wv_box b = {0, 0, w > 0 ? w : 0, h > 0 ? h : 0};
    if (kind != WV_REFRAMEWORK || w <= 0 || h <= 0 || (w <= WV_MAX_W && h <= WV_MAX_H)) /* a small one: all of it */
        return b;
    int ch = h * 3 / 5;
    if (ch < WV_MAX_H)
        ch = WV_MAX_H;
    if (ch > h)
        ch = h;
    int cw = (int)((int64_t)ch * WV_MAX_W / WV_MAX_H);
    if (cw > w)
        cw = w;
    b.w = cw, b.h = ch;
    return b;
}

/* The picture's size for a part of c.w x c.h: scaled down to fit WV_MAX_W x WV_MAX_H, never up. */
static inline void wv_out_size(wv_box c, int *w, int *h)
{
    *w = c.w, *h = c.h;
    if (c.w <= 0 || c.h <= 0) {
        *w = *h = 0;
        return;
    }
    if ((int64_t)c.w * WV_MAX_H > (int64_t)c.h * WV_MAX_W) { /* wider than the room */
        if (c.w > WV_MAX_W)
            *w = WV_MAX_W, *h = (int)((int64_t)c.h * WV_MAX_W / c.w);
    } else if (c.h > WV_MAX_H)
        *h = WV_MAX_H, *w = (int)((int64_t)c.w * WV_MAX_H / c.h);
    if (*w < 1)
        *w = 1;
    if (*h < 1)
        *h = 1;
}

/* The pixels the game presents in. */
enum { WV_FMT_NONE, WV_FMT_RGBA8, WV_FMT_BGRA8, WV_FMT_RGB10A2, WV_FMT_RGBA16F };

static inline float wv_half(uint16_t h)
{
    const int e = (h >> 10) & 31, m = h & 1023;
    float v = e == 0 ? (float)m / 16777216.0f : e == 31 ? 65504.0f : (float)(1024 + m) * (float)(1u << e) / 33554432.0f;
    return h & 0x8000 ? -v : v;
}

static inline uint8_t wv_byte(float v) /* 0..1 to 0..255; a linear HDR picture only clipped, not tone mapped */
{
    return v <= 0.0f ? 0 : v >= 1.0f ? 255 : (uint8_t)(v * 255.0f + 0.5f);
}

/* Part `c` of a presented picture (src, pitch bytes a row, `fmt`) as RGBA8 of out_w x out_h (wv_out_size), nearest
 * pixel. 0 for a format it doesn't know. */
static inline int wv_convert(const uint8_t *src, int pitch, int fmt, wv_box c, uint8_t *out, int out_w, int out_h)
{
    if (fmt == WV_FMT_NONE || out_w <= 0 || out_h <= 0)
        return 0;
    for (int y = 0; y < out_h; y++) {
        const uint8_t *row = src + (size_t)(c.y + (int)((int64_t)y * c.h / out_h)) * (size_t)pitch;
        uint8_t *o = out + (size_t)y * (size_t)out_w * 4;
        for (int x = 0; x < out_w; x++, o += 4) {
            const int sx = c.x + (int)((int64_t)x * c.w / out_w);
            if (fmt == WV_FMT_RGBA8 || fmt == WV_FMT_BGRA8) {
                const uint8_t *p = row + (size_t)sx * 4;
                const int swap = fmt == WV_FMT_BGRA8;
                o[0] = p[swap ? 2 : 0], o[1] = p[1], o[2] = p[swap ? 0 : 2];
            } else if (fmt == WV_FMT_RGB10A2) {
                const uint8_t *p = row + (size_t)sx * 4;
                const uint32_t v = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
                o[0] = (uint8_t)((v >> 2) & 255), o[1] = (uint8_t)((v >> 12) & 255), o[2] = (uint8_t)((v >> 22) & 255);
            } else {
                const uint8_t *p = row + (size_t)sx * 8;
                for (int k = 0; k < 3; k++)
                    o[k] = wv_byte(wv_half((uint16_t)(p[k * 2] | p[k * 2 + 1] << 8)));
            }
            o[3] = 255;
        }
    }
    return 1;
}

#endif
