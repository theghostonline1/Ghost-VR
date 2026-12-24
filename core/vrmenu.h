/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * vrmenu.h: the settings menu inside the headset, one for both tracks: PS5XR (pc/ps5xr/runtime/src/xr_menu.c) and
 * TGOVR's agent (ps4/agent/menu.c). They hand it the controllers, show its picture as a panel in the room and use its
 * values; everything else is here. Opened with L1 + R1 held and a click of the touchpad (the shortcut of mtp's
 * SummerLessonVR2, GPL-3.0), or on the Sense controllers with both grips and both sticks pressed in.
 *
 *  - It shows core/vrset.h's table: a page per VRP_*, a line per setting the track has. A change is live at once.
 *  - Closing it after a change asks whether to keep it. Kept = written to the game's vr.ini. Undone, or unanswered
 *    for VRM_ASK_S seconds (a picture too dark to read), everything is as it was when the menu was opened; a game that
 *    dies before the answer starts next time without the change, as nothing was written.
 *  - The page Buttons has the guide: what each button does in this game (buttons.h), as the player's map, the swapped
 *    hands and crouching leave it.
 *  - While it is open the game gets no buttons, sticks or triggers; a button still down when it closes reaches the
 *    game only once it was let go (vrm_pass).
 * Freestanding C11 without libm (the PS4 agent has neither); tests/core/test_vrmenu.c. */
#ifndef GV_VRMENU_H
#define GV_VRMENU_H

#include <stdint.h>
#include "vrset.h"
#include "buttons.h"
#include "engine_gfx.h"
#include "vrmenu_font.h"

enum { VRM_W = 768, VRM_H = 768 }; /* the panel, RGBA8, alpha not multiplied in; square in the room, VRM_SIZE_M */
#define VRM_SIZE_M 0.82f     /* 40 degrees at VRM_AWAY_M: 19 of its pixels a degree, the panel's own 22 there */
#define VRM_AWAY_M 1.12f
#define VRM_BELOW_M 0.10f
#define VRM_ASK_S 15
#define VRM_LIVE_US 1500000u /* no step for this long (the game sends no pictures): the controllers are the game's */

/* what the player holds, from any controller */
enum {
    VRM_UP = 1, VRM_DOWN = 2, VRM_LEFT = 4, VRM_RIGHT = 8, VRM_OK = 16, VRM_BACK = 32, VRM_PREV = 64, VRM_NEXT = 128,
    VRM_TOGGLE = 256, /* the shortcut */
};
/* what vrmenu_step says happened */
enum {
    VRM_EV_SET = 1 /* v changed */, VRM_EV_KEEP = 2 /* write v */, VRM_EV_RECENTRE = 4, VRM_EV_OPEN = 8, VRM_EV_CLOSE = 16,
    VRM_EV_TEST = 32, /* run the rumble test (haptics.h) */
    VRM_EV_WINDOW = 64, /* show the game's window once the menu has closed (winview.h) */
};

/* the lines that aren't settings: the preset on the pages Comfort and Graphics, the guide on the page Buttons, the rumble test on the
 * page Feel, the others on the last page */
enum { VRM_ACT = 1000, VRM_ACT_RECENTRE = VRM_ACT, VRM_ACT_RESET, VRM_ACT_CLOSE, VRM_ACT_TEST, VRM_ACT_PRESET, VRM_ACT_GUIDE,
       VRM_ACT_WINDOW };
enum { VRM_PAGES = VRP_N, VRM_ROWS = 8 /* lines a page shows at once */, VRM_LINES = 32 };

typedef struct {
    int side;                        /* VRSET_PS4 or VRSET_PC */
    volatile uint32_t open;
    int page, sel[VRM_PAGES], top[VRM_PAGES];
    int asking, secs;                /* the question, seconds left on it */
    int guide, kind;                 /* the guide is up; whose buttons it shows: BTN_SENSE or BTN_PAD */
    const btn_map *map;              /* the game's, 0: as they come */
    int engine;                      /* GX_*: what the page Graphics can change in this game; GX_NONE: no such page */
    int upscaler;                    /* the game's own upscaler runs on ours (core/upscale.h): its settings have lines */
    int window;                      /* WV_* (winview.h): the game's window can be shown; first line of the page More */
    float v[VRSET_N], was[VRSET_N];  /* now, and as it was opened */
    uint32_t prev, armed, dirty;
    char strip[64];                  /* the performance view's line (perf.h) in place of the hint, when there is one */
    uint64_t repeat_us, ask_until_us;
    volatile uint64_t step_us;       /* the last step; 0: none yet, or switched off for this game */
} vrmenu;

