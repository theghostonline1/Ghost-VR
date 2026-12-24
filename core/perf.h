/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * perf.h: the performance view, one for both tracks: PS5XR (pc/ps5xr/runtime/src/xr_perf.c) and TGOVR's agent
 * (ps4/agent/perf.c). They say when a picture of the game came and what else they measured; the counting, the numbers'
 * meaning and the picture are here.
 *
 *  - Real: pictures the game drew in the last second. Made: pictures Ghost VR put between them. Shown: pictures the
 *    headset got, real and made. 1% low: the frame rate of the slowest hundredth of the last ten seconds' frames.
 *  - A wait of a second or more (a level loading) is no frame time: it counts for nothing.
 *  - A number nobody measured isn't on it. Temperatures and power are the console's own sensors, read only while the
 *    view is on.
 *  - Shown in front of the player, low in the view, the same place in both eyes; as one line on the menu while that is
 *    open, so a setting's price shows as it is changed.
 * Freestanding C11 without libm, as vrmenu.h, whose letters and boxes it draws with; tests/core/test_perf.c. */
#ifndef GV_PERF_H
#define GV_PERF_H

#include <stdint.h>
#include "vrmenu.h"

enum { PRF_OFF, PRF_FPS, PRF_ALL, PRF_TURNED }; /* core/vrset.h `perf`; TURNED: all of it while a controller is upside down */
enum { PRF_RING = 2048, PRF_WINDOW_MS = 10000, PRF_PAUSE_MS = 1000, PRF_BARS = 110, PRF_EVERY_US = 500000 };
enum { PRF_W = 480, PRF_H = 296 /* at most; prf_draw says how much it used */ };
#define PRF_M_PER_PX 0.00133f /* 20 of its pixels a degree at PRF_AWAY_M, as the menu's */
#define PRF_AWAY_M 1.5f
#define PRF_LOW_M 0.40f       /* its top edge this far below straight ahead: 15 degrees */

/* -- the meter ------------------------------------------------------------------------------------------------- */
typedef struct {
    int cpu_c, gpu_c; /* degrees; 0: not known, here and below */
    int mhz, watts, fan;
} prf_sensors;

/* from TGOVR's payload to its agent in the game (ps4/payload/main.c perf_tick) */
typedef struct {
    uint32_t everywhere; /* prf_everywhere of the app's file */
    prf_sensors sense;
} prf_live;

/* what the view says, worked out every PRF_EVERY_US */
typedef struct {
    float real, made, shown, low, hz;
    float gpu_game, gpu_ours, cpu_game; /* ms a frame, < 0: not measured */
    const char *made_off; /* made pictures were asked for and are off this run: what the view says for them ("off: memory");
                           * NULL when they aren't asked for or run (PS5XR, xr_vulkan.c; report 707 saw nothing say so) */
    int game_w, game_h, out_w, out_h;
    prf_sensors sense;
    uint8_t bar[PRF_BARS]; /* the last frames in fifths of a refresh, the newest last; 0: none */
} prf_numbers;

typedef struct {
    uint16_t ms50[PRF_RING]; /* frame times in fiftieths of a millisecond */
    uint32_t at, n;
    uint64_t last_us, read_us;
    uint32_t made;           /* pictures made since the last reading */
    uint64_t shown, shown_was;
    int shown_known;
    float gpu_game, gpu_ours, cpu_game; /* sums since the last reading */
    uint32_t n_game, n_ours, n_cpu;
    prf_numbers out;
} perf_meter;

static inline void prf_start(perf_meter *m)
{
    *m = (perf_meter){0};
    m->out.gpu_game = m->out.gpu_ours = m->out.cpu_game = -1;
}

/* a picture of the game's came */
static inline void prf_frame(perf_meter *m, uint64_t now_us)
{
    const uint64_t d = now_us - m->last_us;
    const int first = !m->last_us;
    m->last_us = now_us;
    if (first || d >= PRF_PAUSE_MS * 1000ull)
        return;
    m->ms50[m->at] = (uint16_t)((d + 10) / 20);
    m->at = (m->at + 1) % PRF_RING;
    m->n += m->n < PRF_RING;
}
static inline void prf_made(perf_meter *m, uint32_t pictures) { m->made += pictures; }
static inline void prf_shown(perf_meter *m, uint64_t total) /* counted since the start, by the headset's side */
{
    if (!m->shown_known)
        m->shown_was = total, m->shown_known = 1;
    m->shown = total;
}
static inline void prf_game_gpu(perf_meter *m, float ms) { m->gpu_game += ms, m->n_game++; }
static inline void prf_our_gpu(perf_meter *m, float ms) { m->gpu_ours += ms, m->n_ours++; }
static inline void prf_game_cpu(perf_meter *m, float ms) { m->cpu_game += ms, m->n_cpu++; }

