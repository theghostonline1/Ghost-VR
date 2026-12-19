/* SPDX-License-Identifier: GPL-3.0-or-later
 * core/game_rate.h against simulated games: the event clock a PS4 game paces on (90 or 120 frames a second, with a fall
 * back to half) and the later start. A simulated game waits for its events, works on the CPU, then on the GPU with one
 * frame in flight, and hands the frame over; the headset shows the newest frame at each refresh. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_rate.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

enum { WAIT_VBLANK, WAIT_TOGGLE, WAIT_CLEARED }; /* how a game takes its events */

struct game {
    int kind;
    int events;        /* it waits for so many a frame */
    double cpu, gpu;   /* us a frame */
    double jitter;     /* us either way, on the GPU time */
    double limiter;    /* an engine limiter of its own, frames a second, 0 = none */
    /* heavier for a while: from, to (s), the GPU time then */
    double hfrom, hto, hgpu;
    double two_from;   /* from this second on it waits for two events a frame (0 = never) */
};

struct result {
    gr_rate r;
    gr_late l;
    double fps, again_pct, age_ms, late_ms, uneven_pct; /* over the last `tail` seconds */
    int changes;
};

static unsigned seed;
static double rnd(void) { seed = seed * 1103515245u + 12345u; return ((seed >> 8) & 0xffff) / 65535.0 * 2 - 1; }

/* Runs `secs` seconds at the headset's hz; want = 0: as it ships. */
static struct result run(const struct game *g, int hz, int want, int late, double secs, double tail)
{
    struct result o;
    memset(&o, 0, sizeof o);
    seed = 7;
    gr_start(&o.r, want ? hz : 0);
    gr_late_reset(&o.l);
    const double P = 1001000000.0 / hz / 1000.0;
    const int n = (int)(secs * 1e6 / P);
    /* the game */
    double ready = 0, gpu_free = 0; /* when its loop waits again; when its GPU is free */
    int got = 0, pending = 0;
    double done[4] = {0}, began[4] = {0};
    unsigned handed = 0, made = 0; /* frames handed by `now`, frames begun */
    double next_allowed = 0;
    /* frames in order: their hand-over times and starts */
    static double hand[400000], start[400000];
    unsigned shown = 0, shown_at_tail = 0, again = 0, refreshes = 0, uneven = 0, held_for = 0;
    double age = 0, age_n = 0;
    (void)done, (void)began;
    for (int k = 1; k <= n; k++) {
        const double t = k * P;
        /* this refresh shows the newest frame handed over 150 us before it */
        unsigned w = shown;
        while (w < made && hand[w] <= t - 150)
            w++;
        const int in_tail = t >= (secs - tail) * 1e6;
        if (in_tail) {
            refreshes++;
            if (w == shown) {
                again++, held_for++;
            } else {
                const unsigned normal = o.r.state == GR_FAST ? 1 : 2;
                if (shown_at_tail && held_for != normal)
                    uneven++;
                held_for = 1;
                age += t - start[w - 1], age_n++;
                shown_at_tail++;
            }
        }
        shown = w;
        while (handed < made && hand[handed] <= t) { /* to the headset as it comes in */
            if (late)
                gr_late_frame(&o.l, (float)fmod(hand[handed], P), (float)P, (float)(o.r.per2 >= 4 ? P / 2 - 500 : P - 1000));
            gr_age(&o.r, (int64_t)(hand[handed] - start[handed]) - 25000 /* (the pose is for later) */, (float)fmod(hand[handed], P));
            handed++;
        }
        o.changes += gr_step(&o.r, (uint64_t)t, handed, 1);
        const int ev = want ? gr_events(&o.r, (uint32_t)k) : 1;
        for (int e = 0; e < ev; e++) {
            const double at = t + (late ? o.l.delay : 0) + e * P / 2;
            /* the event: a waiting game takes it, one that is busy finds it pending (one only) */
            if (g->kind == WAIT_TOGGLE) { /* a thread of its own counts every event */
                got++;
            } else if (ready <= at) {
                got += 1;
            } else if (g->kind == WAIT_VBLANK) {
                pending = 1;
            } /* WAIT_CLEARED: it clears the event before it waits, so this one is lost */
            const int need = g->two_from && at >= g->two_from * 1e6 ? 2 : g->events;
            if (got < need)
                continue;
            if (ready > at && g->kind == WAIT_TOGGLE) { /* still busy: its frame starts when it is done */
                got = g->events; /* (the signal stays) */
                pending = 1;
                continue;
            }
            got = 0;
            double b = at;
            if (g->limiter && b < next_allowed)
                b = next_allowed;
            next_allowed = b + (g->limiter ? 1e6 / g->limiter : 0);
            const double secsnow = b / 1e6;
            const double gpu = (g->hto > g->hfrom && secsnow >= g->hfrom && secsnow < g->hto ? g->hgpu : g->gpu) + g->jitter * rnd();
            const double cpu_done = b + g->cpu;
            const double gs = cpu_done > gpu_free ? cpu_done : gpu_free;
            const double prev_free = gpu_free;
            gpu_free = gs + gpu;
            if (made < sizeof hand / sizeof hand[0])
                start[made] = b, hand[made] = gpu_free, made++;
            /* the next frame's loop: once the CPU part is done and the GPU isn't more than a frame behind */
            ready = cpu_done > prev_free ? cpu_done : prev_free;
            if (pending)
                pending = 0, got = ready <= at ? 1 : got;
        }
        /* an event left pending is taken as soon as the game waits */
        if (pending && g->kind == WAIT_VBLANK && ready <= t + P && got + 1 < g->events)
            pending = 0, got++;
    }
    o.fps = shown_at_tail / tail;
    o.again_pct = refreshes ? 100.0 * again / refreshes : 0;
    o.uneven_pct = shown_at_tail ? 100.0 * uneven / shown_at_tail : 0;
    o.age_ms = age_n ? age / age_n / 1000 : 0;
    o.late_ms = o.l.delay / 1000;
    return o;
}

