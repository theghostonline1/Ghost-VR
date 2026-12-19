/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * comfort.h: turning without turning round, blinders, a higher view and looking further than the neck goes, one rule
 * for both tracks (PS5XR: pc/ps5xr/runtime/src/xr_comfort.c, TGOVR's agent: ps4/agent/comfort.c and the seat in vr.c).
 *
 *  - Turning: the right stick's sideways push turns the player where they stand, in steps or smoothly, and a pull down
 *    turns them round. Games see it as the head turning: the place they count poses from moves about the head. While
 *    it is on, that part of the stick is the player's and the game doesn't get it.
 *  - Blinders: the edges of the view go dark while a stick moves or turns the player, and come back when it rests.
 *  - Crouching with a button (buttons.h) lowers the view and the hands with it, as bending the knees does.
 *  - Look further: the head's turn away from straight ahead counts for more, for flying and driving.
 * All of it is off until the player chooses it (core/vrset.h, the menu's page Comfort).
 * Freestanding C11 without libm (the PS4 agent has neither); tests/core/test_comfort.c. */
#ifndef GV_COMFORT_H
#define GV_COMFORT_H

#include <stdint.h>
#include "vrset.h"

enum { CMF_SENSE, CMF_PAD, CMF_KINDS };
#define CMF_FRESH_US 200000u /* a stick not read for this long is at rest */
#define CMF_STEP_AT 0.7f     /* a step at this push, the next one after the stick came back inside CMF_STEP_OFF */
#define CMF_STEP_OFF 0.35f
#define CMF_DEAD 0.2f        /* smooth turning starts here */
#define CMF_MOVES 0.25f      /* a stick this far over moves the player: blinders */
#define CMF_HOLD_US 250000u  /* blinders stay this long after a step */

typedef struct {
    struct {
        volatile float l[2], r[2]; /* as the player holds them: x right, y up, -1..1 */
        volatile uint64_t l_us, r_us;
    } in[CMF_KINDS];
    uint64_t turn_us, blind_us, turned_us;
    int side_armed, down_armed; /* the stick was at rest since the last step */
    float blind;                /* 0 open .. 1 as narrow as the setting says */
    uint64_t low_us;
    float low;                  /* metres the view is lower, crouched with a button (buttons.h) */
} comfort;

static inline float cmf_abs(float x) { return x < 0 ? -x : x; }
static inline float cmf_clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* sine and cosine of an angle in degrees within a turn either way, to a float's last bits or so */
static inline void cmf_sincos(float deg, float *s, float *c)
{
    const float x = deg * (3.14159265f / 180.0f / 8.0f), x2 = x * x; /* an eighth of it: under 0.79 */
    float sn = x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72))));
    float cs = 1 - x2 / 2 * (1 - x2 / 12 * (1 - x2 / 30 * (1 - x2 / 56 * (1 - x2 / 90))));
    for (int i = 0; i < 3; i++) {
        const float two = 2 * sn * cs;
        cs = 1 - 2 * sn * sn, sn = two;
    }
    *s = sn, *c = cs;
}

static inline float cmf_tan(float deg)
{
    float s, c;
    cmf_sincos(deg, &s, &c);
    return s / c;
}

/* the angle of (x, y), degrees -180..180, to 0.001 */
static inline float cmf_atan2(float y, float x)
{
    const float ax = cmf_abs(x), ay = cmf_abs(y);
    if (ax + ay < 1e-12f)
        return 0;
    const float t = ax > ay ? ay / ax : ax / ay, t2 = t * t;
    float a = t * (0.99997726f + t2 * (-0.33262347f + t2 * (0.19354346f + t2 * (-0.11643287f + t2 * (0.05265332f - t2 * 0.01172120f)))));
    a *= 180.0f / 3.14159265f;
    if (ay > ax)
        a = 90 - a;
    if (x < 0)
        a = 180 - a;
    return y < 0 ? -a : a;
}

static inline float cmf_wrap(float deg) { return deg > 180 ? deg - 360 : deg < -180 ? deg + 360 : deg; }

