/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * buttons.h: what each button does in a game, one rule for both tracks (PS5XR: pc/ps5xr/runtime/src/xr_buttons.c,
 * TGOVR's agent: ps4/agent/buttons.c). The Sense pair and the DualSense go through it after the menu in the headset and
 * before comfort.h, so the menu's shortcut always works and a moved stick turns the player as the game's own would.
 *
 *  - The player's map, a game's buttons.txt: any button as any other or as none, a second set of buttons while one is
 *    held, the left stick as the D-pad then, and buttons that stay on until they are pressed again.
 *  - Settings (core/vrset.h): hands swapped, grips and L2 that stay on, dead zone and curve of the sticks, crouching
 *    with a stick's click.
 *  - A PS4 game's Moves are two controllers with the same buttons, so TGOVR steps each Sense controller by itself and a
 *    button stays in the hand that pressed it; PS5XR steps the pair, and L1 made into R1 is the right hand's grip.
 *  - Order: the buttons under the player's fingers, the map, then the swapped hands. A map says what a button does in
 *    the game, whichever hand holds the controller.
 *  - With no map and every setting as it comes nothing is touched at all.
 * A button keeps the set it was pressed with until it is let go. After the menu or a lost controller nothing stays on.
 *
 * buttons.txt, a line each; anything it doesn't know is left out:
 *     cross = circle        l3 = off        l1 = l1 stays
 *     shift = l3            shift+cross = options        shift+stick = dpad
 * Freestanding C11 without libm (the PS4 agent has neither); tests/core/test_buttons.c, the app's data/buttons.js. */
#ifndef GV_BUTTONS_H
#define GV_BUTTONS_H

#include <stddef.h>
#include <stdint.h>
#include "vrset.h"

/*      id, its name in buttons.txt, its name in the menu, libScePad's bit, the other hand's */
#define BTN_TABLE(X) \
    X(CROSS, "cross", "Cross", 0x4000, SQUARE) X(CIRCLE, "circle", "Circle", 0x2000, TRIANGLE) \
    X(SQUARE, "square", "Square", 0x8000, CROSS) X(TRIANGLE, "triangle", "Triangle", 0x1000, CIRCLE) \
    X(L1, "l1", "L1", 0x400, R1) X(R1, "r1", "R1", 0x800, L1) X(L2, "l2", "L2", 0x100, R2) X(R2, "r2", "R2", 0x200, L2) \
    X(L3, "l3", "L3", 0x2, R3) X(R3, "r3", "R3", 0x4, L3) \
    X(UP, "up", "Up", 0x10, UP) X(DOWN, "down", "Down", 0x40, DOWN) X(LEFT, "left", "Left", 0x80, LEFT) X(RIGHT, "right", "Right", 0x20, RIGHT) \
    X(OPTIONS, "options", "Options", 0x8, CREATE) X(CREATE, "create", "Create", 0x1, OPTIONS) X(TOUCH, "touchpad", "Touchpad", 0x100000, TOUCH)

#define BTN_X(id, name, label, bit, other) BTN_##id,
enum { BTN_TABLE(BTN_X) BTN_N, BTN_OFF = BTN_N, BTN_SAME = 255 };
#undef BTN_X

typedef struct {
    const char *name, *label;
    uint32_t bit;
    uint8_t other;
} btn_def;
#define BTN_X(id, name, label, bit, other) {name, label, bit, BTN_##other},
static const btn_def btn_defs[BTN_N] = {BTN_TABLE(BTN_X)};
#undef BTN_X

#define BTN_BIT(i) (1u << (i)) /* in masks by our own numbers, not libScePad's */
enum { BTN_SENSE, BTN_PAD };   /* the Sense pair as one, or the DualSense */
enum { BTN_PULL_N = 4 };       /* L1 R1 L2 R2 in btn_pad.pull, BTN_L1 first */

/* a game's buttons.txt; also from TGOVR's payload to its agent, so no pointers */
typedef struct {
    uint8_t to[2][BTN_N]; /* the target of each button, plain and while `shift` is held; BTN_OFF: none */
    uint8_t shift;        /* BTN_OFF: there is no second set */
    uint8_t dpad;         /* the left stick is the D-pad while it is held */
    uint8_t any;          /* something in it isn't as it comes */
    uint32_t stays;       /* BTN_BIT: on with one press, off with the next */
} btn_map;

/* the map in the PS4 agent as its payload writes it: the map, then a new serial; 0 = none came yet */
typedef struct {
    uint32_t serial;
    btn_map map;
} btn_live;

typedef struct {
    uint32_t held;              /* libScePad's bits */
    float pull[BTN_PULL_N];     /* 0..1; a button that is only on or off: 0 or 1 */
    float stick[2][2];          /* left, right: x right, y up, -1..1 */
} btn_pad;

typedef struct {
    volatile int busy;          /* two threads of a game read one controller each */
    uint32_t down, on, second;  /* BTN_BIT: pressed at the last look; staying on; pressed with the second set */
    uint32_t analog;            /* pulls that have ever moved */
    int resting;                /* after btn_rest: what is down now was never pressed for the game */
    int crouch_by;              /* the button that does it */
    volatile int crouched;
} btn_state;

/* -- the map --------------------------------------------------------------------------------------------------- */
static inline void btn_plain(btn_map *m)
{
    for (int i = 0; i < BTN_N; i++)
        m->to[0][i] = m->to[1][i] = (uint8_t)i;
    m->shift = BTN_OFF, m->dpad = 0, m->any = 0, m->stays = 0;
}

static inline int btn_word(const char **s, const char *end, const char *word)
{
    const char *p = *s;
    for (; *word; word++, p++)
        if (p >= end || (*p >= 'A' && *p <= 'Z' ? *p + 32 : *p) != *word)
            return 0;
    if (p < end && ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9')))
        return 0;
    *s = p;
    return 1;
}
static inline void btn_blank(const char **s, const char *end)
{
    while (*s < end && (**s == ' ' || **s == '\t' || **s == '\r'))
        (*s)++;
}
static inline int btn_name(const char **s, const char *end)
{
    for (int i = 0; i < BTN_N; i++)
        if (btn_word(s, end, btn_defs[i].name))
            return i;
    return -1;
}

static inline void btn_parse(btn_map *m, const char *text, size_t n)
{
    const char *s = text, *const all = text + n;
    btn_plain(m);
    for (int i = 0; i < BTN_N; i++)
        m->to[1][i] = BTN_SAME;
    for (const char *end; s < all; s = end + 1) {
        for (end = s; end < all && *end != '\n'; end++)
            ;
        btn_blank(&s, end);
        int set = 0, from = -1, stick = 0;
        if (btn_word(&s, end, "shift")) {
            btn_blank(&s, end);
            if (s < end && *s == '+') {
                set = 1, s++;
                btn_blank(&s, end);
                stick = btn_word(&s, end, "stick");
                from = stick ? -1 : btn_name(&s, end);
                if (!stick && from < 0)
                    continue;
            } else {
                set = 2;
            }
        } else if ((from = btn_name(&s, end)) < 0) {
            continue;
        }
        btn_blank(&s, end);
        if (s >= end || *s++ != '=')
            continue;
        btn_blank(&s, end);
        const int dpad = stick && btn_word(&s, end, "dpad");
        const int to = dpad ? BTN_UP : btn_word(&s, end, "off") ? BTN_OFF : btn_name(&s, end);
        if (to < 0)
            continue;
        btn_blank(&s, end);
        const int stays = btn_word(&s, end, "stays");
        btn_blank(&s, end);
        if (s < end && *s != '#' && *s != ';')
            continue; /* more on the line than it can say: none of it */
        if (stick) {
            m->dpad = (uint8_t)dpad;
        } else if (set == 2) {
            m->shift = (uint8_t)to;
        } else {
            m->to[set][from] = (uint8_t)to;
            if (!set && stays)
                m->stays |= BTN_BIT(from);
        }
    }
    for (int i = 0; i < BTN_N; i++) {
        if (m->to[1][i] == BTN_SAME || m->shift == BTN_OFF)
            m->to[1][i] = m->to[0][i];
        m->any |= m->to[0][i] != i || m->to[1][i] != i;
    }
    if (m->shift == BTN_OFF)
        m->dpad = 0;
    else
        m->stays &= ~BTN_BIT(m->shift);
    m->any |= m->stays != 0 || m->shift != BTN_OFF;
}

/* -- the settings ---------------------------------------------------------------------------------------------- */
enum { BTN_HANDS_SWAPPED = 1, BTN_HANDS_STICKS_STAY = 2 }; /* core/vrset.h `hands` */
enum { BTN_CROUCH_L3 = 1, BTN_CROUCH_R3 = 2 };             /* `crouch` */

/* the button that crouches, or BTN_OFF */
static inline int btn_crouch(const float v[VRSET_N])
{
    return v[VRSET_CROUCH] >= BTN_CROUCH_R3 ? BTN_R3 : v[VRSET_CROUCH] >= BTN_CROUCH_L3 ? BTN_L3 : BTN_OFF;
}
static inline uint32_t btn_stays(const btn_map *m, const float v[VRSET_N], int kind)
{
    return m->stays | (v[VRSET_GRIPSTAY] != 0 && kind == BTN_SENSE ? BTN_BIT(BTN_L1) | BTN_BIT(BTN_R1) : 0) |
           (v[VRSET_AIMSTAY] != 0 ? BTN_BIT(BTN_L2) : 0);
}
static inline int btn_wanted(const btn_map *m, const float v[VRSET_N])
{
    return m->any || v[VRSET_HANDS] != 0 || v[VRSET_GRIPSTAY] != 0 || v[VRSET_AIMSTAY] != 0 || v[VRSET_CROUCH] != 0 ||
           v[VRSET_DEADZONE] != 0 || v[VRSET_CURVE] != 0;
}

/* The controller the game's `side` (0 left, 1 right) is: for its pose, and for a rumble on its way back. */
static inline int btn_side(const float v[VRSET_N], int side) { return (side & 1) ^ (v[VRSET_HANDS] != 0); }

/* Where a target ends up once the hands are swapped. A DualSense has both hands' buttons in their place already: only
 * its sticks and shoulders change over. */
static inline int btn_swapped(const float v[VRSET_N], int kind, int to)
{
    if (v[VRSET_HANDS] == 0 || to >= BTN_N || (v[VRSET_HANDS] >= BTN_HANDS_STICKS_STAY && (to == BTN_L3 || to == BTN_R3)))
        return to;
    return kind == BTN_PAD && (to < BTN_L1 || to > BTN_R3) ? to : btn_defs[to].other;
}
static inline int btn_sticks_swapped(const float v[VRSET_N])
{
    return v[VRSET_HANDS] != 0 && v[VRSET_HANDS] < BTN_HANDS_STICKS_STAY;
}

/* how many buttons of the map aren't as they come (the app's buttonsChanged) */
static inline int btn_changed(const btn_map *m)
{
    int n = 0;
    for (int i = 0; i < BTN_N; i++)
        n += i == m->shift || m->to[0][i] != i || m->to[1][i] != m->to[0][i] || (m->stays & BTN_BIT(i)) != 0;
    return n;
}

/* What pressing button `from` is in the game at last (the guide in the menu): a target, or BTN_OFF. */
static inline int btn_does(const btn_map *m, const float v[VRSET_N], int kind, int from, int second)
{
    if (from == m->shift || from == btn_crouch(v))
        return BTN_OFF;
    return btn_swapped(v, kind, m->to[second & 1][from]);
}

/* -- a controller on its way to the game ----------------------------------------------------------------------- */
/* Nothing stays on; what is held now counts as let go (the menu had the controllers, or one was lost). */
static inline void btn_rest(btn_state *s)
{
    s->on = s->second = 0, s->resting = 1;
}
/* The same for the buttons of a controller that is gone (BTN_BIT), the others stay as they are. */
static inline void btn_gone(btn_state *s, uint32_t buttons) { s->on &= ~buttons, s->second &= ~buttons, s->down &= ~buttons; }

static inline float btn_curve(float m, float dead, float curve) /* the push 0..1 as the game gets it */
{
    if (m <= dead)
        return 0;
    m = (m - dead) / (1 - dead);
    m = m > 1 ? 1 : m;
    return m + curve * (m * m * m - m);
}

static inline void btn_stick(float st[2], float dead, float curve)
{
    const float d2 = st[0] * st[0] + st[1] * st[1];
    if (d2 < 1e-8f)
        return;
    union { float f; uint32_t i; } u = {d2}; /* 1 / sqrt, as vrmenu.h vrm_rsqrt */
    u.i = 0x5f3759df - (u.i >> 1);
    for (int i = 0; i < 4; i++)
        u.f *= 1.5f - 0.5f * d2 * u.f * u.f;
    const float k = btn_curve(d2 * u.f, dead, curve) * u.f;
    st[0] *= k, st[1] *= k;
}

/* One look at a controller. p: as the player holds it; after it: as the game gets it. 0: nothing was changed. Looks at
 * the same state in between change nothing, so a game may read as often as it likes. */
static inline int btn_step(btn_state *s, const btn_map *m, const float v[VRSET_N], int kind, btn_pad *p)
{
    if (!btn_wanted(m, v)) {
        s->down = s->on = s->second = 0, s->resting = s->crouched = 0;
        return 0;
    }
    while (__atomic_exchange_n(&s->busy, 1, __ATOMIC_ACQUIRE))
        ;
    uint32_t down = 0;
    for (int i = 0; i < BTN_N; i++) {
        const int held = (p->held & btn_defs[i].bit) != 0, k = i - BTN_L1;
        if (k < 0 || k >= BTN_PULL_N) {
            down |= held ? BTN_BIT(i) : 0;
            continue;
        }
        /* the system's own bit comes with a light pull; the pull itself decides once it has ever moved */
        if (p->pull[k] > 0.02f && p->pull[k] < 0.98f)
            s->analog |= BTN_BIT(i);
        const int far = p->pull[k] > (s->down & BTN_BIT(i) ? 0.35f : 0.55f);
        down |= (s->analog & BTN_BIT(i) ? far : held || far) ? BTN_BIT(i) : 0;
    }
    if (s->resting)
        s->down = down, s->resting = 0;
    const uint32_t pressed = down & ~s->down;
    const int crouch = btn_crouch(v), shift = m->shift < BTN_N && (down & BTN_BIT(m->shift));
    uint32_t mine = (m->shift < BTN_N ? BTN_BIT(m->shift) : 0) | (crouch < BTN_N ? BTN_BIT(crouch) : 0);
    if (crouch != s->crouch_by)
        s->crouched = 0, s->crouch_by = crouch; /* another button now: standing again */
    if (crouch < BTN_N && pressed & BTN_BIT(crouch))
        s->crouched = !s->crouched;
    const uint32_t stays = btn_stays(m, v, kind) & ~mine;
    s->second = (s->second & (down | s->on) & ~pressed) | (shift ? pressed : 0);
    s->on = (s->on & stays) ^ (pressed & stays);
    s->down = down;

    btn_pad o = {.held = p->held};
    for (int i = 0; i < BTN_N; i++)
        o.held &= ~btn_defs[i].bit; /* bits it doesn't know go through */
    const uint32_t rest = o.held;
    for (int i = 0; i < BTN_N; i++) {
        if (mine & BTN_BIT(i))
            continue;
        const int to = m->to[s->second & BTN_BIT(i) ? 1 : 0][i], k = i - BTN_L1, t = to - BTN_L1;
        const int pulls = k >= 0 && k < BTN_PULL_N, keeps = (stays & BTN_BIT(i)) != 0;
        if (to >= BTN_N)
            continue;
        const int on = ((keeps ? s->on : down) & BTN_BIT(i)) != 0;
        const float pull = keeps ? (float)on : pulls ? p->pull[k] : (float)on;
        if (to == i && !keeps)
            o.held |= p->held & btn_defs[i].bit;
        else if (on)
            o.held |= btn_defs[to].bit;
        if (t >= 0 && t < BTN_PULL_N && pull > o.pull[t])
            o.pull[t] = pull;
    }
    for (int i = 0; i < 4; i++)
        o.stick[i >> 1][i & 1] = p->stick[i >> 1][i & 1];
    if (shift && m->dpad) {
        const float x = o.stick[0][0], y = o.stick[0][1];
        o.held |= (x > 0.5f ? btn_defs[BTN_RIGHT].bit : x < -0.5f ? btn_defs[BTN_LEFT].bit : 0) |
                  (y > 0.5f ? btn_defs[BTN_UP].bit : y < -0.5f ? btn_defs[BTN_DOWN].bit : 0);
        o.stick[0][0] = o.stick[0][1] = 0;
    }
    if (v[VRSET_HANDS] != 0) {
        const btn_pad was = o;
        o.held = rest;
        for (int i = 0; i < BTN_N; i++) {
            const int to = btn_swapped(v, kind, i);
            if (was.held & btn_defs[i].bit)
                o.held |= btn_defs[to].bit;
            if (i >= BTN_L1 && i < BTN_L1 + BTN_PULL_N)
                o.pull[to - BTN_L1] = was.pull[i - BTN_L1];
        }
        for (int i = 0; i < 4 && btn_sticks_swapped(v); i++)
            o.stick[i >> 1][i & 1] = was.stick[!(i >> 1)][i & 1];
    }
    if (v[VRSET_DEADZONE] != 0 || v[VRSET_CURVE] != 0)
        for (int i = 0; i < 2; i++)
            btn_stick(o.stick[i], v[VRSET_DEADZONE], v[VRSET_CURVE]);
    *p = o;
    __atomic_store_n(&s->busy, 0, __ATOMIC_RELEASE);
    return 1;
}

#endif