static void say(const char *what, const struct result *o)
{
    static const char *st[] = {"off", "looking", "fast", "held"};
    printf("%-58s %6.1f shown a second, %4.1f%% again, %4.1f%% uneven, %5.1f ms old; %s, %d of 2 events, fell %u, starts %.1f ms later\n", what,
           o->fps, o->again_pct, o->uneven_pct, o->age_ms, st[o->r.state], o->r.per2, o->r.fell, o->late_ms);
}

int main(void)
{
    struct result o;
    const struct game light = {WAIT_VBLANK, 2, 3000, 4000, 300}, unity = {WAIT_TOGGLE, 2, 3500, 3500, 300},
                      native = {WAIT_VBLANK, 1, 3000, 4000, 300}, heavy = {WAIT_VBLANK, 2, 4000, 9500, 300},
                      cleared = {WAIT_CLEARED, 2, 1200, 4000, 300};

    o = run(&light, 120, 0, 0, 20, 10), say("as it ships: two vblanks a frame", &o);
    CHECK(fabs(o.fps - 60) < 1.5 && o.r.state == GR_OFF, "stock is 60");
    const double stock_age = o.age_ms;
    o = run(&light, 120, 1, 0, 20, 10), say("120: two vblanks a frame", &o);
    CHECK(o.fps > 118.5 && o.r.state == GR_FAST && o.r.per2 == 4 && o.again_pct < 0.5, "120 for a game that waits for two");
    CHECK(o.age_ms < stock_age + 0.1, "and its frames aren't older (%.1f, %.1f as it ships)", o.age_ms, stock_age);
    o = run(&light, 90, 1, 0, 20, 10), say("90: two vblanks a frame", &o);
    CHECK(o.fps > 88.5 && o.r.per2 == 4, "90 for a game that waits for two");
    o = run(&unity, 120, 1, 0, 20, 10), say("120: a thread that counts every event", &o);
    CHECK(o.fps > 118.5 && o.r.per2 == 4, "120 for Unity's reprojection thread");
    o = run(&native, 120, 1, 0, 20, 10), say("120: the engine's own 120 mode, one vblank a frame", &o);
    CHECK(o.fps > 118.5 && o.r.per2 == 2 && o.r.fast == 2, "the engine's own mode keeps one event a refresh");
    o = run(&cleared, 120, 1, 0, 20, 10), say("120: a game that clears the event before it waits", &o);
    CHECK(o.fps > 115, "120 for a game that clears its events");

    o = run(&heavy, 120, 0, 0, 20, 10), say("as it ships: 9.5 ms of GPU work", &o);
    const double stock_uneven = o.uneven_pct;
    o = run(&heavy, 120, 1, 0, 600, 60), say("120 asked: 9.5 ms of GPU work, ten minutes", &o);
    CHECK(o.r.fell >= 2 && o.r.fell <= 8, "given up, and tried again only now and then (%u times)", o.r.fell);
    CHECK(fabs(o.fps - 60) < 4 && o.r.state == GR_HELD, "steady 60 in between (%.1f)", o.fps);
    CHECK(o.uneven_pct < stock_uneven + 2, "as even as it ships");
    struct game nheavy = heavy;
    nheavy.events = 1;
    o = run(&nheavy, 120, 1, 0, 90, 10), say("120 asked: the engine's own mode, 9.5 ms of GPU work", &o);
    CHECK(o.r.state == GR_HELD && o.r.held == 1 && fabs(o.fps - 60) < 1, "the engine's own mode is held at half too");

    struct game turns = native;
    turns.two_from = 30;
    o = run(&turns, 120, 1, 0, 90, 30), say("120: one event a frame, then two (the game left that mode)", &o);
    CHECK(o.r.state == GR_FAST && o.r.per2 == 4 && o.fps > 118.5, "a game that leaves its own 120 mode isn't left at 30");

    struct game scene = light;
    scene.hfrom = 30, scene.hto = 60, scene.hgpu = 11000;
    o = run(&scene, 120, 1, 0, 55, 10), say("120: in a heavy scene (30 s to 60 s)", &o);
    CHECK(o.r.state == GR_HELD && fabs(o.fps - 60) < 4, "60 in the heavy scene");
    o = run(&scene, 120, 1, 0, 200, 60), say("120: after the heavy scene", &o);
    CHECK(o.r.state == GR_FAST && o.fps > 118.5 && o.age_ms < stock_age + 0.1, "back to 120 after it, on the better half of a refresh (%.1f ms)", o.age_ms);

    struct game limited = light;
    limited.limiter = 60;
    o = run(&limited, 120, 1, 0, 230, 200), say("120 asked: an engine limiter at 60 stays", &o);
    CHECK(fabs(o.fps - 60) < 2 && o.uneven_pct < 5, "an engine that limits itself to 60 stays at 60");

    /* later start */
    o = run(&light, 120, 0, 1, 30, 10), say("later start, as it ships", &o);
    CHECK(fabs(o.fps - 60) < 1.5 && o.age_ms < stock_age + 0.05, "later start doesn't slow it down");
    struct game quick = {WAIT_VBLANK, 2, 1500, 2500, 400};
    struct result a = run(&quick, 120, 0, 0, 30, 10);
    o = run(&quick, 120, 0, 1, 30, 10), say("quick game, as it ships", &a), say("quick game, later start", &o);
    CHECK(o.age_ms < a.age_ms - 1.5 && o.again_pct < a.again_pct + 0.5, "a quick game's frames are newer (%.1f -> %.1f ms)", a.age_ms, o.age_ms);
    struct game rough = {WAIT_VBLANK, 2, 1500, 3500, 1200};
    a = run(&rough, 120, 0, 0, 60, 30);
    o = run(&rough, 120, 0, 1, 60, 30), say("rough game (1.2 ms either way), as it ships", &a), say("rough game, later start", &o);
    CHECK(o.uneven_pct <= a.uneven_pct + 1.0, "a rough game stays as even");
    a = run(&light, 120, 1, 0, 60, 30);
    o = run(&light, 120, 1, 1, 60, 30), say("120 with later start", &o);
    CHECK(o.fps > 118.5 && o.again_pct < a.again_pct + 0.5 && o.age_ms < a.age_ms + 0.7, "120 and later start go together (%.1f, %.1f ms)", a.age_ms, o.age_ms);
    struct game grows = {WAIT_VBLANK, 2, 1500, 2500, 300, 0, 20, 100, 8000};
    a = run(&grows, 120, 0, 0, 60, 30);
    o = run(&grows, 120, 0, 1, 60, 30), say("quick, then 8 ms of GPU work, as it ships", &a), say("the same, later start", &o);
    CHECK(o.uneven_pct <= a.uneven_pct + 1.0 && o.age_ms < a.age_ms + 0.5, "a game that gets heavier gets its time back");

    /* out of the headset, or loading: nothing is judged */
    gr_rate r;
    gr_start(&r, 120);
    uint64_t t = 1;
    for (int i = 0; i < 20; i++)
        gr_step(&r, t += 1100000, 0, 1);
    CHECK(r.state == GR_LOOK && r.per2 == 2, "no frames: it keeps looking");
    gr_start(&r, 0);
    CHECK(!gr_step(&r, 5000000, 100, 1) && gr_events(&r, 1) == 1, "off: one event a refresh");
    printf("%s: test_game_rate\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
