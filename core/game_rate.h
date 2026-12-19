/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * game_rate.h: the clock a PS4 PS VR game paces on, for "Game frame rate" (90 or 120 frames a second) and "Later
 * start". Plain arithmetic, no libc: the agent (ps4/agent/rate.c) feeds it the clock and the game's frame count,
 * tests/core/test_game_rate.c feeds it simulated games.
 *
 * On PS VR a game waits for events raised once a refresh (the reprojection's start and end, the port's vblank and
 * flips) and most wait for two of them a frame: 60 frames a second, shown on 120 Hz. Every engine does that, so the
 * events are the one place to change it for all of them: two a refresh and the same game draws a frame a refresh.
 *  - GR_LOOK: one event a refresh, as on PS VR, until the frames settle: a frame a refresh means the game waits for
 *    one event a frame (Unreal's and Unity's native modes), a frame every two refreshes that it waits for two.
 *  - GR_FAST: the events that make it a frame a refresh.
 *  - GR_HELD: it couldn't keep that up. Half of the events, so half of the refresh rate and steady, which is what the
 *    game came with at 120 Hz; tried again later, less and less often.
 * A game that moves its world by a fixed step a frame, and not by the clock, runs twice as fast with it: that game is
 * one to leave alone. */
#ifndef GV_GAME_RATE_H
#define GV_GAME_RATE_H

#include <stdint.h>

enum { GR_OFF, GR_LOOK, GR_FAST, GR_HELD };

typedef struct {
    int state;         /* GR_* */
    int hz;            /* the headset's refreshes a second = the frames a second asked for */
    int per2;          /* events for every two refreshes: 1, 2 or 4 */
    int fast, held;    /* per2 in GR_FAST and GR_HELD */
    float fps;         /* the game's over the last second */
    float was;         /* ... and over the one before, while looking */
    int steady, bad, good;
    uint64_t since_us; /* the window */
    uint32_t frames0;
    uint64_t retry_at;
    uint32_t retry_s;
    uint32_t fell;     /* how often it couldn't keep up */
    /* two events a frame, two a refresh: the frame starts with one or with the other of them, half a refresh apart, by
     * chance. Once it runs, the other one is tried: one event is left out, and the frames' age says which is better. */
    int half;          /* 0 = not looked at yet, 1 = the other one is being tried, 2 = settled */
    int skip;          /* leave one event out at the next refresh */
    double age_sum;    /* us, this second's frames (gr_age) */
    uint32_t age_n;
    int aged;          /* the last second's is known */
    float age, age_was;
} gr_rate;

#define GR_RETRY_S 30u
#define GR_RETRY_MOST_S 240u

static inline void gr_start(gr_rate *r, int hz)
{
    *r = (gr_rate){.state = hz ? GR_LOOK : GR_OFF, .hz = hz, .per2 = 2, .fast = 2, .held = 2, .retry_s = GR_RETRY_S};
}

/* A frame went to the headset `us` after the time its head pose is for (before it, if the game predicts: only the
 * difference counts), `phase` after the last refresh: the next one shows it. */
static inline void gr_age(gr_rate *r, int64_t us, float phase)
{
    const float period = r->hz ? 1001000.0f / (float)r->hz : 0;
    if (us > -200000 && us < 200000 && phase >= 0 && phase < period)
        r->age_sum += (double)us + (double)(period - phase), r->age_n++;
}

/* Every refresh or so. `frames` = the game's frames so far, `in_vr` = the headset shows them. Back: 1 when the state
 * or the events changed. */