/* the i-th frame time back from the newest, fiftieths of a millisecond */
static inline uint32_t prf_back(const perf_meter *m, uint32_t i) { return m->ms50[(m->at + PRF_RING - 1 - i) % PRF_RING]; }

/* frames a second over the last `ms` */
static inline float prf_rate(const perf_meter *m, uint32_t ms)
{
    uint32_t sum = 0, k = 0;
    while (k < m->n && sum < ms * 50)
        sum += prf_back(m, k++);
    return sum ? (float)k * 50000.0f / (float)sum : 0;
}

/* The mean time of the slowest hundredth of the window's frames (one frame at least), as a rate. */
static inline float prf_low(const perf_meter *m)
{
    uint32_t sum = 0, k = 0, n, held = 0, slow[PRF_RING / 100 + 1]; /* the slowest so far, the slowest first */
    while (k < m->n && sum < PRF_WINDOW_MS * 50)
        sum += prf_back(m, k++);
    if (!k)
        return 0;
    n = k / 100 ? k / 100 : 1;
    for (uint32_t i = 0; i < k; i++) {
        const uint32_t t = prf_back(m, i);
        if (held == n && t <= slow[n - 1])
            continue;
        uint32_t at = held < n ? held++ : n - 1;
        for (; at && slow[at - 1] < t; at--)
            slow[at] = slow[at - 1];
        slow[at] = t;
    }
    sum = 0;
    for (uint32_t i = 0; i < n; i++)
        sum += slow[i];
    return sum ? (float)n * 50000.0f / (float)sum : 0;
}

/* 1 when the numbers (m->out) are new; hz: the headset's refresh */
static inline int prf_read(perf_meter *m, uint64_t now_us, float hz)
{
    prf_numbers *o = &m->out;
    const uint64_t d = now_us - m->read_us;
    if (m->read_us && d < PRF_EVERY_US)
        return 0;
    const float s = m->read_us ? (float)d * 1e-6f : 0;
    m->read_us = now_us;
    o->hz = hz;
    o->real = prf_rate(m, 1000);
    o->low = prf_low(m);
    o->made = s > 0 ? (float)m->made / s : 0;
    o->shown = m->shown_known && s > 0 ? (float)(m->shown - m->shown_was) / s : o->real + o->made;
    o->gpu_game = m->n_game ? m->gpu_game / (float)m->n_game : -1;
    o->gpu_ours = m->n_ours ? m->gpu_ours / (float)m->n_ours : -1;
    o->cpu_game = m->n_cpu ? m->cpu_game / (float)m->n_cpu : -1;
    m->made = 0, m->shown_was = m->shown;
    m->gpu_game = m->gpu_ours = m->cpu_game = 0;
    m->n_game = m->n_ours = m->n_cpu = 0;
    for (uint32_t i = 0; i < PRF_BARS; i++) {
        const float k = i < m->n && hz > 0 ? (float)prf_back(m, i) * hz / 10000.0f : 0; /* fifths of a refresh */
        o->bar[PRF_BARS - 1 - i] = (uint8_t)(k > 254 ? 254 : k > 0 && k < 1 ? 1 : k + 0.5f);
    }
    return 1;
}

/* Which view there is: the game's own setting, the app's switch for every game (the file /data/ghostvr/osd) and whether
 * a controller is held upside down; the bigger one wins. */
static inline int prf_level(float setting, int everywhere, int turned)
{
    const int own = setting >= PRF_TURNED ? (turned ? PRF_ALL : PRF_OFF) : (int)setting;
    return own > everywhere ? own : everywhere;
}

/* The file's first letter: f = frames a second only, anything else (older versions wrote "resolution") all of it. */
static inline int prf_everywhere(int there, char first) { return !there ? PRF_OFF : first == 'f' ? PRF_FPS : PRF_ALL; }