static inline int vrm_same(const float a[VRSET_N], const float b[VRSET_N])
{
    for (int i = 0; i < VRSET_N; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

/* A page's lines: setting ids, or VRM_ACT_*. */
static inline int vrm_lines(const vrmenu *m, int page, int out[VRM_LINES])
{
    int n = 0;
    if (page == VRP_GRAPHICS && m->engine == GX_NONE)
        return 0;
    if (page == VRP_MORE && m->window)
        out[n++] = VRM_ACT_WINDOW;
    if (page == VRP_MORE)
        out[n++] = VRM_ACT_RECENTRE;
    if (vrset_presets_of(page))
        out[n++] = VRM_ACT_PRESET;
    for (int i = 0; i < VRSET_N && n < VRM_LINES - 2; i++)
        if (vrset_defs[i].page == page && (vrset_defs[i].sides & m->side) &&
            (m->upscaler || i < VRSET_UPSCALER || i > VRSET_UPPART) && (page != VRP_GRAPHICS || gx_in(m->engine, i)))
            out[n++] = i;
    if (page == VRP_BUTTONS)
        out[n++] = VRM_ACT_GUIDE;
    if (page == VRP_FEEL)
        out[n++] = VRM_ACT_TEST;
    if (page == VRP_MORE)
        out[n++] = VRM_ACT_RESET, out[n++] = VRM_ACT_CLOSE;
    return n;
}

/* The i-th choice of a setting: its value and its words (n letters). 0 past the last. */
static inline int vrm_choice(const vrset_def *d, int i, float *v, const char **words, int *n)
{
    const char *s = d->choices;
    for (; i > 0; i--) {
        while (*s && *s != '|')
            s++;
        if (!*s++)
            return 0;
    }
    const char *colon = s;
    while (*colon && *colon != ':' && *colon != '|')
        colon++;
    if (*colon != ':' || !vrset_number(s, colon, v))
        return 0;
    const char *e = ++colon;
    while (*e && *e != '|')
        e++;
    *words = colon, *n = (int)(e - colon);
    return 1;
}

/* The choice `by` steps from v (round the ends), as the app's page steps; a value of the player's own goes to the
 * nearest one first. */
static inline float vrm_step_value(const vrset_def *d, float v, int by)
{
    const char *w;
    int n, count = 0, at = 0, exact = 0;
    float c, best = 1e30f;
    while (vrm_choice(d, count, &c, &w, &n)) {
        const float off = c > v ? c - v : v - c;
        if (off < best)
            best = off, at = count, exact = off < 1e-4f;
        count++;
    }
    if (exact)
        at = (at + by + count) % count;
    return vrm_choice(d, at, &c, &w, &n) ? c : d->def;
}

static inline void vrmenu_init(vrmenu *m, int side)
{
    *m = (vrmenu){.side = side};
    vrset_defaults(m->v);
    vrset_defaults(m->was);
}

/* The map the page Buttons and its guide show, and whose buttons: the controller in the player's hands. */
static inline void vrm_buttons(vrmenu *m, const btn_map *map, int kind)
{
    if (m->map != map || m->kind != kind)
        m->map = map, m->kind = kind, m->dirty |= m->page == VRP_BUTTONS;
}

static inline uint32_t vrm_close(vrmenu *m)
{
    m->asking = 0, m->armed = 0, m->guide = 0;
    __atomic_store_n(&m->open, 0, __ATOMIC_RELEASE);
    return VRM_EV_CLOSE;
}

static inline uint32_t vrm_want_close(vrmenu *m, uint64_t now_us)
{
    if (vrm_same(m->v, m->was))
        return vrm_close(m);
    m->asking = 1, m->secs = VRM_ASK_S, m->ask_until_us = now_us + (uint64_t)VRM_ASK_S * 1000000, m->dirty = 1;
    return 0;
}

static inline uint32_t vrm_undo(vrmenu *m)
{
    for (int i = 0; i < VRSET_N; i++)
        m->v[i] = m->was[i];
    return VRM_EV_SET | vrm_close(m);
}

/* Once a frame: `held` (VRM_*) from the controllers, `now` the settings in force (taken when it opens). */
static inline uint32_t vrmenu_step(vrmenu *m, uint32_t held, const float now[VRSET_N], uint64_t now_us)
{
    uint32_t pressed = held & ~m->prev, ev = 0;
    const uint32_t arrows = VRM_UP | VRM_DOWN | VRM_LEFT | VRM_RIGHT;
    m->prev = held;
    __atomic_store_n(&m->step_us, m->open || now[VRSET_MENU] != 0 ? now_us : 0, __ATOMIC_RELEASE);
    if (!m->step_us)
        return 0;
    if (!m->open) {
        if (!(pressed & VRM_TOGGLE))
            return 0;
        for (int i = 0; i < VRSET_N; i++)
            m->v[i] = m->was[i] = now[i];
        m->asking = 0, m->armed = 0, m->dirty = 1;
        __atomic_store_n(&m->open, 1, __ATOMIC_RELEASE);
        return VRM_EV_OPEN;
    }
    if (m->asking) {
        const int left = now_us >= m->ask_until_us ? 0 : (int)((m->ask_until_us - now_us + 999999) / 1000000);
        if (left != m->secs)
            m->secs = left, m->dirty = 1;
        if (!left)
            return vrm_undo(m);
    }
    if (!m->armed) { /* the buttons that opened it say nothing until they are let go */
        m->armed = !held;
        return 0;
    }
    if (pressed & arrows)
        m->repeat_us = now_us + 450000;
    else if ((held & arrows) && now_us >= m->repeat_us)
        pressed |= held & arrows, m->repeat_us = now_us + 140000;
    if (!pressed)
        return 0;
    m->dirty = 1;
    if (m->asking) {
        if (pressed & VRM_OK)
            return VRM_EV_KEEP | vrm_close(m);
        if (pressed & VRM_BACK)
            return vrm_undo(m);
        return 0;
    }
    if (m->guide && !(pressed & VRM_TOGGLE)) {
        m->guide = !(pressed & (VRM_OK | VRM_BACK));
        return 0;
    }
    m->guide = 0;
    if (pressed & (VRM_BACK | VRM_TOGGLE))
        return vrm_want_close(m, now_us);
    if (pressed & (VRM_PREV | VRM_NEXT)) {
        int some[VRM_LINES];
        do
            m->page = (m->page + (pressed & VRM_NEXT ? 1 : VRM_PAGES - 1)) % VRM_PAGES;
        while (!vrm_lines(m, m->page, some));
        return 0;
    }
    int line[VRM_LINES], n = vrm_lines(m, m->page, line), *sel = &m->sel[m->page], *top = &m->top[m->page];
    if (!n)
        return 0;
    if (pressed & (VRM_UP | VRM_DOWN)) {
        *sel = (*sel + (pressed & VRM_DOWN ? 1 : n - 1)) % n;
        *top = *sel < *top ? *sel : *sel >= *top + VRM_ROWS ? *sel - VRM_ROWS + 1 : *top;
        return 0;
    }
    const int id = line[*sel];
    if (id < VRSET_N) {
        const float next = vrm_step_value(&vrset_defs[id], m->v[id], pressed & VRM_LEFT ? -1 : 1);
        if (next != m->v[id])
            m->v[id] = next, ev = VRM_EV_SET;
    } else if (id == VRM_ACT_PRESET) { /* steps like a setting; a mix of the player's own goes to the ends */
        const vrset_preset_list *of = vrset_presets_of(m->page);
        const int at = vrset_preset(of, m->v), left = (pressed & VRM_LEFT) != 0;
        vrset_preset_set(of, m->v, at < 0 ? (left ? VRSET_PRESET_N - 1 : 0) : (at + (left ? VRSET_PRESET_N - 1 : 1)) % VRSET_PRESET_N);
        ev = VRM_EV_SET;
    } else if (pressed & VRM_OK) {
        if (id == VRM_ACT_RECENTRE)
            ev = VRM_EV_RECENTRE;
        else if (id == VRM_ACT_TEST)
            ev = VRM_EV_TEST;
        else if (id == VRM_ACT_GUIDE)
            m->guide = 1;
        else if (id == VRM_ACT_CLOSE)
            ev = vrm_want_close(m, now_us);
        else if (id == VRM_ACT_WINDOW) /* closes as Close does: a change is asked about first */
            ev = VRM_EV_WINDOW | vrm_want_close(m, now_us);
        else if (id == VRM_ACT_RESET) {
            for (int i = 0; i < VRSET_N; i++)
                if (vrset_defs[i].sides & m->side && vrset_defs[i].page != VRP_APP)
                    m->v[i] = vrset_defs[i].def;
            ev = VRM_EV_SET;
        }
    }
    return ev;
}

/* Can the menu answer the controllers now? Not for a game that sends no pictures (loading, a hang, its flat part): the
 * menu isn't stepped then, so neither the shortcut nor an open menu may hold the buttons back. */
static inline int vrm_live(const vrmenu *m, uint64_t now_us)
{
    const uint64_t at = __atomic_load_n(&m->step_us, __ATOMIC_ACQUIRE);
    return at && (now_us < at || now_us - at < VRM_LIVE_US);
}
static inline int vrm_has_input(const vrmenu *m, uint64_t now_us)
{
    return __atomic_load_n(&m->open, __ATOMIC_ACQUIRE) && vrm_live(m, now_us);
}

/* -- the controllers ------------------------------------------------------------------------------------------
 * One controller's buttons on their way to the game. What it may have of `raw`; `hidden` is the controller's own
 * memory of what it may not have yet, `taken` what the shortcut takes away right now (vrm_pad_takes, vrm_sense_takes).
 * Whatever is down at its first read after the menu closed was the menu's, also when the menu saw it first. */
#define VRM_WAS_OPEN 0x80000000u /* libScePad's own "intercepted" bit: never a button */
static inline uint32_t vrm_pass(const vrmenu *m, uint32_t *hidden, uint32_t raw, uint32_t taken, uint64_t now_us)
{
    if (vrm_has_input(m, now_us)) {
        *hidden = VRM_WAS_OPEN;
        return 0;
    }
    if (!vrm_live(m, now_us))
        taken = 0;
    *hidden = (*hidden & VRM_WAS_OPEN ? raw : *hidden & raw) | taken;
    return raw & ~*hidden;
}

/* a DualShock 4's or DualSense's button bits (libScePad's, the Sense controllers' too) */
enum {
    VRM_PAD_L3 = 0x2, VRM_PAD_R3 = 0x4, VRM_PAD_UP = 0x10, VRM_PAD_RIGHT = 0x20, VRM_PAD_DOWN = 0x40, VRM_PAD_LEFT = 0x80,
    VRM_PAD_L1 = 0x400, VRM_PAD_R1 = 0x800, VRM_PAD_TRIANGLE = 0x1000, VRM_PAD_CIRCLE = 0x2000, VRM_PAD_CROSS = 0x4000,
    VRM_PAD_SQUARE = 0x8000, VRM_PAD_TOUCH = 0x100000,
};

static inline uint32_t vrm_stick(float x, float y) /* y up, -1..1 */
{
    const float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax < 0.6f && ay < 0.6f)
        return 0;
    return ax > ay ? (x < 0 ? VRM_LEFT : VRM_RIGHT) : (y < 0 ? VRM_DOWN : VRM_UP);
}

static inline int vrm_pad_chord(uint32_t b)
{
    const uint32_t all = VRM_PAD_L1 | VRM_PAD_R1 | VRM_PAD_TOUCH;
    return (b & all) == all;
}

/* the touchpad belongs to the menu while both shoulder buttons are down */
static inline uint32_t vrm_pad_takes(uint32_t b) { return vrm_pad_chord(b) ? VRM_PAD_TOUCH : 0; }

static inline uint32_t vrm_from_pad(uint32_t b, float lx, float ly)
{
    if (vrm_pad_chord(b))
        return VRM_TOGGLE;
    return vrm_stick(lx, ly) | (b & VRM_PAD_UP ? VRM_UP : 0) | (b & VRM_PAD_DOWN ? VRM_DOWN : 0) | (b & VRM_PAD_LEFT ? VRM_LEFT : 0) |
           (b & VRM_PAD_RIGHT ? VRM_RIGHT : 0) | (b & VRM_PAD_CROSS ? VRM_OK : 0) | (b & VRM_PAD_CIRCLE ? VRM_BACK : 0) |
           (b & VRM_PAD_L1 ? VRM_PREV : 0) | (b & VRM_PAD_R1 ? VRM_NEXT : 0);
}

/* The Sense pair: both grips (L1, R1) and both sticks pressed in. A game never sees the two stick clicks together then;
 * one alone stays its own (running with both hands on a rifle). */
static inline int vrm_sense_chord(uint32_t left, uint32_t right)
{
    return (left & (VRM_PAD_L1 | VRM_PAD_L3)) == (VRM_PAD_L1 | VRM_PAD_L3) &&
           (right & (VRM_PAD_R1 | VRM_PAD_R3)) == (VRM_PAD_R1 | VRM_PAD_R3);
}
static inline uint32_t vrm_sense_takes(uint32_t left, uint32_t right)
{
    return vrm_sense_chord(left, right) ? VRM_PAD_L3 | VRM_PAD_R3 : 0;
}

/* Either stick moves; cross and square (the lower button of each hand) are OK, circle and triangle are back. */
static inline uint32_t vrm_from_sense(uint32_t left, uint32_t right, const float ls[2], const float rs[2])
{
    const uint32_t b = left | right;
    if (vrm_sense_chord(left, right))
        return VRM_TOGGLE;
    return vrm_stick(ls[0], ls[1]) | vrm_stick(rs[0], rs[1]) | (b & (VRM_PAD_CROSS | VRM_PAD_SQUARE) ? VRM_OK : 0) |
           (b & (VRM_PAD_CIRCLE | VRM_PAD_TRIANGLE) ? VRM_BACK : 0) | (b & VRM_PAD_L1 ? VRM_PREV : 0) | (b & VRM_PAD_R1 ? VRM_NEXT : 0);
}

/* -- its place in the room -------------------------------------------------------------------------------------
 * Upright in front of the player, a little below the eyes. Poses: metres, y up, -z ahead (OpenXR's and VrTracker2's). */
typedef struct {
    float pos[3], s, c; /* the panel's middle; sine and cosine of half its turn about up */
} vrm_place;

static inline float vrm_rsqrt(float x) /* 1 / sqrt(x) to a float's last bits, for x > 0 */
{
    union { float f; uint32_t i; } u = {x};
    u.i = 0x5f3759df - (u.i >> 1);
    for (int i = 0; i < 4; i++)
        u.f *= 1.5f - 0.5f * x * u.f * u.f;
    return u.f;
}

/* Put in front of the head (`now`), or again once the player turned 55 degrees away from it or walked 2 m off. */
static inline int vrm_put(vrm_place *p, const float pos[3], const float q[4], int now)
{
    float s = q[1], c = q[3];
    const float n = s * s + c * c, dx = pos[0] - p->pos[0], dy = pos[1] - p->pos[1], dz = pos[2] - p->pos[2];
    if (n > 1e-6f) {
        const float r = vrm_rsqrt(n);
        s *= r, c *= r;
    } else {
        s = 0, c = 1;
    }
    const float f[2] = {-2 * s * c, s * s - c * c}, was[2] = {-2 * p->s * p->c, p->s * p->s - p->c * p->c}; /* ahead: x, z */
    if (!now && f[0] * was[0] + f[1] * was[1] > 0.5736f && dx * dx + dy * dy + dz * dz < 4.0f)
        return 0;
    p->s = s, p->c = c;
    p->pos[0] = pos[0] + VRM_AWAY_M * f[0], p->pos[1] = pos[1] - VRM_BELOW_M, p->pos[2] = pos[2] + VRM_AWAY_M * f[1];
    return 1;
}

static inline void vrm_turn(const float q[4], const float v[3], float o[3])
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
    o[0] = v[0] + w * tx + y * tz - z * ty, o[1] = v[1] + w * ty + z * tx - x * tz, o[2] = v[2] + w * tz + x * ty - y * tx;
}

