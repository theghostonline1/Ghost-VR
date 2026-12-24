/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * winview.h: the game's own window in the headset, on the menu's panel (core/vrmenu.h), with the right hand as its
 * mouse. For what a PC game shows only in its window: REFramework's menu (RE2 Remake, chat w27). Under OpenXR its
 * overlay on the left palm doesn't exist (OverlayComponent update_input/update_overlay return unless the runtime is
 * OpenVR), its frames carry the eyes only (OpenXR::end_frame: one projection layer) and its menu is drawn into the window
 * after the eyes were copied from it (REFramework::on_frame_d3d12: m_mods->on_present, then ImGui). Here the window is on
 * no screen at all (MESA_VK_WSI_HEADLESS_SWAPCHAIN), so INSERT opened the menu nowhere.
 *
 *  - wineopenxr.dll offers the window (gvrWindow, wv_io) and, while it is shown, hands its picture once a frame.
 *  - The menu's line "REFramework's menu" (or "The game's window") opens it; Circle or the menu's shortcut closes it.
 *    With REFramework the DLL presses its menu key (REFrameworkConfig_MenuKey_V2) as it opens and as it closes.
 *  - While it is shown the game gets no buttons, sticks or triggers, as with the menu.
 *  - The right hand's aim ray on the panel is the pointer, its trigger the left button, its stick up and down the wheel.
 * Freestanding C11; tests/core/test_winview.c. */
#ifndef GV_WINVIEW_H
#define GV_WINVIEW_H

#include <stdint.h>
#include "vrmenu.h"
#include "winview_io.h" /* gvrWindow's argument, the part shown, the picture's pixels */

_Static_assert(WV_MAX_W == VRM_W && WV_MAX_H == VRM_H - 72, "the picture fills the panel above its strip");
#define WV_PRESS 0.6f       /* a trigger this far in is the button down, */
#define WV_LET_GO 0.4f      /* and up again here */
#define WV_WHEEL_AT 0.5f    /* a stick this far up or down turns the wheel, */
#define WV_WHEEL_US 120000u /* a step this often */

/* Where the picture sits on the panel: fitted in above the strip, its middle at the panel's. */
static inline wv_box wv_fit(int w, int h)
{
    wv_box b = {0, 0, 0, 0};
    if (w <= 0 || h <= 0)
        return b;
    if ((int64_t)w * WV_MAX_H >= (int64_t)h * WV_MAX_W) /* wider than the room: full width */
        b.w = WV_MAX_W, b.h = (int)((int64_t)h * WV_MAX_W / w);
    else
        b.h = WV_MAX_H, b.w = (int)((int64_t)w * WV_MAX_H / h);
    if (b.w < 1)
        b.w = 1;
    if (b.h < 1)
        b.h = 1;
    b.x = (VRM_W - b.w) / 2, b.y = (WV_MAX_H - b.h) / 2;
    return b;
}

/* Where a ray (from `o`, along `d`, tracker space) meets the panel: 0..1 across it from its top left. The panel faces
 * the player (vrm_put): right (C, 0, -S), up y, towards the player (S, 0, C). 0 when it misses or comes from behind. */
static inline int wv_hit(const vrm_place *p, const float o[3], const float d[3], float *u, float *v)
{
    const float S = 2 * p->s * p->c, C = p->c * p->c - p->s * p->s;
    const float off[3] = {o[0] - p->pos[0], o[1] - p->pos[1], o[2] - p->pos[2]};
    const float in_front = off[0] * S + off[2] * C, towards = d[0] * S + d[2] * C;
    if (in_front <= 0.0f || towards >= -1e-6f)
        return 0;
    const float t = -in_front / towards;
    const float at[3] = {off[0] + t * d[0], off[1] + t * d[1], off[2] + t * d[2]};
    const float x = at[0] * C - at[2] * S, y = at[1];
    *u = 0.5f + x / VRM_SIZE_M, *v = 0.5f - y / VRM_SIZE_M;
    return *u >= 0.0f && *u <= 1.0f && *v >= 0.0f && *v <= 1.0f;
}

/* The panel's place (0..1) on the window's picture in box `b`; 0 when it is beside the picture. */
static inline int wv_on_window(wv_box b, float pu, float pv, float *u, float *v)
{
    if (b.w <= 0 || b.h <= 0)
        return 0;
    *u = (pu * VRM_W - (float)b.x) / (float)b.w, *v = (pv * VRM_H - (float)b.y) / (float)b.h;
    return *u >= 0.0f && *u <= 1.0f && *v >= 0.0f && *v <= 1.0f;
}