/* A Sense controller turned over on purpose: its top at least 135 degrees from up for 0.6 s; up again past 110. */
typedef struct {
    uint64_t since[2];
    int on[2];
} prf_turn;
static inline int prf_turned(prf_turn *t, int side, int connected, const float q[4], uint64_t now_us)
{
    const float up = 1 - 2 * (q[0] * q[0] + q[2] * q[2]); /* how far its top points up */
    if (!connected || up > (t->on[side] ? -0.342f : -0.707f))
        t->since[side] = 0, t->on[side] = 0;
    else if (!t->since[side])
        t->since[side] = now_us;
    else if (now_us - t->since[side] >= 600000)
        t->on[side] = 1;
    return t->on[0] || t->on[1];
}

/* What a sensor says, when it can be true at all (some firmwares hand back nonsense: LZ4 Compression's 5.2e13 MHz). */
static inline int prf_sane(long v, long lo, long hi) { return v >= lo && v <= hi ? (int)v : 0; }

/* -- the picture ------------------------------------------------------------------------------------------------ */
typedef struct {
    char s[64];
    int n;
} prf_line;
static inline void prf_put(prf_line *l, const char *s)
{
    for (; *s && l->n < 63; s++)
        l->s[l->n++] = *s;
    l->s[l->n] = 0;
}
static inline void prf_num(prf_line *l, float v, int decimals)
{
    char t[12];
    int n = 0;
    float k = v < 0 ? 0 : v > 99999 ? 99999 : v;
    uint32_t x = (uint32_t)(decimals ? k * 10 + 0.5f : k + 0.5f);
    if (decimals)
        t[n++] = (char)('0' + x % 10), t[n++] = '.', x /= 10;
    do
        t[n++] = (char)('0' + x % 10), x /= 10;
    while (x);
    while (n && l->n < 63)
        l->s[l->n++] = t[--n];
    l->s[l->n] = 0;
}

static inline void prf_ms(prf_line *l, float v) { prf_num(l, v, v < 99.9f), prf_put(l, " ms"); }

enum { VRM_AMBER = 0xf2c14e, VRM_RED = 0xf2705e };
static inline uint32_t prf_colour(float fifths) { return fifths <= 6.5f ? VRM_MINT : fifths <= 11.5f ? VRM_AMBER : VRM_RED; }

typedef struct {
    const char *name;
    prf_line v;
} prf_cell;

/* what there is to say in the two columns; back: how many (10 at most) */
static inline int prf_cells(const prf_numbers *o, int level, prf_cell c[10])
{
    int n = 0;
#define PRF_CELL(title) (c[n].name = (title), c[n].v.n = 0, c[n].v.s[0] = 0, &c[n++].v)
    if (level != PRF_FPS) {
        prf_line *l = PRF_CELL("Shown");
        prf_num(l, o->shown, 0), prf_put(l, " / "), prf_num(l, o->hz, 0), prf_put(l, " Hz");
        if (o->made >= 0.5f)
            prf_num(PRF_CELL("Made"), o->made, 0);
        else if (o->made_off)
            prf_put(PRF_CELL("Made"), o->made_off);
        if (o->gpu_game >= 0)
            l = PRF_CELL("Game GPU"), prf_ms(l, o->gpu_game);
        if (o->gpu_ours >= 0)
            l = PRF_CELL("Ghost VR"), prf_ms(l, o->gpu_ours);
        if (o->cpu_game >= 0)
            l = PRF_CELL("Game CPU"), prf_ms(l, o->cpu_game);
        if (o->sense.cpu_c)
            l = PRF_CELL("CPU"), prf_num(l, (float)o->sense.cpu_c, 0), prf_put(l, "\xc2\xb0");
        if (o->sense.gpu_c)
            l = PRF_CELL("GPU"), prf_num(l, (float)o->sense.gpu_c, 0), prf_put(l, "\xc2\xb0");
        if (o->sense.mhz)
            l = PRF_CELL("Clock"), prf_num(l, (float)o->sense.mhz / 1000.0f, 1), prf_put(l, " GHz");
        if (o->sense.watts)
            l = PRF_CELL("Power"), prf_num(l, (float)o->sense.watts, 0), prf_put(l, " W");
        if (o->sense.fan)
            l = PRF_CELL("Fan"), prf_num(l, (float)o->sense.fan, 0), prf_put(l, "%");
    }
#undef PRF_CELL
    return n;
}

/* The picture's rows with n cells. */
static inline int prf_height(const prf_numbers *o, int level, int n)
{
    return level == PRF_FPS ? 56 : 126 + ((n + 1) / 2 + (o->game_w > 0)) * 27 + 8;
}