/* Where an eye sees it: for a view tangent (tx to the right, ty down) and t = (tx, ty, 1) the panel's picture is at
 * u = row[0].t / w, v = row[1].t / w with w = row[2].t, and there is a panel only where w > 0 and u, v are in 0..1. */
static inline void vrm_rows(const vrm_place *p, const float eye[3], const float q[4], float row[3][4])
{
    const float S = 2 * p->s * p->c, C = p->c * p->c - p->s * p->s; /* the panel's turn, undone below */
    const float off[3] = {eye[0] - p->pos[0], eye[1] - p->pos[1], eye[2] - p->pos[2]};
    const float o[3] = {off[0] * C - off[2] * S, off[1], off[0] * S + off[2] * C};
    for (int k = 0; k < 3; k++) {
        const float e[3] = {k == 0 ? 1.0f : 0.0f, k == 1 ? -1.0f : 0.0f, k == 2 ? -1.0f : 0.0f};
        float d[3];
        vrm_turn(q, e, d);
        const float x = d[0] * C - d[2] * S, z = d[0] * S + d[2] * C, w = -z;
        const int seen = o[2] > 0.05f; /* not from behind or inside it */
        row[0][k] = seen ? (o[0] * w + o[2] * x) / VRM_SIZE_M + 0.5f * w : 0;
        row[1][k] = seen ? 0.5f * w - (o[1] * w + o[2] * d[1]) / VRM_SIZE_M : 0;
        row[2][k] = seen ? w : 0;
    }
    row[0][3] = row[1][3] = row[2][3] = 0;
}

