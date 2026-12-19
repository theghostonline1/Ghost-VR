/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * haptics.h: what the game's own rumble does besides shaking the controllers, one rule for both tracks (PS5XR:
 * pc/ps5xr/runtime/src/xr_feel.c, TGOVR's agent: ps4/agent/feel.c). They tell it every rumble the game asks for and
 * how far the triggers are pulled; it says what the headset's motor and the adaptive triggers do.
 *
 *  - Headset: shakes with a hard rumble of the pad, with both hands rumbling hard at once, and with any hard rumble
 *    while no Sense controller is there to feel it (the rule the Half-Life: Alyx and AstroBotVR2 mods came to). Never
 *    longer than HAP_HEAD_US in one go.
 *  - Triggers: a light resistance, a gun's click or a bow's draw, whatever the game; while a trigger is held the
 *    game's rumble shakes that trigger, so shots are felt in the finger.
 *  - Watchdog: a rumble the game switched on and never touched again is ended after the player's seconds.
 *  - A test the menu's page starts: left, right, headset, then the triggers kick when pulled.
 * All of it is off until the player chooses it (core/vrset.h, the menu's page Feel). The caller holds its own lock
 * around a call. Freestanding C11; tests/core/test_haptics.c. */
#ifndef GV_HAPTICS_H
#define GV_HAPTICS_H

#include <stdint.h>

#define HAP_HEAD_MAX 25          /* sceHmd2SetVibration's levels: 0..25 */
#define HAP_HEAD_US 2000000u
#define HAP_HARD 0.45f           /* a hard rumble starts here and ends at HAP_SOFT, of the game's 0..1 */
#define HAP_SOFT 0.35f
#define HAP_KICK_US 60000u       /* a trigger's shake lasts this long at least */
#define HAP_TRIGGER_US 50000u    /* an effect stays this long: libScePad sends each one to the controller */
#define HAP_TEST_US 9000000u

/* who rumbles: the hands (Sense or Move), and a pad's two motors */
enum { HAP_LEFT, HAP_RIGHT, HAP_LARGE, HAP_SMALL, HAP_SRCS };
/* the setting `triggers` */
enum { HAP_TRIG_OFF, HAP_TRIG_LIGHT, HAP_TRIG_GUN, HAP_TRIG_BOW, HAP_TRIG_RUMBLE };
/* libScePad's trigger effects (scePadSetTriggerEffect, scePadVrControllerSetTriggerEffects) and their bytes */
enum {
    HAP_FX_OFF,
    HAP_FX_FEEDBACK,  /* from (0..9), strength (0..8) */
    HAP_FX_WEAPON,    /* from (2..7), to (from + 1..8), strength (0..8) */
    HAP_FX_VIBRATION, /* from (0..9), strength (0..8), times a second */
    HAP_FX_SLOPE = 5, /* from (0..8), to (from + 1..9), strength there, strength here (1..8) */
};

typedef struct {
    uint32_t mode;
    uint8_t p[4];
} hap_fx;

/* libScePad's parameter for both triggers: which ones it sets, then L2's effect and R2's */
typedef struct {
    uint8_t mask, pad[7];
    struct {
        uint32_t mode, pad;
        uint8_t p[48];
    } command[2];
} hap_param;
_Static_assert(sizeof(hap_param) == 120, "libScePad's trigger effects");

typedef struct {
    float head;     /* the headset's strength, 0 = off */
    int triggers;   /* HAP_TRIG_* */
    float force;    /* the triggers' strength, 0..1 */
    float stop_s;   /* the watchdog's seconds, 0 = off */
    uint32_t sense; /* the Sense controllers that are on: bit 0 left, bit 1 right */
    float pull[2];  /* L2, R2: 0..1 */
} hap_in;

typedef struct {
    float motor[HAP_SRCS]; /* a motor to set now (the test, the watchdog), or < 0: as the game has it */
    int head;              /* the headset's motor, 0..HAP_HEAD_MAX */
    hap_fx trigger[2];     /* L2, R2 */
} hap_out;

typedef struct {
    struct {
        float amp;
        uint64_t set_us, end_us; /* the game's last word; its own end, 0 = until it says so */
    } src[HAP_SRCS];
    int head, hard, spent;       /* the motor's level; a hard rumble is on; it has had its 2 s */
    uint64_t hard_us;
    hap_fx fx[2];
    uint64_t fx_us[2], kick_us[2];
    float kick[2];
    uint64_t test_us;            /* 0 = no test */
    int test_on, pulled[2];
} haptics;

/* The game sets a rumble: 0..1 for `seconds`, or until it says otherwise (0). */
static inline void hap_game(haptics *h, int src, float amp, float seconds, uint64_t now)
{
    h->src[src].amp = amp < 0 ? 0 : amp > 1 ? 1 : amp;
    h->src[src].set_us = now;
    h->src[src].end_us = seconds > 0 ? now + (uint64_t)(seconds * 1e6f) : 0;
}

static inline void hap_test(haptics *h, uint64_t now) { h->test_us = now ? now : 1; }
static inline int hap_testing(const haptics *h) { return h->test_us != 0; }

static inline float hap_max(float a, float b) { return a > b ? a : b; }
static inline uint8_t hap_steps(float strength, float most) /* 1..8 */
{
    const int v = (int)(strength * most + 0.5f);
    return (uint8_t)(v < 1 ? 1 : v > 8 ? 8 : v);
}

/* What a trigger does while nothing rumbles. */
static inline hap_fx hap_rest(int triggers, float force)
{
    switch (triggers) {
    case HAP_TRIG_LIGHT: return (hap_fx){HAP_FX_FEEDBACK, {2, hap_steps(force, 3.4f)}};
    case HAP_TRIG_GUN: return (hap_fx){HAP_FX_WEAPON, {4, 6, hap_steps(force, 8)}};
    case HAP_TRIG_BOW: return (hap_fx){HAP_FX_SLOPE, {1, 8, 1, hap_steps(force, 8)}};
    }
    return (hap_fx){HAP_FX_OFF, {0}};
}

static inline int hap_fx_same(const hap_fx *a, const hap_fx *b)
{
    return a->mode == b->mode && a->p[0] == b->p[0] && a->p[1] == b->p[1] && a->p[2] == b->p[2] && a->p[3] == b->p[3];
}

/* The test's motors one after the other, then a kick in a trigger as it is pulled. */
static inline void hap_test_step(haptics *h, const hap_in *in, uint64_t now, hap_out *o, float *head)
{
    const uint64_t t = now > h->test_us ? now - h->test_us : 0;
    const int on = t < 400000 ? 1 : t >= 600000 && t < 1000000 ? 2 : t >= 1200000 && t < 1600000 ? 4 : 0;
    for (int side = 0; side < 2; side++) {
        const int bit = 1 << side, src = in->sense ? HAP_LEFT + side : HAP_LARGE + side;
        if ((on ^ h->test_on) & bit)
            o->motor[src] = on & bit ? 0.8f : 0;
        const int pulled = in->pull[side] > (h->pulled[side] ? 0.4f : 0.6f);
        if (pulled && !h->pulled[side])
            h->kick[side] = 0.7f, h->kick_us[side] = now + 150000;
        h->pulled[side] = pulled;
    }
    h->test_on = on;
    if (on & 4)
        *head = 1;
    if (t >= HAP_TEST_US)
        h->test_us = 0, h->pulled[0] = h->pulled[1] = 0;
}

/* Every few milliseconds, also while the game stands still. */
static inline void hap_step(haptics *h, const hap_in *in, uint64_t now, hap_out *o)
{
    float a[HAP_SRCS];
    for (int i = 0; i < HAP_SRCS; i++) {
        o->motor[i] = -1;
        if (h->src[i].end_us && now >= h->src[i].end_us)
            h->src[i].amp = 0, h->src[i].end_us = 0;
        if (in->stop_s > 0 && h->src[i].amp > 0 && !h->src[i].end_us && now > h->src[i].set_us &&
            (float)(now - h->src[i].set_us) > in->stop_s * 1e6f)
            h->src[i].amp = 0, o->motor[i] = 0;
        a[i] = h->src[i].amp;
    }
    float head = 0; /* the test's */
    if (h->test_us)
        hap_test_step(h, in, now, o, &head);

    /* the headset */
    const float pad = hap_max(a[HAP_LARGE], 0.5f * a[HAP_SMALL]), any = hap_max(a[HAP_LEFT], a[HAP_RIGHT]);
    const float both = a[HAP_LEFT] < a[HAP_RIGHT] ? a[HAP_LEFT] : a[HAP_RIGHT];
    head = hap_max(head, hap_max(pad, in->sense ? both : any));
    const int hard = head >= (h->hard ? HAP_SOFT : HAP_HARD);
    if (hard && !h->hard)
        h->hard_us = now;
    h->hard = hard;
    h->spent = hard && (h->spent || (now > h->hard_us && now - h->hard_us >= HAP_HEAD_US));
    if (!hard || h->spent || in->head <= 0) {
        h->head = 0;
    } else {
        const float s = in->head > 1 ? 1 : in->head;
        const int level = (int)(s * (8.0f + (float)(HAP_HEAD_MAX - 8) * (head - HAP_SOFT) / (1.0f - HAP_SOFT)) + 0.5f);
        if (!h->head || level - h->head > 2 || h->head - level > 2) /* small changes aren't felt: not sent */
            h->head = level < 1 ? 1 : level;
    }
    o->head = h->head;

    /* the triggers */
    for (int side = 0; side < 2; side++) {
        const float amp = hap_max(a[HAP_LEFT + side], hap_max(a[HAP_LARGE], a[HAP_SMALL]));
        if (in->pull[side] > 0.15f && amp > 0.15f) {
            if (now >= h->kick_us[side] || amp > h->kick[side])
                h->kick[side] = amp;
            if (h->kick_us[side] < now + HAP_KICK_US)
                h->kick_us[side] = now + HAP_KICK_US;
        }
        hap_fx want = hap_rest(in->triggers, in->force);
        if (in->triggers != HAP_TRIG_OFF && now < h->kick_us[side])
            want = (hap_fx){HAP_FX_VIBRATION, {1, hap_steps(h->kick[side] * in->force, 8), 30}};
        if (!hap_fx_same(&want, &h->fx[side]) && (now < h->fx_us[side] || now - h->fx_us[side] >= HAP_TRIGGER_US)) {
            h->fx[side] = want;
            h->fx_us[side] = now;
        }
        o->trigger[side] = h->fx[side];
    }
}

/* libScePad's parameter for the triggers in `mask` (1 = L2, 2 = R2). */
static inline void hap_give(hap_param *e, const hap_fx fx[2], int mask)
{
    *e = (hap_param){.mask = (uint8_t)mask};
    for (int i = 0; i < 2; i++) {
        e->command[i].mode = fx[i].mode;
        for (int k = 0; k < 4; k++)
            e->command[i].p[k] = fx[i].p[k];
    }
}

#endif