/* how far q is turned about up, degrees, to the left positive (its twist about +Y: steady also looking down) */
static inline float cmf_yaw(const float q[4]) { return cmf_wrap(2 * cmf_atan2(q[1], q[3])); }

/* The place poses are counted from (pos, q: yaw only), so that whoever stands at `at` has turned by deg, to the left
 * positive, on the spot. */
static inline void cmf_turn_about(float pos[3], float q[4], const float at[3], float deg)
{
    float s, c, hs, hc;
    cmf_sincos(-deg, &s, &c);
    cmf_sincos(-deg * 0.5f, &hs, &hc);
    const float dx = pos[0] - at[0], dz = pos[2] - at[2], y = q[1], w = q[3];
    pos[0] = at[0] + dx * c + dz * s;
    pos[2] = at[2] - dx * s + dz * c;
    float ny = hs * w + hc * y, nw = hc * w - hs * y;
    const float fix = 1.5f - 0.5f * (ny * ny + nw * nw); /* stays a unit quaternion however often it turns */
    q[0] = q[2] = 0, q[1] = ny * fix, q[3] = nw * fix;
}

/* -- the sticks ------------------------------------------------------------------------------------------------ */
static inline void cmf_left(comfort *c, int kind, const float l[2], uint64_t now)
{
    c->in[kind].l[0] = l[0], c->in[kind].l[1] = l[1];
    __atomic_store_n(&c->in[kind].l_us, now, __ATOMIC_RELEASE);
}

/* The right stick on its way to the game. 1 = some of it is the player's own: r is what the game gets. */
static inline int cmf_right(comfort *c, const float v[VRSET_N], int kind, float r[2], uint64_t now)
{
    int mine = 0;
    c->in[kind].r[0] = r[0], c->in[kind].r[1] = r[1];
    __atomic_store_n(&c->in[kind].r_us, now, __ATOMIC_RELEASE);
    if (v[VRSET_TURN] != 0 && r[0] != 0)
        r[0] = 0, mine = 1;
    if (v[VRSET_TURNBACK] != 0 && r[1] < 0)
        r[1] = 0, mine = 1;
    return mine;
}

/* the stick pushed furthest, of the controllers being read */
static inline void cmf_stick(const comfort *c, int right, uint64_t now, float out[2])
{
    float far = 0;
    out[0] = out[1] = 0;
    for (int k = 0; k < CMF_KINDS; k++) {
        const uint64_t at = __atomic_load_n(right ? &c->in[k].r_us : &c->in[k].l_us, __ATOMIC_ACQUIRE);
        const float x = right ? c->in[k].r[0] : c->in[k].l[0], y = right ? c->in[k].r[1] : c->in[k].l[1], d = x * x + y * y;
        if (at && now < at + CMF_FRESH_US && d > far)
            far = d, out[0] = x, out[1] = y;
    }
}

static inline int cmf_wants_turn(const float v[VRSET_N]) { return v[VRSET_TURN] != 0 || v[VRSET_TURNBACK] != 0; }

/* Once a frame: how far the player turns now, degrees, to the left positive. */
static inline float cmf_turn(comfort *c, const float v[VRSET_N], uint64_t now)
{
    const float dt = !c->turn_us || now <= c->turn_us ? 0 : cmf_clamp((float)(now - c->turn_us) * 1e-6f, 0, 0.05f);
    c->turn_us = now;
    if (!cmf_wants_turn(v)) {
        c->side_armed = c->down_armed = 0;
        return 0;
    }
    float r[2], deg = 0;
    cmf_stick(c, 1, now, r);
    const float ax = cmf_abs(r[0]), ay = cmf_abs(r[1]), way = r[0] > 0 ? -1.0f : 1.0f;
    if (v[VRSET_TURN] == 1) {
        if (ax < CMF_STEP_OFF)
            c->side_armed = 1;
        else if (c->side_armed && ax > CMF_STEP_AT && ax > ay)
            c->side_armed = 0, deg = way * v[VRSET_TURNSTEP];
    } else {
        c->side_armed = 0;
        /* sideways, and not the small drift of a push ahead (aiming a teleport) */
        if (v[VRSET_TURN] != 0 && ax > CMF_DEAD && ax > 0.5f * ay) {
            const float a = cmf_clamp((ax - CMF_DEAD) / (0.95f - CMF_DEAD), 0, 1);
            deg = way * v[VRSET_TURNSPEED] * a * (0.4f + 0.6f * a) * dt;
        }
    }
    if (v[VRSET_TURNBACK] != 0) {
        if (r[1] > -CMF_STEP_OFF)
            c->down_armed = 1;
        else if (c->down_armed && r[1] < -0.8f && ax < 0.4f)
            c->down_armed = 0, deg += 180;
    } else {
        c->down_armed = 0;
    }
    if (deg != 0)
        c->turned_us = now;
    return deg;
}