/* -- the picture ---------------------------------------------------------------------------------------------- */
typedef struct {
    uint8_t *px;
    int w, h, pitch; /* pixels */
} vrm_picture;

/* one pixel: colour 0xrrggbb over what is there, a 0..255 */
static inline void vrm_over(const vrm_picture *p, int x, int y, uint32_t rgb, int a)
{
    if (x < 0 || y < 0 || x >= p->w || y >= p->h || a <= 0)
        return;
    uint8_t *d = p->px + ((size_t)y * (size_t)p->pitch + (size_t)x) * 4;
    const int c[3] = {(int)(rgb >> 16) & 255, (int)(rgb >> 8) & 255, (int)rgb & 255};
    if (d[3] == 255 || a == 255) {
        for (int i = 0; i < 3; i++)
            d[i] = (uint8_t)(d[i] + ((c[i] - d[i]) * a + (c[i] >= d[i] ? 127 : -127)) / 255);
        d[3] = 255 > d[3] && a == 255 ? 255 : d[3];
        return;
    }
    const int under = d[3] * (255 - a) / 255, sum = a + under; /* over a part that lets the game through */
    for (int i = 0; i < 3; i++)
        d[i] = (uint8_t)(sum ? (c[i] * a + d[i] * under) / sum : 0);
    d[3] = (uint8_t)sum;
}

