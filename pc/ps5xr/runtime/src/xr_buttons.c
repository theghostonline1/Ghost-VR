/* What each button does in this game (xr_buttons.h, core/buttons.h; TGOVR's side: ps4/agent/buttons.c).
 *
 *  - The Sense pair, or a remote headset's, is one controller here: a map can give a hand the other's buttons, which a
 *    game's bindings then see. No PC VR controller has a D-pad: one made of buttons pushes the left stick.
 *  - Swapped hands change places whole: poses, sticks, buttons, and the rumble on its way back (xr_input.c). A
 *    DualSense standing in for the hands keeps its places, only its buttons change over.
 *  - The host's DualSense (prospero-win's title) gets the same map; its edges are counted again from what the game saw.
 *  - A game that only knows a gamepad (core/sense_pad.h; the setting Sense as gamepad) gets the Sense pair as one: added
 *    to the DualSense on its way to the game, and in its place when it is off.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "xr_buttons.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "buttons.h"
#include "sense_pad.h"
#include "xr_internal.h"
#include "xr_set.h"

static struct {
    btn_state sense, pad;
    uint32_t pad_given; /* what the game last saw held, while anything here is on */
    bool pad_on;
} B;

#define AS_PAD_FRESH_US 500000u  /* read longer ago than this: the pair is gone */
#define AS_PAD_UNREAD_US 8000000u /* a game that asked for no motion controller by now knows none */

/* Why the Sense pair isn't the game's gamepad (keep_pad), for the gamepad's line (buttons_tell_pad) */
enum { PAIR_IS, PAIR_SETTING_OFF, PAIR_NONE, PAIR_DUALSENSE, PAIR_HANDS_READ, PAIR_NOT_YET, PAIR_NOT_READ };
static const char *const k_pair_why[] = {
    [PAIR_SETTING_OFF] = "isn't the gamepad: Sense as gamepad is off",
    [PAIR_NONE] = "isn't the gamepad: neither Sense controller is connected",
    [PAIR_DUALSENSE] = "isn't the gamepad: the DualSense stands in for the hands",
    [PAIR_HANDS_READ] = "isn't the gamepad: the game reads them as motion controllers",
    [PAIR_NOT_YET] = "isn't the gamepad yet: the game may still ask for motion controllers",
    [PAIR_NOT_READ] = "isn't the gamepad: they weren't read",
};

/* The Sense pair on its way into the game's gamepad: read on the game's thread, given on the host's. */
static pthread_mutex_t as_pad_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    bool flat;          /* a game known to take only a gamepad */
    bool read;          /* the game reads the hands itself */
    bool on, said;
    uint8_t why;        /* PAIR_*: on, or why not */
    uint64_t start_us, us, host_us; /* this output's start; the hands last read; the host's gamepad last came by */
    btn_pad p;
    spad s;
    uint32_t given;     /* the buttons of the pair the game saw held */
} G;

/* What the game's gamepad got of the DualSense and the Sense pair, every 10 s while anything on it moves (the host's
 * thread only). Devil May Cry 5 700 713 "Controllers aren't working": nothing said whether a press of the DualSense
 * reached the game, what the headset menu kept from it, or why the Sense pair wasn't its gamepad (713's never connected). */
#define PAD_TELL_US 10000000u
#define PAD_TELL_LINES 60
static struct {
    uint64_t from_us;
    uint32_t samples, menu;         /* the host's samples in this window; of them, the headset menu had the pad */
    uint32_t raw, got, kept, sense; /* buttons: the DualSense held; the game got; held but not got (the menu, a map); the Sense pair's */
    uint8_t far[2][2];              /* the sticks furthest from the middle, 0..127: the DualSense's, the game's */
    uint8_t trig[2][2];             /* L2 and R2 at the most: the DualSense's, the game's */
    uint8_t why;
    unsigned lines;
} T;

