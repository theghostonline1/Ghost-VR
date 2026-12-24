// SPDX-License-Identifier: GPL-3.0-or-later
// The performance view's meter and picture (core/perf.h): made-up frame times with a known answer, held against a
// sorted list; every text at its longest inside its column; the place in front of both eyes.
//   test_perf [<picture.ppm> <level>]   draws the view with everyday numbers, to look at
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "perf.h"

static int checks, failures;
#define CHECK(ok, ...) do { checks++; if (!(ok)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static perf_meter M;
static uint64_t now = 5000000;
static void wait_ms(double ms) { now += (uint64_t)(ms * 1000 + 0.5), prf_frame(&M, now); }
static int larger(const void *a, const void *b) { const double x = *(const double *)a, y = *(const double *)b; return x < y ? 1 : x > y ? -1 : 0; }

static uint8_t px[PRF_W * PRF_H * 4];

static prf_numbers everyday(void)
{
    prf_numbers o = {.real = 72, .made = 0, .shown = 71, .low = 58, .hz = 90, .gpu_game = 8.23f, .gpu_ours = 1.14f, .cpu_game = 6.3f,
                     .game_w = 1488, .game_h = 1536, .out_w = 1984, .out_h = 2048,
                     .sense = {.cpu_c = 61, .gpu_c = 63, .mhz = 3500, .watts = 142}};
    for (int i = 0; i < PRF_BARS; i++)
        o.bar[i] = (uint8_t)(i % 17 == 5 ? 10 : i == 60 ? 16 : 5);
    return o;
}