/* The view's picture at rgba (PRF_W x PRF_H, pitch in pixels). Back: how many rows of it there are. */
static inline int prf_draw(const prf_numbers *o, int level, uint8_t *rgba, int pitch)
{
    const vrm_picture p = {rgba, PRF_W, PRF_H, pitch};
    const vrm_face *t = &vrm_text_face, *s = &vrm_small;
    prf_cell c[10];
    const int n = prf_cells(o, level, c), h = prf_height(o, level, n);
    const int size = level != PRF_FPS && o->game_w > 0, rows = (n + 1) / 2 + size;
    for (int y = 0; y < PRF_H; y++)
        for (int x = 0; x < PRF_W * 4; x++)
            rgba[((size_t)y * (size_t)pitch) * 4 + (size_t)x] = 0;
    vrm_box(&p, 0, 0, PRF_W, h, 18, VRM_GLASS, 225);
    /* the two that matter most */
    prf_line a = {{0}, 0}, b = {{0}, 0};
    prf_num(&a, o->real, 0), prf_put(&a, " fps");
    prf_put(&b, "1% low "), prf_num(&b, o->low, 0);
    vrm_text(&p, t, 20, 28 - t->line / 2, a.s, a.n, prf_colour(o->real > 0 ? 5 * o->hz / o->real : 99));
    vrm_text(&p, s, PRF_W - 20 - vrm_text_width(s, b.s, b.n), 29 - s->line / 2, b.s, b.n, VRM_INK);
    if (level == PRF_FPS)
        return h;
    /* each frame's time, four refreshes high, a line at one refresh */
    for (int i = 0; i < PRF_BARS; i++) {
        const int v = o->bar[i], tall = v * 3 > 60 ? 60 : v * 3;
        const uint32_t rgb = prf_colour((float)v);
        for (int y = 0; y < tall; y++)
            for (int x = 0; x < 3; x++)
                vrm_over(&p, 20 + i * 4 + x, 115 - y, rgb, 255);
    }
    for (int x = 20; x < PRF_W - 20; x++)
        vrm_over(&p, x, 115 - 15, VRM_INK, 110);
    for (int i = 0; i < n; i++) {
        const int x = 20 + (i & 1) * 228, y = 126 + i / 2 * 27;
        vrm_text(&p, s, x, y, c[i].name, vrm_len(c[i].name), VRM_DIM);
        vrm_text(&p, s, x + 212 - vrm_text_width(s, c[i].v.s, c[i].v.n), y, c[i].v.s, c[i].v.n, VRM_INK);
    }
    if (size) {
        prf_line l = {{0}, 0};
        prf_num(&l, (float)o->game_w, 0), prf_put(&l, " x "), prf_num(&l, (float)o->game_h, 0);
        prf_put(&l, "  \4  "), prf_num(&l, (float)o->out_w, 0), prf_put(&l, " x "), prf_num(&l, (float)o->out_h, 0);
        vrm_text(&p, s, 20, 126 + (rows - 1) * 27, "Size", 4, VRM_DIM);
        vrm_text(&p, s, PRF_W - 20 - vrm_text_width(s, l.s, l.n), 126 + (rows - 1) * 27, l.s, l.n, VRM_INK);
    }
    return h;
}

/* The same as one line on the open menu (vrmenu.h `strip`). */
static inline void prf_strip(const prf_numbers *o, char out[64])
{
    prf_line l = {{0}, 0};
    prf_num(&l, o->real, 0), prf_put(&l, " fps    1% low "), prf_num(&l, o->low, 0);
    if (o->gpu_game >= 0)
        prf_put(&l, "    Game "), prf_ms(&l, o->gpu_game);
    if (o->gpu_ours >= 0)
        prf_put(&l, "    Ghost VR "), prf_ms(&l, o->gpu_ours);
    for (int i = 0; i < 64; i++)
        out[i] = i <= l.n ? l.s[i] : 0;
}

/* Where an eye sees the view (its picture h rows high), eye_x metres from the middle of the head: as vrm_rows. */
static inline void prf_rows(float eye_x, int h, float row[3][4])
{
    const float w_m = PRF_W * PRF_M_PER_PX, h_m = (float)h * PRF_M_PER_PX;
    for (int i = 0; i < 12; i++)
        row[i / 4][i % 4] = 0;
    row[0][0] = PRF_AWAY_M / w_m, row[0][2] = eye_x / w_m + 0.5f;
    row[1][1] = PRF_AWAY_M / h_m, row[1][2] = -PRF_LOW_M / h_m;
    row[2][2] = 1;
}

#endif