static const struct { uint32_t btn; uint8_t side, id; } k_map[] = {
    {PSVR2_BTN_TRIGGER, 0, BTN_L2}, {PSVR2_BTN_TRIGGER, 1, BTN_R2}, {PSVR2_BTN_GRIP, 0, BTN_L1}, {PSVR2_BTN_GRIP, 1, BTN_R1},
    {PSVR2_BTN_X, 0, BTN_SQUARE},   {PSVR2_BTN_Y, 0, BTN_TRIANGLE}, {PSVR2_BTN_A, 1, BTN_CROSS}, {PSVR2_BTN_B, 1, BTN_CIRCLE},
    {PSVR2_BTN_STICK, 0, BTN_L3},   {PSVR2_BTN_STICK, 1, BTN_R3},   {PSVR2_BTN_MENU, 0, BTN_CREATE}, {PSVR2_BTN_MENU, 1, BTN_OPTIONS},
};
enum { MAP_N = sizeof k_map / sizeof k_map[0] };

void buttons_start(const char *game)
{
    memset(&B, 0, sizeof B);
    pthread_mutex_lock(&as_pad_lock);
    memset(&G, 0, sizeof G);
    G.flat = spad_flat_game(game);
    G.start_us = psvr2_now_us();
    G.why = PAIR_NOT_READ;
    pthread_mutex_unlock(&as_pad_lock);
    memset(&T, 0, sizeof T);
}

void buttons_read(void) { __atomic_store_n(&G.read, true, __ATOMIC_RELAXED); }

bool buttons_as_pad(void)
{
    pthread_mutex_lock(&as_pad_lock);
    const uint64_t now = psvr2_now_us();
    const bool on = G.on && now - G.us < AS_PAD_FRESH_US && now - G.host_us < AS_PAD_FRESH_US;
    pthread_mutex_unlock(&as_pad_lock);
    return on;
}

/* both hands as the game would have them, kept for the gamepad; p NULL: the menu has them */
static void keep_pad(const psvr2_controller c[2], const btn_pad *p)
{
    const uint64_t now = psvr2_now_us();
    const int way = (int)set_value(VRSET_GAMEPAD);
    bool sense = false, stand_in = false;
    for (int side = 0; side < 2; side++) { /* a DualSense standing in for the hands is the gamepad already */
        sense |= c[side].connected && c[side].source != 2 && c[side].source != 0;
        stand_in |= c[side].connected && c[side].source == 2;
    }
    pthread_mutex_lock(&as_pad_lock);
    const bool read = __atomic_load_n(&G.read, __ATOMIC_RELAXED), unread = !read && now - G.start_us > AS_PAD_UNREAD_US;
    G.on = sense && (way == 1 || (way == 0 && (G.flat || unread)));
    G.why = G.on ? PAIR_IS : way == 2 ? PAIR_SETTING_OFF : !sense ? (stand_in ? PAIR_DUALSENSE : PAIR_NONE)
          : read ? PAIR_HANDS_READ : PAIR_NOT_YET;
    G.us = now;
    if (p)
        G.p = *p;
    else
        memset(&G.p, 0, sizeof G.p), spad_rest(&G.s);
    if (G.on && !G.said)
        G.said = true, XRLOG("buttons: the Sense controllers are the game's gamepad (%s)", way == 1 ? "the player's setting" : G.flat ? "REFramework has no motion controls for it" : "it reads no motion controllers");
    pthread_mutex_unlock(&as_pad_lock);
}

static uint8_t pad_axis(float v, int way)
{
    const int i = (int)(v * 127.0f * (float)way + 128.5f);
    return (uint8_t)(i < 0 ? 0 : i > 255 ? 255 : i);
}

/* a stick of the pad, or the Sense pair's where that one is pushed further */
static void add_stick(uint8_t *x, uint8_t *y, const float s[2])
{
    const float px = ((float)*x - 128.0f) / 127.0f, py = (128.0f - (float)*y) / 127.0f;
    if (s[0] * s[0] + s[1] * s[1] > px * px + py * py)
        *x = pad_axis(s[0], 1), *y = pad_axis(s[1], -1);
}