/* a rounded box with smooth corners; a = 255: as it is, less: see-through */
static inline void vrm_box(const vrm_picture *p, int x, int y, int w, int h, int r, uint32_t rgb, int a)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            const float dx = i < r ? (float)(r - i) - 0.5f : i >= w - r ? (float)(i - (w - r)) + 0.5f : 0;
            const float dy = j < r ? (float)(r - j) - 0.5f : j >= h - r ? (float)(j - (h - r)) + 0.5f : 0;
            int c = a;
            if (dx > 0 && dy > 0) {
                const float d2 = dx * dx + dy * dy, rr = (float)r;
                /* distance to the rim by one step of Newton from r: right to a hundredth near it */
                const float d = 0.5f * (d2 / rr + rr), in = rr - d + 0.5f;
                c = in <= 0 || d2 > (rr + 1) * (rr + 1) ? 0 : in >= 1 ? a : (int)((float)a * in);
            }
            vrm_over(p, x + i, y + j, rgb, c);
        }
}

/* the glyph of a character (UTF-8, as far as the table goes) */
enum { VRM_SIGN_CROSS = 96, VRM_SIGN_CIRCLE, VRM_SIGN_LEFT, VRM_SIGN_RIGHT };
static inline int vrm_next(const char **s, const char *end)
{
    const uint8_t c = (uint8_t)*(*s)++;
    if (c >= 32 && c < 127)
        return c - 32;
    if (c == 0xc2 && *s < end && (uint8_t)**s == 0xb0) {
        (*s)++;
        return 95; /* the degree sign */
    }
    if (c >= 1 && c <= 4)
        return VRM_SIGN_CROSS + c - 1; /* "\1" cross, "\2" circle, "\3" left, "\4" right */
    while (*s < end && ((uint8_t)**s & 0xc0) == 0x80)
        (*s)++;
    return 0;
}
static inline int vrm_len(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}
static inline int vrm_text_width(const vrm_face *f, const char *s, int n)
{
    int adv = 0;
    for (const char *end = s + n; s < end;)
        adv += f->g[vrm_next(&s, end)].adv;
    return (adv + 15) / 16;
}
/* n letters of s, the line's top at y */
static inline void vrm_text(const vrm_picture *p, const vrm_face *f, int x, int y, const char *s, int n, uint32_t rgb)
{
    int at = x * 16;
    for (const char *end = s + n; s < end;) {
        const vrm_glyph *g = &f->g[vrm_next(&s, end)];
        const uint8_t *px = f->px + g->at;
        const int gx = (at + 8) / 16 + g->x;
        for (int j = 0, k = 0; j < g->h; j++)
            for (int i = 0; i < g->w; i++, k++)
                vrm_over(p, gx + i, y + g->y + j, rgb, ((px[k >> 1] >> (k & 1 ? 4 : 0)) & 15) * 17);
        at += g->adv;
    }
}