/* A hand's aim pose (tracker space, q = x, y, z, w) as a ray: from its place along its -z. */
static inline void wv_ray(const float pos[3], const float q[4], float o[3], float d[3])
{
    static const float ahead[3] = {0, 0, -1};
    o[0] = pos[0], o[1] = pos[1], o[2] = pos[2];
    vrm_turn(q, ahead, d);
}

/* The right hand as a mouse, once a frame. */
typedef struct {
    uint32_t button;  /* down */
    uint32_t back;    /* Circle was down (its press closes the window when it is let go) */
    uint32_t calm;    /* WV_CALM_*: held as it opened, so nothing until let go */
    uint64_t wheel_us;/* the stick's next step */
    int32_t wheel;    /* steps not yet handed over */
} wv_hand;
enum { WV_CALM_TRIGGER = 1, WV_CALM_CIRCLE = 2 };

/* As it opens: a trigger or Circle still in (the menu's question answered with Circle) does nothing until let go. */
static inline wv_hand wv_start(float trigger, int circle)
{
    return (wv_hand){.calm = (trigger > WV_LET_GO ? WV_CALM_TRIGGER : 0u) | (circle ? WV_CALM_CIRCLE : 0u)};
}

/* trigger 0..1, circle held, stick y (up > 0). 1 = Circle was pressed and let go: close. */
static inline int wv_step(wv_hand *h, float trigger, int circle, float stick_y, uint64_t now_us)
{
    if ((h->calm & WV_CALM_TRIGGER) && trigger <= WV_LET_GO)
        h->calm &= ~(uint32_t)WV_CALM_TRIGGER;
    if ((h->calm & WV_CALM_CIRCLE) && !circle)
        h->calm &= ~(uint32_t)WV_CALM_CIRCLE;
    if (h->calm & WV_CALM_TRIGGER)
        trigger = 0;
    if (h->calm & WV_CALM_CIRCLE)
        circle = 0;
    h->button = h->button ? trigger > WV_LET_GO : trigger >= WV_PRESS;
    const int sign = stick_y >= WV_WHEEL_AT ? 1 : stick_y <= -WV_WHEEL_AT ? -1 : 0;
    if (!sign)
        h->wheel_us = 0;
    else if (!h->wheel_us || now_us >= h->wheel_us)
        h->wheel += sign, h->wheel_us = (now_us ? now_us : 1) + WV_WHEEL_US;
    const int closed = h->back && !circle;
    h->back = (uint32_t)(circle != 0);
    return closed;
}

/* The panel: the picture (RGBA8, w x h, pitch bytes) fitted in, the strip below, the pointer at (pu, pv) when pu >= 0. */
static inline void wv_draw(uint8_t *rgba, int pitch, const uint8_t *px, int w, int h, int src_pitch, int kind, float pu,
                           float pv)
{
    const vrm_picture p = {rgba, VRM_W, VRM_H, pitch};
    for (int y = 0; y < VRM_H; y++)
        for (int x = 0; x < VRM_W * 4; x++)
            rgba[(size_t)y * (size_t)pitch * 4 + (size_t)x] = 0;
    vrm_box(&p, 0, 0, VRM_W, VRM_H, 24, VRM_GLASS, 242);
    const wv_box b = wv_fit(w, h);
    if (px && b.w > 0)
        for (int y = 0; y < b.h; y++) {
            const uint8_t *row = px + (size_t)((int64_t)y * h / b.h) * (size_t)src_pitch;
            uint8_t *out = rgba + ((size_t)(b.y + y) * (size_t)pitch + (size_t)b.x) * 4;
            for (int x = 0; x < b.w; x++) {
                const uint8_t *c = row + (size_t)((int64_t)x * w / b.w) * 4;
                out[x * 4] = c[0], out[x * 4 + 1] = c[1], out[x * 4 + 2] = c[2], out[x * 4 + 3] = 255;
            }
        }
    const char *say = kind == WV_REFRAMEWORK ? "REFramework: trigger clicks, stick scrolls, Circle closes"
                                             : "Trigger clicks, stick scrolls, Circle closes";
    const vrm_face *f = &vrm_small;
    const int n = vrm_len(say);
    vrm_text(&p, f, (VRM_W - vrm_text_width(f, say, n)) / 2, WV_MAX_H + (72 - f->line) / 2, say, n, VRM_DIM);
    if (pu < 0.0f)
        return;
    const int cx = (int)(pu * VRM_W), cy = (int)(pv * VRM_H);
    for (int y = -9; y <= 9; y++)
        for (int x = -9; x <= 9; x++) {
            const int r2 = x * x + y * y;
            if (r2 <= 81)
                vrm_over(&p, cx + x, cy + y, r2 <= 36 ? 0xffffff : 0x101418, 255);
        }
}

#endif