bool buttons_add_sense(ps5xr_pad *p, bool menu)
{
    const uint64_t now = psvr2_now_us();
    uint32_t held = 0;
    pthread_mutex_lock(&as_pad_lock);
    const bool on = G.on && now - G.us < AS_PAD_FRESH_US;
    G.host_us = now;
    if (on && !menu) {
        btn_pad b = G.p;
        held = spad_step(&G.s, b.held, b.stick, now);
        add_stick(&p->lx, &p->ly, b.stick[0]);
        add_stick(&p->rx, &p->ry, b.stick[1]);
        for (int side = 0; side < 2; side++) {
            uint8_t *const to = side ? &p->r2 : &p->l2;
            const float pull = b.pull[2 + side];
            const uint8_t v = (uint8_t)(pull <= 0 ? 0 : pull >= 1 ? 255 : pull * 255.0f + 0.5f);
            if (v > *to)
                *to = v;
            held = v > 25 ? held | btn_defs[BTN_L2 + side].bit : held & ~btn_defs[BTN_L2 + side].bit;
        }
    } else {
        spad_rest(&G.s);
    }
    const uint32_t came = held & ~G.given, gone = G.given & ~held;
    G.given = held;
    pthread_mutex_unlock(&as_pad_lock);
    p->connected = on;
    p->pressed |= came & ~p->held;
    p->released = (p->released & ~held) | (gone & ~p->held);
    p->held |= held;
    return on || gone;
}

/* libScePad's bits by name: "cross+r2", or "nothing" */
static const char *pad_names(uint32_t bits, char *out, size_t n)
{
    size_t used = 0;
    out[0] = 0;
    for (int i = 0; i < BTN_N && used + 1 < n; i++)
        if (bits & btn_defs[i].bit) {
            const int k = snprintf(out + used, n - used, "%s%s", used ? "+" : "", btn_defs[i].name);
            used = k < 0 ? used : used + (size_t)k >= n ? n - 1 : used + (size_t)k;
        }
    return used ? out : "nothing";
}

static uint8_t pad_far(uint8_t x, uint8_t y)
{
    const int dx = x > 128 ? x - 128 : 128 - x, dy = y > 128 ? y - 128 : 128 - y, m = dx > dy ? dx : dy;
    return (uint8_t)(m > 127 ? 127 : m);
}

static void pad_keep_most(uint8_t far[2], uint8_t trig[2], const ps5xr_pad *p)
{
    const uint8_t l = pad_far(p->lx, p->ly), r = pad_far(p->rx, p->ry);
    far[0] = l > far[0] ? l : far[0], far[1] = r > far[1] ? r : far[1];
    trig[0] = p->l2 > trig[0] ? p->l2 : trig[0], trig[1] = p->r2 > trig[1] ? p->r2 : trig[1];
}