/* Ghost VR's colours on the page: white on near black, the mint of its buttons for what is chosen or changed */
enum { VRM_INK = 0xf2f6f4, VRM_DIM = 0xaab6b4, VRM_MINT = 0x5fe08d, VRM_GLASS = 0x0b1016, VRM_LIFT = 0x22303a, VRM_DARK = 0x06210f };

/* What each button does in the game: the hand's own on the left of each half, what it is there on the right, the
 * second set's after a stroke. The D-pad and the touchpad only when they aren't as they come. */
static inline void vrm_guide(const vrmenu *m, const vrm_picture *p)
{
    static const uint8_t left[] = {BTN_L2, BTN_L1, BTN_L3, BTN_TRIANGLE, BTN_SQUARE, BTN_CREATE, BTN_UP, BTN_DOWN};
    static const uint8_t right[] = {BTN_R2, BTN_R1, BTN_R3, BTN_CIRCLE, BTN_CROSS, BTN_OPTIONS, BTN_LEFT, BTN_RIGHT, BTN_TOUCH};
    btn_map plain;
    const btn_map *map = m->map;
    if (!map)
        btn_plain(&plain), map = &plain;
    const vrm_face *t = &vrm_text_face, *s = &vrm_small;
    const int two = map->shift < BTN_N;
    for (int side = 0; side < 2; side++) {
        const int x = side ? VRM_W / 2 + 22 : 42, w = VRM_W / 2 - 64, n = side ? (int)sizeof right : (int)sizeof left;
        const char *head = side ? "Right hand" : "Left hand";
        vrm_text(p, s, x, 108, head, vrm_len(head), VRM_DIM);
        for (int i = 0, y = 148; i < n; i++) {
            const int from = side ? right[i] : left[i], to = btn_does(map, m->v, m->kind, from, 0), to2 = btn_does(map, m->v, m->kind, from, 1);
            const int stays = (btn_stays(map, m->v, m->kind) & BTN_BIT(from)) != 0 && to != BTN_OFF, same = to == from && to2 == from && !stays;
            if (same && from >= BTN_UP && from != BTN_OPTIONS && from != BTN_CREATE)
                continue;
            const char *words = from == btn_crouch(m->v) ? "Crouch" : from == map->shift ? "Second set" :
                                to == BTN_OFF ? "Nothing" : btn_defs[to].label;
            const char *more = two && to2 != to ? to2 == BTN_OFF ? "Nothing" : btn_defs[to2].label : 0;
            if (i & 1)
                vrm_box(p, x - 12, y - 6, w + 24, 56, 16, VRM_LIFT, 110);
            const int wide = vrm_text_width(t, btn_defs[from].label, vrm_len(btn_defs[from].label)) + vrm_text_width(t, words, vrm_len(words)) +
                             (stays ? vrm_text_width(s, "stays", 5) + 10 : 0) + 12;
            const vrm_face *f = more || wide > w ? s : t; /* with the second set's beside it, or too long: small */
            vrm_text(p, f, x, y + (44 - f->line) / 2, btn_defs[from].label, vrm_len(btn_defs[from].label), VRM_DIM);
            int at = x + w - vrm_text_width(f, words, vrm_len(words));
            if (stays && !more) {
                vrm_text(p, s, x + w - vrm_text_width(s, "stays", 5), y + (44 - s->line) / 2 + 2, "stays", 5, VRM_MINT);
                at -= vrm_text_width(s, "stays", 5) + 10;
            }
            if (more) {
                const int mw = vrm_text_width(f, more, vrm_len(more));
                vrm_text(p, f, x + w - mw, y + (44 - f->line) / 2, more, vrm_len(more), VRM_MINT);
                at -= mw + 18;
                vrm_text(p, f, x + w - mw - 13, y + (44 - f->line) / 2, "/", 1, VRM_DIM);
            }
            vrm_text(p, f, at, y + (44 - f->line) / 2, words, vrm_len(words), to == from && !stays ? VRM_INK : VRM_MINT);
            y += 56;
        }
    }
    char line[48] = "Second set: hold ";
    if (two) {
        int k = vrm_len(line);
        for (const char *c = btn_defs[map->shift].label; *c; c++)
            line[k++] = *c;
        line[k] = 0;
        vrm_text(p, s, (VRM_W - vrm_text_width(s, line, k)) / 2, VRM_H - 88, line, k, VRM_DIM);
    }
    vrm_text(p, s, (VRM_W - vrm_text_width(s, "\2  Back", 7)) / 2, VRM_H - 52, "\2  Back", 7, VRM_DIM);
}