static inline int gr_step(gr_rate *r, uint64_t now, uint32_t frames, int in_vr)
{
    if (r->state == GR_OFF)
        return 0;
    if (!in_vr || !r->since_us || now < r->since_us) { /* not shown: nothing to judge */
        r->since_us = in_vr ? now : 0;
        r->frames0 = frames;
        r->steady = r->bad = 0;
        r->age_sum = 0, r->age_n = 0;
        return 0;
    }
    if (now - r->since_us < 1000000)
        return 0;
    r->fps = (float)(frames - r->frames0) * 1e6f / (float)(now - r->since_us);
    r->since_us = now, r->frames0 = frames;
    r->aged = r->age_n > 10;
    r->age = r->aged ? (float)(r->age_sum / r->age_n) : 0;
    r->age_sum = 0, r->age_n = 0;
    const int state = r->state, per2 = r->per2;
    const float hz = (float)r->hz;
    if (r->fps < 20) { /* loading, or paused */
        r->steady = r->bad = 0;
        return 0;
    }
    if (r->state == GR_LOOK) {
        const float d = r->fps - r->was;
        r->steady = d < 0.1f * hz && d > -0.1f * hz ? r->steady + 1 : 0;
        r->was = r->fps;
        if (r->steady >= 2) {
            const int one = r->fps > 0.55f * hz; /* more than half: it waits for one event a frame */
            r->held = one ? 1 : 2, r->fast = one ? 2 : 4;
            r->state = GR_FAST, r->per2 = r->fast;
            r->bad = r->good = r->half = 0;
        }
    } else if (r->state == GR_FAST) {
        r->bad = r->fps < 0.9f * hz ? r->bad + 1 : 0;
        r->good = r->bad ? 0 : r->good + 1;
        if (r->good >= 60)
            r->retry_s = GR_RETRY_S; /* it can: a later heavy scene starts from the short wait again */
        if (r->per2 == 4 && !r->bad && r->aged) {
            if (r->half == 0 && r->good >= 2)
                r->half = 1, r->skip = 1, r->age_was = r->age, r->good = 0;
            else if (r->half == 1 && r->good >= 2) {
                r->half = 2;
                r->skip = r->age > r->age_was + 300; /* it was better before: back */
            }
        }
        if (r->bad >= 3) {
            if (r->fps < 0.55f * hz) /* not even one frame more than it had: something else holds it there */
                r->retry_s = GR_RETRY_MOST_S;
            r->state = GR_HELD, r->per2 = r->held, r->fell++;
            r->bad = 0;
            r->retry_at = now + (uint64_t)r->retry_s * 1000000;
            r->retry_s = r->retry_s * 2 > GR_RETRY_MOST_S ? GR_RETRY_MOST_S : r->retry_s * 2;
        }
    } else if (r->held == 1 && r->fps < 0.3f * hz && ++r->bad >= 3) {
        r->state = GR_LOOK, r->per2 = 2; /* a quarter: it waits for two events a frame now, not one */
        r->steady = r->bad = 0, r->was = 0;
    } else if (now >= r->retry_at) {
        if (r->fps < 0.45f * hz) { /* it doesn't even keep half up */
            r->retry_at = now + 10000000;
        } else {
            r->state = GR_FAST, r->per2 = r->fast;
            r->bad = 1, r->good = r->half = 0; /* two bad seconds end it */
        }
    }
    return r->state != state || r->per2 != per2;
}

/* how many times this refresh raises the game's events; asked once a refresh */
static inline int gr_events(gr_rate *r, uint32_t refresh)
{
    const int n = r->per2 >= 4 ? 2 : r->per2 == 2 ? 1 : (int)(refresh & 1);
    if (!r->skip)
        return n;
    r->skip = 0;
    return n - (n > 1);
}

/* -- later start ------------------------------------------------------------------------------------------------
 * A frame that is done well before the refresh that shows it has waited: its controllers and its world are older than
 * they need be. The game's events can come that much later, as long as the frame still makes the same refresh
 * (AstroBotVR2's frame timer does this for Astro Bot's own timer; here it is the events, so for every game).
 *
 * gr_late_frame gets, for each frame, how long after a refresh it went to the headset. Less the delay, and within one
 * refresh, that is where the frame would end up without it, so the refresh it has to make is known, also from a frame
 * that just missed it: that one must not look like one that was very early. */
typedef struct {
    float delay;       /* us after the refresh that the events come */
    float lo, hi;      /* the window's frames without the delay: the earliest and the latest, us after a refresh */
    uint32_t n;
    int started;
} gr_late;

#define GR_LATE_SKIP 4       /* frames begun before the last step */
#define GR_LATE_FRAMES 30    /* a look at so many frames before each step */
#define GR_LATE_MARGIN 1500.0f /* us: Hmd2 takes a frame up to 0.15 ms before the refresh; frames differ by ~1 ms */

static inline void gr_late_reset(gr_late *l) { *l = (gr_late){.delay = 0}; }

/* `most`: the latest the events may come (the events' own spacing) */
static inline void gr_late_frame(gr_late *l, float phase, float period, float most)
{
    if (!(phase >= 0) || phase > 4 * period || period <= 0)
        return;
    l->started = 1;
    if (++l->n <= GR_LATE_SKIP)
        return;
    float own = phase - l->delay;
    while (own >= period)
        own -= period;
    while (own < 0)
        own += period;
    if (l->n == GR_LATE_SKIP + 1)
        l->lo = l->hi = own;
    l->lo = own < l->lo ? own : l->lo;
    l->hi = own > l->hi ? own : l->hi;
    if (l->n < GR_LATE_SKIP + GR_LATE_FRAMES)
        return;
    l->n = 0;
    /* some before a refresh and some after it: at its edge already */
    const float room = l->hi - l->lo > period * 0.5f ? -GR_LATE_MARGIN : period - l->hi - l->delay - GR_LATE_MARGIN;
    if (room < 0)
        l->delay = -room + 300 > l->delay ? 0 : l->delay + room - 300;
    else if (room > 200)
        l->delay += room * 0.5f > 400 ? 400 : room * 0.5f;
    if (l->delay > most)
        l->delay = most > 0 ? most : 0;
}

#endif
