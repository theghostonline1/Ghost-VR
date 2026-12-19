/* Who draws one eye at a time (core/eye_turns.h): the frames games hand over, played with their own timing.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "eye_turns.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) printf("FAIL: "), printf(__VA_ARGS__), puts(""), fails++; } while (0)

typedef struct { eye_turns t; uint32_t n[2]; uint64_t at[2], now; int frame; } game;
static double jitter(double us) { return us * (0.92 + 0.16 * (rand() % 1000) / 1000.0); }

/* frames of `each` microseconds in which eye 0's picture comes after `first` of them and eye 1's after `second` (below 0:
 * not in this frame; by: eyes in turns) -> how many of them came back as `want` */
static int run(game *g, int frames, double each, double first, double second, bool by, int one, int want)
{
    int hits = 0;
    for (int i = 0; i < frames; i++, g->frame++) {
        const double us = jitter(each);
        if (!by || g->frame % 2 == 0)
            if (first >= 0)
                g->n[0]++, g->at[0] = g->now + (uint64_t)(first * us);
        if (!by || g->frame % 2 == 1)
            if (second >= 0)
                g->n[1]++, g->at[1] = g->now + (uint64_t)(second * us);
        g->now += (uint64_t)us;
        hits += et_frame(&g->t, g->n, g->at, one, g->now) == want;
    }
    return hits;
}

int main(void)
{
    srand(14);
    game g;
#define NEW g = (game){.now = 5000000}
    float t[2];

    NEW; /* both eyes in one swapchain, released once */
    CHECK(run(&g, 300, 11100, 0.9, 0.9, false, 1, ET_BOTH) == 300, "one swapchain");
    NEW; /* a swapchain an eye, released together at the end */
    CHECK(run(&g, 300, 11100, 0.90, 0.901, false, 0, ET_BOTH) == 300, "both at the end");
    NEW; /* drawn one after the other within a frame that waits for the headset: the left one's pass, then the right's */
    CHECK(run(&g, 300, 11100, 0.30, 0.42, false, 0, ET_BOTH) == 300, "one after the other, the same tick");
    NEW; /* the picture's release right at the frame's two ends: just next to one another, across a frame */
    CHECK(run(&g, 300, 11100, 0.02, 0.95, false, 0, ET_BOTH) == 300, "a frame apart, less a little");

    NEW; /* UEVR, REFramework: two ticks a frame */
    int hits = run(&g, 300, 22200, 0.45, 0.95, false, 0, ET_PAIR);
    CHECK(hits >= 300 - ET_AFTER, "a pair: %d of 300", hits);
    CHECK(g.t.last == 1 && fabsf(g.t.lag - 0.5f) < 0.06f, "a pair: last %d, lag %.2f", g.t.last, (double)g.t.lag);
    et_times(&g.t, 1, t);
    CHECK(t[0] == 1 && fabsf(t[1] - 0.5f) < 0.06f, "a pair's times: %.2f %.2f", (double)t[0], (double)t[1]);
    /* the second tick is the short one: the wait for the headset is in the first */
    run(&g, 300, 22200, 0.62, 0.95, false, 0, ET_PAIR);
    CHECK(g.t.mode == ET_PAIR && fabsf(g.t.lag - 0.33f) < 0.05f, "uneven ticks: lag %.2f", (double)g.t.lag);
    /* the right eye first */
    NEW;
    run(&g, 100, 22200, 0.95, 0.45, false, 0, ET_PAIR);
    CHECK(g.t.mode == ET_PAIR && g.t.last == 0, "the right eye first: last %d", g.t.last);
    et_times(&g.t, 0.5f, t);
    CHECK(t[1] == 0.5f && fabsf(t[0]) < 0.06f, "its times: %.2f %.2f", (double)t[0], (double)t[1]);
    /* a loading screen: a frame of two seconds is taken as it comes, and nothing is forgotten */
    CHECK(run(&g, 1, 2000000, 0.95, 0.45, false, 0, ET_BOTH) == 1, "a pause");
    CHECK(run(&g, 20, 22200, 0.95, 0.45, false, 0, ET_PAIR) >= 18, "after a pause");
    /* the tool is switched off in its menu */
    hits = run(&g, 60, 11100, 0.90, 0.902, false, 0, ET_BOTH);
    CHECK(hits == 60 && g.t.mode == ET_BOTH, "switched off: %d of 60", hits);

    NEW; /* an eye a frame */
    hits = run(&g, 300, 11100, 0.9, 0.9, true, 0, ET_EACH);
    CHECK(hits >= 300 - ET_AFTER - 1, "an eye a frame: %d of 300", hits);
    CHECK(g.t.lag == 0.5f, "its lag: %.2f", (double)g.t.lag);
    const int last = g.t.last;
    run(&g, 1, 11100, 0.9, 0.9, true, 0, ET_EACH);
    CHECK(g.t.last == !last, "the eyes take turns");
    /* a frame without a picture (a menu that stands) changes nothing for long */
    run(&g, 3, 11100, -1, -1, false, 0, ET_EACH);
    CHECK(run(&g, 40, 11100, 0.9, 0.9, true, 0, ET_EACH) >= 36, "after a few empty frames");
    /* one eye alone, over and over: no turns (a spectator's picture, a broken game) */
    NEW;
    CHECK(run(&g, 200, 11100, 0.9, -1, false, 0, ET_BOTH) >= 199, "one eye alone");

    printf("test_eye_turns: %s\n", fails ? "FAILED" : "both at once, a frame for a pair, an eye a frame, told apart: ok");
    return fails != 0;
}