int main(int argc, char **argv)
{
    if (argc == 3) {
        prf_numbers o = everyday();
        const int h = prf_draw(&o, atoi(argv[2]), px, PRF_W);
        FILE *f = fopen(argv[1], "wb");
        if (!f)
            return 1;
        fprintf(f, "P6 %d %d 255\n", PRF_W, h);
        for (int i = 0; i < PRF_W * h; i++)
            for (int k = 0; k < 3; k++) /* over a mid grey game */
                fputc((px[i * 4 + k] * px[i * 4 + 3] + 110 * (255 - px[i * 4 + 3])) / 255, f);
        fclose(f);
        return 0;
    }
    /* 90 frames a second, 90 shown */
    prf_start(&M);
    CHECK(prf_read(&M, now, 90) && M.out.real == 0 && M.out.low == 0, "nothing yet");
    for (int i = 0; i < 1000; i++) {
        wait_ms(1000.0 / 90);
        prf_shown(&M, (uint64_t)i + 1);
        prf_game_gpu(&M, i & 1 ? 8 : 9), prf_our_gpu(&M, 1.5f);
        prf_read(&M, now, 90);
    }
    const prf_numbers *o = &M.out;
    CHECK(fabs(o->real - 90) < 0.3 && fabs(o->low - 90) < 1 && fabs(o->shown - 90) < 1, "90: real %g, low %g, shown %g", o->real, o->low, o->shown);
    CHECK(fabs(o->gpu_game - 8.5) < 0.1 && fabs(o->gpu_ours - 1.5) < 1e-3 && o->cpu_game < 0, "GPU %g + %g, no CPU time (%g)", o->gpu_game, o->gpu_ours, o->cpu_game);
    CHECK(o->bar[PRF_BARS - 1] == 5 && o->bar[0] == 5, "a frame a refresh: five fifths (%d)", o->bar[PRF_BARS - 1]);
    CHECK(!prf_read(&M, M.read_us + 499999, 90) && prf_read(&M, M.read_us + 500000, 90) && prf_read(&M, M.read_us + 500000, 90), "every half second");
    CHECK(M.out.gpu_game < 0, "no GPU time since: not there");
    /* a game at 45 with as many made between them, on a headset that shows what it gets */
    prf_start(&M);
    uint64_t shown = 100;
    for (int i = 0; i < 400; i++) {
        wait_ms(1000.0 / 45);
        prf_made(&M, 1), shown += 2, prf_shown(&M, shown);
        prf_read(&M, now, 90);
    }
    CHECK(fabs(o->real - 45) < 0.3 && fabs(o->made - 45) < 1.5 && fabs(o->shown - 90) < 2.5, "45 real (%g), 45 made (%g), 90 shown (%g)", o->real, o->made, o->shown);
    /* the headset's side doesn't count: real and made */
    prf_start(&M);
    for (int i = 0; i < 200; i++)
        wait_ms(20), prf_read(&M, now, 90);
    CHECK(fabs(o->shown - 50) < 0.5, "no count of shown pictures: what there was to show (%g)", o->shown);
    /* a level loading is no frame time, a stall below a second is */
    const float before = o->low;
    now += 4000000, prf_frame(&M, now);
    wait_ms(20);
    CHECK(fabs(prf_low(&M) - before) < 1e-3 && fabs(prf_rate(&M, 1000) - 50) < 0.5, "a wait of 4 s changes nothing");
    wait_ms(900);
    CHECK(prf_low(&M) < 3, "900 ms does (%g)", prf_low(&M));
    /* against a sorted list, for all sorts of games */
    srand(7);
    double worst = 0;
    for (int round = 0; round < 60; round++) {
        static double t[PRF_RING * 2];
        const int n = 50 + rand() % 3500;
        const double mean = 6 + rand() % 40, spread = rand() % 3 ? 0.2 : 3;
        prf_start(&M);
        prf_frame(&M, now);
        for (int i = 0; i < n; i++) {
            t[i] = mean + spread * (rand() % 1000) / 1000 + (rand() % 60 ? 0 : 5 + rand() % (round % 5 ? 60 : 400));
            t[i] = floor(t[i] * 50) / 50; /* what the meter keeps */
            wait_ms(t[i]);
        }
        double sum = 0, w[PRF_RING], s = 0, last = 0;
        int k = 0, in = 0;
        while (k < n && k < PRF_RING && sum < PRF_WINDOW_MS - 1e-6)
            w[k] = t[n - 1 - k], sum += w[k++];
        for (double a = 0; in < n && a < 1000 - 1e-6;)
            a += t[n - 1 - in++], last = a;
        qsort(w, (size_t)k, sizeof *w, larger);
        const int slow = k / 100 ? k / 100 : 1;
        for (int i = 0; i < slow; i++)
            s += w[i];
        const double want = 1000.0 * slow / s, got = prf_low(&M), rate = 1000.0 * in / last;
        worst = fmax(worst, fabs(got / want - 1));
        CHECK(fabs(got / want - 1) < 0.001, "round %d: 1%% low %g, want %g (%d of %d)", round, got, want, slow, k);
        CHECK(fabs(prf_rate(&M, 1000) / rate - 1) < 0.002, "round %d: rate %g, want %g", round, (double)prf_rate(&M, 1000), rate);
    }
    /* which view */
    CHECK(prf_level(0, 0, 1) == PRF_OFF && prf_level(1, 0, 0) == PRF_FPS && prf_level(2, 1, 0) == PRF_ALL, "the game's own");
    CHECK(prf_level(0, PRF_FPS, 0) == PRF_FPS && prf_level(1, PRF_ALL, 0) == PRF_ALL, "the app's switch for all games");
    CHECK(prf_level(3, 0, 0) == PRF_OFF && prf_level(3, 0, 1) == PRF_ALL && prf_level(3, PRF_FPS, 0) == PRF_FPS, "a controller turned over");
    CHECK(!prf_everywhere(0, 'f') && prf_everywhere(1, 'f') == PRF_FPS && prf_everywhere(1, 'r') == PRF_ALL && prf_everywhere(1, 0) == PRF_ALL, "the app's file");
    /* a controller turned over: about its own length, for 0.6 s, not for a flick, and back */
    prf_turn T = {{0}, {0}};
    const float upright[4] = {0, 0, 0, 1}, over[4] = {0, 0, 1, 0}, aside[4] = {0, 0, 0.7071f, 0.7071f}, back[4] = {0, 0, 0.8660f, 0.5f};
    CHECK(!prf_turned(&T, 1, 1, over, 1000000) && !prf_turned(&T, 1, 1, over, 1500000) && !prf_turned(&T, 1, 1, aside, 1550000), "0.5 s: not yet");
    CHECK(!prf_turned(&T, 1, 1, over, 2000000) && prf_turned(&T, 1, 1, over, 2600000), "0.6 s");
    CHECK(prf_turned(&T, 0, 1, upright, 2700000) && prf_turned(&T, 1, 1, back, 2700000), "the other hand, and 120 degrees: still");
    CHECK(!prf_turned(&T, 1, 1, aside, 2800000), "turned back");
    prf_turned(&T, 1, 1, over, 3000000), prf_turned(&T, 1, 1, over, 3700000);
    CHECK(!prf_turned(&T, 1, 0, over, 3800000), "switched off");
    CHECK(prf_sane(63, 10, 120) == 63 && !prf_sane(52000000000L, 500, 6000) && !prf_sane(-4, 10, 120), "nonsense from a sensor isn't shown");

    /* every text at its longest, inside its column; the picture inside its box */
    prf_numbers big = {.real = 120, .made = 120, .shown = 120, .low = 120, .hz = 120, .gpu_game = 188.8f, .gpu_ours = 88.8f, .cpu_game = 888.8f,
                       .game_w = 8888, .game_h = 8888, .out_w = 8888, .out_h = 8888,
                       .sense = {.cpu_c = 108, .gpu_c = 108, .mhz = 3800, .watts = 388, .fan = 100}};
    memset(big.bar, 254, sizeof big.bar);
    prf_cell c[10];
    const int n = prf_cells(&big, PRF_ALL, c);
    CHECK(n == 10, "all ten (%d)", n);
    for (int i = 0; i < n; i++)
        CHECK(vrm_text_width(&vrm_small, c[i].name, vrm_len(c[i].name)) + 8 + vrm_text_width(&vrm_small, c[i].v.s, c[i].v.n) <= 212, "%s %s fits", c[i].name, c[i].v.s);
    CHECK(prf_height(&big, PRF_ALL, n) <= PRF_H, "high at most %d (%d)", PRF_H, prf_height(&big, PRF_ALL, n));
    for (int level = PRF_FPS; level <= PRF_ALL; level++)
        for (int k = 0; k < 2; k++) {
            prf_numbers v = k ? big : everyday();
            memset(px, 0x55, sizeof px);
            const int h = prf_draw(&v, level, px, PRF_W), rows = prf_height(&v, level, prf_cells(&v, level, c));
            int out = 0, ink = 0, edge = 0;
            for (int y = 0; y < PRF_H; y++)
                for (int x = 0; x < PRF_W; x++) {
                    const uint8_t *q = px + (y * PRF_W + x) * 4;
                    out += y >= h && (q[0] || q[1] || q[2] || q[3]);
                    ink += y < h && q[1] > 200;
                    edge += y < h && (x < 16 || x >= PRF_W - 16) && q[1] > 60;
                }
            CHECK(h == rows && !out && ink > 300 && !edge, "level %d: %d rows (%d), %d below them, %d lit, %d at the sides", level, h, rows, out, ink, edge);
        }
    /* nothing measured: only what is known is said */
    prf_numbers bare = {.real = 60, .shown = 60, .low = 55, .hz = 120, .gpu_game = -1, .gpu_ours = -1, .cpu_game = -1};
    CHECK(prf_cells(&bare, PRF_ALL, c) == 1 && !strcmp(c[0].v.s, "60 / 120 Hz") && prf_height(&bare, PRF_ALL, 1) == 126 + 27 + 8, "one line (%s)", c[0].v.s);
    /* made pictures asked for and off this run (707: Frame generation 2x, no room for its buffers): the view says so */
    prf_numbers off = bare;
    off.made_off = "off: memory";
    CHECK(prf_cells(&off, PRF_ALL, c) == 2 && !strcmp(c[1].name, "Made") && !strcmp(c[1].v.s, "off: memory") &&
              vrm_text_width(&vrm_small, c[1].name, vrm_len(c[1].name)) + 8 + vrm_text_width(&vrm_small, c[1].v.s, c[1].v.n) <= 212,
          "made pictures off: %s %s", c[1].name, c[1].v.s);
    off.made = 60;
    CHECK(prf_cells(&off, PRF_ALL, c) == 2 && !strcmp(c[1].v.s, "60"), "made pictures running: their number (%s)", c[1].v.s);
    CHECK(prf_cells(&off, PRF_FPS, c) == 0, "frame rate only: no cells");
    char strip[64];
    prf_strip(&big, strip);
    CHECK(strlen(strip) < 63 && vrm_text_width(&vrm_small, strip, vrm_len(strip)) <= VRM_W - 60, "the menu's line fits: %s", strip);
    prf_numbers day = everyday();
    prf_strip(&day, strip);
    CHECK(!strcmp(strip, "72 fps    1% low 58    Game 8.2 ms    Ghost VR 1.1 ms"), "%s", strip);

    /* the place: the four corners as each eye sees them */
    for (int eye = 0; eye < 2; eye++) {
        float row[3][4];
        const float ex = eye ? 0.032f : -0.032f, w = PRF_W * PRF_M_PER_PX, h = 200 * PRF_M_PER_PX;
        prf_rows(ex, 200, row);
        for (int i = 0; i < 4; i++) {
            const float X = (i & 1 ? 0.5f : -0.5f) * w, Y = -PRF_LOW_M - (i & 2 ? h : 0), tx = (X - ex) / PRF_AWAY_M, ty = -Y / PRF_AWAY_M;
            const float d = row[2][0] * tx + row[2][1] * ty + row[2][2], u = (row[0][0] * tx + row[0][1] * ty + row[0][2]) / d,
                        v = (row[1][0] * tx + row[1][1] * ty + row[1][2]) / d;
            CHECK(fabsf(u - (float)(i & 1)) < 1e-4f && fabsf(v - (float)(i >> 1)) < 1e-4f, "eye %d corner %d: %g %g", eye, i, u, v);
        }
    }
    printf("test_perf: %d ok, %d failed (1%% low within %.3f%% of a sorted list)\n", checks - failures, failures, worst * 100);
    return failures != 0;
}