void buttons_tell_pad(const ps5xr_pad *in, const ps5xr_pad *out, bool menu)
{
    const uint64_t now = psvr2_now_us();
    pthread_mutex_lock(&as_pad_lock);
    if (!T.from_us)
        T.from_us = now;
    T.samples++;
    T.menu += menu;
    T.raw |= in->held;
    T.got |= out->neutral ? 0 : out->held;
    T.kept |= in->held & ~(out->neutral ? 0 : out->held);
    T.sense |= G.given;
    T.why = G.on && now - G.us < AS_PAD_FRESH_US ? PAIR_IS : G.why == PAIR_IS ? PAIR_NOT_READ : G.why;
    pad_keep_most(T.far[0], T.trig[0], in);
    if (!out->neutral)
        pad_keep_most(T.far[1], T.trig[1], out);
    const bool due = now - T.from_us >= PAD_TELL_US;
    const bool moved = T.raw || T.got || T.sense || T.far[0][0] > 16 || T.far[0][1] > 16 || T.trig[0][0] > 25 ||
                       T.trig[0][1] > 25 || T.far[1][0] > 16 || T.far[1][1] > 16;
    if (due && (moved || !T.lines) && T.lines < PAD_TELL_LINES) {
        char raw[160], got[160], kept[160], sense[160], pair[200];
        if (T.why == PAIR_IS)
            snprintf(pair, sizeof pair, "is the gamepad (%s)%s%s", G.flat ? "a game that knows only a gamepad" : "the setting or a game that reads none",
                     T.sense ? ", added " : ", nothing pressed on it", T.sense ? pad_names(T.sense, sense, sizeof sense) : "");
        else
            snprintf(pair, sizeof pair, "%s", k_pair_why[T.why]);
        T.lines++;
        XRLOG("pad: the game's gamepad in %.0f s: %u samples of the DualSense%s; it held %s, sticks up to %.2f and %.2f, "
              "L2 %u R2 %u; the game got %s, sticks up to %.2f and %.2f, L2 %u R2 %u%s%s; the Sense pair %s",
              (double)(now - T.from_us) / 1e6, T.samples, T.menu ? (T.menu == T.samples ? ", all with the headset menu open" : ", some with the headset menu open") : "",
              pad_names(T.raw, raw, sizeof raw), (double)T.far[0][0] / 127.0, (double)T.far[0][1] / 127.0, T.trig[0][0], T.trig[0][1],
              pad_names(T.got, got, sizeof got), (double)T.far[1][0] / 127.0, (double)T.far[1][1] / 127.0, T.trig[1][0], T.trig[1][1],
              T.kept ? "; of the DualSense's it didn't get " : "", T.kept ? pad_names(T.kept, kept, sizeof kept) : "", pair);
    }
    if (due) {
        const unsigned lines = T.lines;
        memset(&T, 0, sizeof T);
        T.lines = lines, T.from_us = now;
    }
    pthread_mutex_unlock(&as_pad_lock);
}

int buttons_side(int side) { return btn_side(set_values(), side); }
bool buttons_crouched(void) { return set_value(VRSET_CROUCH) != 0 && (B.sense.crouched || B.pad.crouched); }

void buttons_controller(int side, uint64_t time_us, psvr2_controller *c)
{
    const int from = buttons_side(side);
    psvr2_controller own;
    psvr2_get_controller(from, time_us, c);
    if (from == side || c->source != 2)
        return;
    psvr2_get_controller(side, time_us, &own);
    if (own.source == 2) /* both are the DualSense's stand-ins: they stay where they are */
        *c = own;
}

void buttons_controllers(psvr2_controller c[2], bool menu)
{
    const btn_map *const m = set_buttons();
    const float *const v = set_values();
    btn_pad p = {0}, touch = {0};
    for (unsigned i = 0; i < MAP_N; i++) {
        const psvr2_controller *const h = &c[k_map[i].side];
        if (h->connected && h->buttons & k_map[i].btn)
            p.held |= btn_defs[k_map[i].id].bit;
        if (h->connected && h->touches & k_map[i].btn)
            touch.held |= btn_defs[k_map[i].id].bit;
        if (!h->connected)
            btn_gone(&B.sense, BTN_BIT(k_map[i].id));
    }
    for (int side = 0; side < 2; side++)
        if (c[side].connected) {
            p.pull[side] = c[side].grip, p.pull[2 + side] = c[side].trigger;
            p.stick[side][0] = c[side].stick[0], p.stick[side][1] = c[side].stick[1];
        }
    if (menu || !btn_wanted(m, v)) {
        btn_pad none = {0};
        if (menu)
            btn_rest(&B.sense);
        else
            btn_step(&B.sense, m, v, BTN_SENSE, &none);
        keep_pad(c, menu ? NULL : &p);
        return;
    }
    btn_step(&B.sense, m, v, BTN_SENSE, &p);
    keep_pad(c, &p);
    uint32_t touched = 0;
    for (unsigned i = 0; i < MAP_N; i++) /* a finger resting on a button rests on what it does */
        if (touch.held & btn_defs[k_map[i].id].bit) {
            const int to = btn_does(m, v, BTN_SENSE, k_map[i].id, 0);
            touched |= to < BTN_N ? btn_defs[to].bit : 0;
        }
    if (v[VRSET_HANDS] != 0 && !(c[0].source == 2 && c[1].source == 2)) {
        const psvr2_controller left = c[0];
        c[0] = c[1], c[1] = left;
    }
    const float x = (float)((p.held & btn_defs[BTN_RIGHT].bit) != 0) - (float)((p.held & btn_defs[BTN_LEFT].bit) != 0);
    const float y = (float)((p.held & btn_defs[BTN_UP].bit) != 0) - (float)((p.held & btn_defs[BTN_DOWN].bit) != 0);
    if (x != 0 || y != 0)
        p.stick[0][0] = x, p.stick[0][1] = y;
    for (int side = 0; side < 2; side++) {
        psvr2_controller *const h = &c[side];
        h->buttons = h->touches = 0;
        h->grip = p.pull[side], h->trigger = p.pull[2 + side];
        h->stick[0] = p.stick[side][0], h->stick[1] = p.stick[side][1];
    }
    for (unsigned i = 0; i < MAP_N; i++) {
        const uint32_t bit = btn_defs[k_map[i].id].bit;
        c[k_map[i].side].buttons |= p.held & bit ? k_map[i].btn : 0;
        c[k_map[i].side].touches |= touched & bit ? k_map[i].btn : 0;
    }
}