static inline void vrmenu_draw(vrmenu *m, uint8_t *rgba, int pitch)
{
    const vrm_picture p = {rgba, VRM_W, VRM_H, pitch};
    static const char *const pages[VRM_PAGES] = {"Picture", "Colour", "Comfort", "Buttons", "Feel", "Graphics", "More"};
    const vrm_face *t = &vrm_text_face, *s = &vrm_small;
    for (int y = 0; y < VRM_H; y++)
        for (int x = 0; x < VRM_W * 4; x++)
            rgba[((size_t)y * (size_t)pitch) * 4 + (size_t)x] = 0;
    vrm_box(&p, 0, 0, VRM_W, VRM_H, 36, VRM_GLASS, 242);
    /* the pages: small when all seven are there */
    const vrm_face *tab = m->engine == GX_NONE ? t : s;
    int x = 30, any[VRM_LINES];
    for (int i = 0; i < VRM_PAGES; i++) {
        if (!vrm_lines(m, i, any))
            continue;
        const int n = vrm_len(pages[i]), w = vrm_text_width(tab, pages[i], n) + 28;
        if (i == m->page)
            vrm_box(&p, x, 28, w, 56, 28, VRM_MINT, 255);
        vrm_text(&p, tab, x + 14, 28 + (56 - tab->line) / 2, pages[i], n, i == m->page ? VRM_DARK : VRM_DIM);
        x += w + 4;
    }
    if (m->guide) {
        vrm_guide(m, &p);
        return;
    }
    /* the lines */
    int line[VRM_LINES];
    const int n = vrm_lines(m, m->page, line), top = m->top[m->page];
    for (int r = 0; r < VRM_ROWS && top + r < n; r++) {
        const int id = line[top + r], y = 108 + r * 70, on = top + r == m->sel[m->page] && !m->asking, ty = y + (62 - t->line) / 2;
        if (on)
            vrm_box(&p, 24, y, VRM_W - 48, 62, 20, VRM_LIFT, 255);
        const char *name = id == VRM_ACT_WINDOW ? (m->window == 2 ? "REFramework's menu" : "The game's window") :
                           id == VRM_ACT_RECENTRE ? "Centre the view" : id == VRM_ACT_RESET ? "Reset all settings" :
                           id == VRM_ACT_CLOSE ? "Close" : id == VRM_ACT_TEST ? "Test rumble and triggers" :
                           id == VRM_ACT_PRESET ? (m->page == VRP_GRAPHICS ? "Graphics" : "Comfort") : id == VRM_ACT_GUIDE ? "What each button does" : vrset_defs[id].name;
        const int next_start = *name == '*';
        name += next_start;
        vrm_text(&p, t, 48, ty, name, vrm_len(name), VRM_INK);
        if (id == VRM_ACT_GUIDE) {
            const int changed = m->map ? btn_changed(m->map) : 0;
            char said[16] = "0 changed";
            said[0] = (char)('0' + changed / 10), said[1] = (char)('0' + changed % 10);
            const char *w = changed > 9 ? said : said + 1;
            if (changed)
                for (int i = 0; i < 9; i++)
                    said[2 + i] = " changed"[i];
            if (changed)
                vrm_text(&p, t, VRM_W - 48 - 26 - vrm_text_width(t, w, vrm_len(w)), ty, w, vrm_len(w), VRM_MINT);
        }
        if (id >= VRSET_N && id != VRM_ACT_PRESET)
            continue;
        const vrset_def *d = id < VRSET_N ? &vrset_defs[id] : 0;
        const char *words = "your own";
        int wn = 8, set = 1;
        float c;
        if (!d) {
            const vrset_preset_list *of = vrset_presets_of(m->page);
            const int at = vrset_preset(of, m->v);
            if (at >= 0)
                words = of->of[at].name, wn = vrm_len(words), set = at != 0;
        } else {
            set = m->v[id] != d->def;
        }
        for (int i = 0; d; i++) {
            const char *w;
            int k;
            if (!vrm_choice(d, i, &c, &w, &k))
                break;
            if (c - m->v[id] < 1e-4f && m->v[id] - c < 1e-4f) {
                words = w, wn = k;
                break;
            }
        }
        const int vw = vrm_text_width(t, words, wn), right = VRM_W - 48 - 26;
        vrm_text(&p, t, right - vw, ty, words, wn, set ? VRM_MINT : VRM_DIM);
        if (d && next_start && m->v[id] != m->was[id])
            vrm_text(&p, s, 48 + vrm_text_width(t, name, vrm_len(name)) + 16, y + (62 - s->line) / 2 + 2, "next start", 10, VRM_DIM);
        if (on) {
            vrm_text(&p, t, right - vw - 30, ty, "\3", 1, VRM_INK);
            vrm_text(&p, t, right + 2, ty, "\4", 1, VRM_INK);
        }
    }
    /* more lines above or below: a mark at the side */
    if (n > VRM_ROWS) {
        const int h = VRM_ROWS * 70 - 8;
        vrm_box(&p, VRM_W - 16, 108, 6, h, 3, VRM_LIFT, 255);
        vrm_box(&p, VRM_W - 16, 108 + h * top / n, 6, h * VRM_ROWS / n, 3, VRM_DIM, 255);
    }
    if (!m->asking) {
        const char *hint = m->strip[0] ? m->strip : "\3 \4  Change     L1 R1  Page     \2  Close";
        const int hn = vrm_len(hint);
        vrm_text(&p, s, (VRM_W - vrm_text_width(s, hint, hn)) / 2, VRM_H - 52, hint, hn, m->strip[0] ? VRM_INK : VRM_DIM);
        return;
    }
    /* the question, over the lines */
    vrm_box(&p, 84, 250, VRM_W - 168, 232, 32, VRM_LIFT, 255);
    const char *q = "Keep these settings?";
    vrm_text(&p, t, (VRM_W - vrm_text_width(t, q, vrm_len(q))) / 2, 284, q, vrm_len(q), VRM_INK);
    vrm_box(&p, 124, 356, 250, 72, 36, VRM_MINT, 255);
    vrm_text(&p, t, 124 + (250 - vrm_text_width(t, "\1 Keep", 6)) / 2, 356 + (72 - t->line) / 2, "\1 Keep", 6, VRM_DARK);
    char undo[12] = "\2 Undo  ";
    int un = 8;
    if (m->secs >= 10)
        undo[un++] = (char)('0' + m->secs / 10 % 10);
    undo[un++] = (char)('0' + m->secs % 10);
    vrm_box(&p, 394, 356, 250, 72, 36, VRM_GLASS, 255);
    vrm_text(&p, t, 394 + (250 - vrm_text_width(t, undo, un)) / 2, 356 + (72 - t->line) / 2, undo, un, VRM_INK);
}

#endif