/* -- looking further -------------------------------------------------------------------------------------------- */
/* What the head's turn away from straight ahead (degrees, as cmf_yaw) is given on top, times k. Whole to 100 degrees,
 * then less again: at the back, where left becomes right, there is nothing to jump. */
static inline float cmf_neck(float k, float yaw)
{
    const float a = cmf_abs(yaw), t = a <= 100 ? a : (180 - a) * (100.0f / 80.0f);
    return k == 1 || t <= 0 ? 0 : (k - 1) * (yaw < 0 ? -t : t);
}

/* -- crouching ------------------------------------------------------------------------------------------------- */
#define CMF_CROUCH_M 0.55f /* a standing player's eyes come down by about this much */
#define CMF_CROUCH_S 0.25f

/* Once a frame: metres the view is lower now, down and up again in a quarter of a second. */
static inline float cmf_crouch(comfort *c, int down, uint64_t now)
{
    const float dt = !c->low_us || now <= c->low_us ? 0 : cmf_clamp((float)(now - c->low_us) * 1e-6f, 0, 0.05f);
    c->low_us = now;
    return c->low = cmf_clamp(c->low + (down ? 1 : -1) * dt * (CMF_CROUCH_M / CMF_CROUCH_S), 0, CMF_CROUCH_M);
}

/* -- blinders --------------------------------------------------------------------------------------------------- */
/* Once a frame: 0 open .. 1 closed, eased. */
static inline float cmf_blind(comfort *c, const float v[VRSET_N], uint64_t now)
{
    const float dt = !c->blind_us || now <= c->blind_us ? 0 : cmf_clamp((float)(now - c->blind_us) * 1e-6f, 0, 0.1f);
    c->blind_us = now;
    if (v[VRSET_BLINDERS] == 0)
        return c->blind = 0;
    float l[2], r[2];
    cmf_stick(c, 0, now, l), cmf_stick(c, 1, now, r);
    const int moves = l[0] * l[0] + l[1] * l[1] > CMF_MOVES * CMF_MOVES || cmf_abs(r[0]) > CMF_STEP_OFF ||
                      (c->turned_us && now < c->turned_us + CMF_HOLD_US);
    c->blind = cmf_clamp(c->blind + (moves ? dt / 0.15f : -dt / 0.35f), 0, 1);
    return c->blind;
}

/* The cone left open: out = the view tangent where the dark begins and what the distance past it is multiplied with to
 * get 0 (clear) .. 1 (black). 0, 0: no blinders. strength 0..1: 52 to 22 degrees each way round straight ahead. */
#define CMF_OPEN 64.0f /* degrees: past the corners of PS VR2's view */
#define CMF_RIM 11.0f
static inline void cmf_cone(float strength, float blind, float out[2])
{
    out[0] = out[1] = 0;
    if (strength <= 0 || blind <= 0)
        return;
    const float to = 52 - 30 * cmf_clamp(strength, 0, 1), e = blind * blind * (3 - 2 * blind), deg = CMF_OPEN + (to - CMF_OPEN) * e;
    out[0] = cmf_tan(deg);
    out[1] = 1 / (cmf_tan(deg + CMF_RIM) - out[0]);
}

#endif