static uint8_t axis(float was, float now, uint8_t raw, int way)
{
    const int i = (int)(now * 127.0f * (float)way + 128.5f);
    return was == now ? raw : (uint8_t)(i < 0 ? 0 : i > 255 ? 255 : i);
}

bool buttons_pad(ps5xr_pad *p, bool menu)
{
    const btn_map *const m = set_buttons();
    const float *const v = set_values();
    const bool on = btn_wanted(m, v) != 0;
    const uint32_t raw = p->held;
    btn_pad b = {.held = raw};
    if (!on && !B.pad_on) {
        btn_step(&B.pad, m, v, BTN_PAD, &b);
        return false;
    }
    if (!B.pad_on)
        B.pad_given = (raw | p->released) & ~p->pressed; /* the game saw the pad itself until now */
    B.pad_on = on;
    if (menu) { /* it has the pad: what the game saw held, or staying on, is let go */
        btn_rest(&B.pad);
        p->pressed = raw & ~B.pad_given, p->released = B.pad_given & ~raw;
        B.pad_given = raw;
        return true;
    }
    b.pull[0] = (raw & btn_defs[BTN_L1].bit) != 0, b.pull[1] = (raw & btn_defs[BTN_R1].bit) != 0;
    b.pull[2] = (float)p->l2 / 255.0f, b.pull[3] = (float)p->r2 / 255.0f;
    b.stick[0][0] = ((float)p->lx - 128.0f) / 127.0f, b.stick[0][1] = (128.0f - (float)p->ly) / 127.0f;
    b.stick[1][0] = ((float)p->rx - 128.0f) / 127.0f, b.stick[1][1] = (128.0f - (float)p->ry) / 127.0f;
    const btn_pad was = b;
    btn_step(&B.pad, m, v, BTN_PAD, &b);
    p->held = b.held;
    p->pressed = b.held & ~B.pad_given, p->released = B.pad_given & ~b.held;
    B.pad_given = b.held;
    p->l2 = (uint8_t)(b.pull[2] * 255.0f + 0.5f), p->r2 = (uint8_t)(b.pull[3] * 255.0f + 0.5f);
    p->lx = axis(was.stick[0][0], b.stick[0][0], p->lx, 1), p->ly = axis(was.stick[0][1], b.stick[0][1], p->ly, -1);
    p->rx = axis(was.stick[1][0], b.stick[1][0], p->rx, 1), p->ry = axis(was.stick[1][1], b.stick[1][1], p->ry, -1);
    return true;
}
