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

/* The Sense pair on its way into the game's gamepad: read on the game's thread, given on the host's. */
static pthread_mutex_t as_pad_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    bool flat;          /* a game known to take only a gamepad */
    bool read;          /* the game reads the hands itself */
    bool on, said;
    uint64_t start_us, us, host_us; /* this output's start; the hands last read; the host's gamepad last came by */
    btn_pad p;
    spad s;
    uint32_t given;     /* the buttons of the pair the game saw held */
} G;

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
    pthread_mutex_unlock(&as_pad_lock);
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
    bool sense = false;
    for (int side = 0; side < 2; side++) /* a DualSense standing in for the hands is the gamepad already */
        sense |= c[side].connected && c[side].source != 2 && c[side].source != 0;
    pthread_mutex_lock(&as_pad_lock);
    const bool unread = !__atomic_load_n(&G.read, __ATOMIC_RELAXED) && now - G.start_us > AS_PAD_UNREAD_US;
    G.on = sense && (way == 1 || (way == 0 && (G.flat || unread)));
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
