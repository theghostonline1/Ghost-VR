/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * sense_pad.h: the Sense pair as one gamepad, for a game in the headset that only knows a gamepad. The pair has every
 * button of a DualSense except the D-pad and the touchpad. The D-pad is a menu button held with the other hand's stick
 * pushed: Create with the right stick, or Options with the left. A menu button by itself is told when it is let go
 * (a press), or once it was held for SPAD_HOLD_US without the stick (held).
 * Freestanding C11; tests/core/test_sense_pad.c. */
#ifndef GV_SENSE_PAD_H
#define GV_SENSE_PAD_H

#include <stdint.h>

enum { SPAD_CREATE = 0x1, SPAD_OPTIONS = 0x8, SPAD_UP = 0x10, SPAD_RIGHT = 0x20, SPAD_DOWN = 0x40, SPAD_LEFT = 0x80,
       SPAD_DPAD = SPAD_UP | SPAD_RIGHT | SPAD_DOWN | SPAD_LEFT };
#define SPAD_HOLD_US 600000u
#define SPAD_PRESS_US 80000u /* how long a press that was held back lasts: longer than a game's frame */
#define SPAD_PUSH 0.5f       /* a stick this far over is a D-pad's press, */
#define SPAD_AGAIN 0.35f     /* and lets go of it here */

typedef struct {
    uint64_t since_us, press_us; /* the button came down; its held-back press began (0 = none) */
    uint8_t down, used, told;    /* held; the stick was a D-pad since; the game sees it held */
    uint32_t dpad;
} spad_mod;

typedef struct { spad_mod m[2]; } spad;

static inline uint32_t spad_push(float at, uint32_t neg, uint32_t pos, uint32_t was)
{
    const float far = was & (neg | pos) ? SPAD_AGAIN : SPAD_PUSH;
    return at <= -far ? neg : at >= far ? pos : 0;
}

/* held: libScePad's bits; stick: left, right, x right and y up, -1..1. Both come back as the game's gamepad. */
static inline uint32_t spad_step(spad *s, uint32_t held, float stick[2][2], uint64_t now_us)
{
    static const uint32_t button[2] = {SPAD_CREATE, SPAD_OPTIONS};
    uint32_t out = held & ~(uint32_t)(SPAD_CREATE | SPAD_OPTIONS);
    for (int i = 0; i < 2; i++) {
        spad_mod *const m = &s->m[i];
        float *const at = stick[i ^ 1]; /* the other hand's */
        if (held & button[i]) {
            if (!m->down)
                *m = (spad_mod){.since_us = now_us, .down = 1};
            if (!m->told)
                m->dpad = spad_push(at[0], SPAD_LEFT, SPAD_RIGHT, m->dpad) | spad_push(at[1], SPAD_DOWN, SPAD_UP, m->dpad);
            if (m->dpad)
                m->used = 1;
            if (m->used)
                at[0] = at[1] = 0; /* until the button is let go the stick is the D-pad's */
            else if (now_us - m->since_us >= SPAD_HOLD_US)
                m->told = 1;
            out |= m->dpad | (m->told ? button[i] : 0);
        } else {
            if (m->down && !m->used && !m->told)
                m->press_us = now_us ? now_us : 1;
            m->down = m->used = m->told = 0, m->dpad = 0;
            if (m->press_us && now_us - m->press_us < SPAD_PRESS_US)
                out |= button[i];
            else
                m->press_us = 0;
        }
    }
    return out;
}

/* The menu has the controllers, or they are gone: nothing is held, nothing comes later. */
static inline void spad_rest(spad *s) { *s = (spad){0}; }

/* The names REFramework gives the runtime for Capcom's games it has no motion controls for: it shows them in the
 * headset and leaves them to the gamepad (its VR::openvr_input_to_re_engine is empty; Devil May Cry 5 571 589 628 643).
 * Not here: re2 re3 re4 re7 re8, whose controls it has; re9, which changes from one version to the next. */
static inline int spad_flat_game(const char *name)
{
    static const char *const games[] = {"dmc5", "mhrise", "sf6", "dd2", "drdr", "ggr", "gs456", "kunitsu", "onimusha2",
                                        "mhwilds", "mhstories3", "starforce", "pragmata", "onimusha_wots"};
    for (unsigned i = 0; i < sizeof games / sizeof games[0]; i++) {
        const char *a = games[i], *b = name;
        while (*a && *a == *b)
            a++, b++;
        if (!*a && !*b)
            return 1;
    }
    return 0;
}

#endif
