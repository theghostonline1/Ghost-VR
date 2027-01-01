/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * What the upscaler decides without a GPU (pc/upscale/up_plan.h, core/upscale.h): the sharp part's place and size, the eye
 * a picture belongs to, the exposure, and which back end draws. */
#include <stdio.h>
#include <stdlib.h>

#include "../../core/upscale.h"
#include "../../core/vrset.h"
#include "../../pc/upscale/up_plan.h"

static int failed;
#define CHECK(ok, ...)                                                                                                                   \
    do {                                                                                                                                 \
        if (!(ok))                                                                                                                       \
            failed++, printf("FAIL %s:%d: ", __FILE__, __LINE__), printf(__VA_ARGS__), printf("\n");                                     \
    } while (0)

static void parts_fit(void)
{
    static const int32_t sizes[][2] = {{1000, 1500}, {1696, 3392}, {1140, 1938}, {2000, 2000}, {667, 1000}, {1131, 3392}, {801, 1335}, {64, 128}};
    static const float shares[] = {0.3f, 0.4f, 0.5f, 0.55f, 0.65f};
    for (size_t z = 0; z < sizeof sizes / sizeof *sizes; z++)
        for (size_t h = 0; h < 5; h++)
            for (int at = -20; at <= 120; at++) {
                const int32_t in = sizes[z][0], out = sizes[z][1];
                const double s = (double)out / in;
                const up_axis a = up_axis_for(in, out, (float)at / 100, shares[h], -1);
                CHECK(a.in0 >= 0 && a.in_n > 0 && a.in0 + a.in_n <= in && a.out0 >= 0 && a.out0 + a.out_n <= out, "%d->%d at %d: %d+%d, %d+%d", in, out, at, a.in0, a.in_n, a.out0, a.out_n);
                CHECK(a.in_n >= in * shares[h] - 1, "%d->%d: %d is under its share", in, out, a.in_n);
                CHECK(fabs(a.out0 / s - a.in0 - a.slip) < 1e-3 && fabsf(a.slip) < 0.51f, "the grids meet: %f", (double)a.slip);
                CHECK(fabs((double)a.out_n / a.in_n - s) < s * 0.02, "the part keeps the scale: %f for %f", (double)a.out_n / a.in_n, s);
                const double mid = (a.in0 + a.in_n * 0.5) / in, want = at / 100.0;
                if (want > 0.4 && want < 0.6 && a.in_n < in)
                    CHECK(fabs(mid - want) < 14.0 / in, "it lies where the eyes look: %f for %f", mid, want);
            }
    CHECK(up_step(1000, 1500) == 2 && up_step(1696, 3392) == 1 && up_step(1140, 1938) == 10 && up_step(667, 1000) == 2, "steps");
    /* a tremble doesn't move it, a look elsewhere does */
    const up_axis a = up_axis_for(1696, 3392, 0.5f, 0.4f, -1);
    CHECK(up_axis_for(1696, 3392, 0.52f, 0.4f, a.in0).in0 == a.in0, "a tremble moved it");
    CHECK(up_axis_for(1696, 3392, 0.58f, 0.4f, a.in0).in0 > a.in0 + 100, "it didn't follow");
}

static void parts_kinds(void)
{
    const float at[2][2] = {{0.6f, 0.5f}, {0.4f, 0.5f}};
    const float aspect = 3392.0f / 3456.0f;
    int32_t in[2] = {1696, 1728}, out[2] = {3392, 3456};
    up_parts l = up_parts_for(in, out, at, 0.4f, aspect, 0, NULL), r = up_parts_for(in, out, at, 0.4f, aspect, 1, NULL), both = up_parts_for(in, out, at, 0.4f, aspect, -1, NULL);
    CHECK(l.n == 1 && r.n == 1 && l.x[0].in0 > r.x[0].in0 + 200 && l.y[0].in0 == r.y[0].in0, "each eye's own place: %d %d", l.x[0].in0, r.x[0].in0);
    CHECK(both.n == 1 && both.x[0].in0 <= r.x[0].in0 + 1 && both.x[0].in0 + both.x[0].in_n >= l.x[0].in0 + l.x[0].in_n - 1, "an eye not known yet has both places in its part");
    const int32_t pin[2] = {3392, 1728}, pout[2] = {6784, 3456};
    up_parts p = up_parts_for(pin, pout, at, 0.4f, aspect, -1, NULL);
    CHECK(p.n == 2 && p.x[0].in0 == l.x[0].in0 && p.x[1].in0 == 1696 + r.x[0].in0 && p.x[0].in0 + p.x[0].in_n <= 1696 && p.x[1].out0 >= 3392, "side by side: a part in each half");
    const int32_t sin[2] = {1280, 720}, sout[2] = {1920, 1080}, min[2] = {256, 1024}, mout[2] = {512, 2048};
    CHECK(up_parts_for(sin, sout, at, 0.4f, aspect, -1, NULL).n == 0, "a flat screen isn't an eye's picture");
    CHECK(up_parts_for(min, mout, at, 0.4f, aspect, -1, NULL).n == 0, "nor a mirror");
    CHECK(up_parts_for(in, out, at, 0.0f, aspect, 0, NULL).n == 0 && up_parts_for(in, out, at, 1.0f, aspect, 0, NULL).n == 0 && up_parts_for(in, out, at, 0.4f, 0.0f, 0, NULL).n == 0, "no share, all of it, or no eyes: no part");
}

static float row_cells[UP_CELLS];
static const float *cells_at(int shift, int flat)
{
    for (int y = 0; y < UP_CELLS_Y; y++)
        for (int x = 0; x < UP_CELLS_X; x++) {
            const int w = x - shift; /* the scene lies `shift` cells further right */
            row_cells[y * UP_CELLS_X + x] = flat ? 0.4f : 0.4f + 0.2f * (float)sin(w * 0.31 + y) + 0.15f * (float)sin(w * 0.83 + 2.0 * y);
        }
    return row_cells;
}
static void eyes(void)
{
    up_eyes e;
    memset(&e, 0, sizeof e);
    const int l = 1, r = 2, mirror = 3;
    for (int f = 0; f < 4; f++) {
        up_eyes_saw(&e, &l, cells_at(f + 6, 0));
        CHECK(f || up_eyes_which(&e, &l) == -1, "nothing is sure after one picture");
        up_eyes_saw(&e, &r, cells_at(f - 6, 0));
    }
    CHECK(up_eyes_which(&e, &l) == 0 && up_eyes_which(&e, &r) == 1, "left and right told apart: %d %d", up_eyes_which(&e, &l), up_eyes_which(&e, &r));
    for (int f = 0; f < 20; f++)
        up_eyes_saw(&e, &l, cells_at(0, 1)), up_eyes_saw(&e, &r, cells_at(0, 1));
    CHECK(up_eyes_which(&e, &l) == 0 && up_eyes_which(&e, &r) == 1, "a black screen changes nothing");
    up_eyes_gone(&e, &r);
    up_eyes_saw(&e, &r, cells_at(-6, 0));
    CHECK(up_eyes_which(&e, &r) == -1, "a new context under an old address starts anew");
    up_eyes one;
    memset(&one, 0, sizeof one);
    for (int f = 0; f < 10; f++)
        up_eyes_saw(&one, &mirror, cells_at(f & 1 ? 6 : -6, 0));
    CHECK(up_eyes_which(&one, &mirror) == -1, "one context for both eyes stays unknown");
    static const int many[12];
    for (int i = 0; i < 12; i++)
        up_eyes_saw(&one, &many[i], cells_at(i & 1 ? 6 : -6, 0)); /* more than it has room for: nothing breaks */
    CHECK(up_eyes_which(&one, &many[11]) == -1, "no room: not known");
}

static void expose(void)
{
    static float c[UP_CELLS];
    for (float level = 1e-3f; level < 2e5f; level *= 10) {
        float now = 1.0f;
        for (int f = 0; f < 4; f++) {
            for (int i = 0; i < UP_CELLS; i++)
                c[i] = level * now / (1 + level * now);
            now = up_expose(c, now, now);
        }
        const float seen = level * now;
        CHECK(now > 0 && now <= 1.0f && seen <= 1.5f, "a game at %g is drawn at %g, exposure %g", (double)level, (double)seen, (double)now);
        CHECK(level > 1.0f || now == 1.0f, "an ordinary game keeps its own: %g", (double)now);
        for (int i = 0; i < UP_CELLS; i++)
            c[i] = level * now * 1.5f / (1 + level * now * 1.5f);
        if (level <= 0.5f)
            CHECK(up_expose(c, now, now) == now, "a little brighter moves nothing");
    }
}

static void choose(void)
{
    const uint32_t f4 = 1u << UP_FSR4, f3 = 1u << UP_FSR3, dl = 1u << UP_DLSS, qs = 1u << UP_QSSR;
    CHECK(up_choose(0, f4 | f3, 0) == UP_FSR4 && up_choose(0, f3, 0) == UP_FSR3 && up_choose(0, 0, 0) == UP_LIGHT && up_choose(0, f4 | dl, 0) == UP_FSR4, "the best there is");
    CHECK(up_choose(0, f4 | f3 | qs, 0) == UP_FSR4 && up_choose(0, f3 | qs, 0) == UP_FSR3 && up_choose(0, qs, 0) == UP_LIGHT && up_choose(3, f4 | qs, 0) == UP_FSR4 && up_choose(1, qs, 0) == UP_LIGHT,
          "QSSR only for who picks it");
    CHECK(up_choose(3, f4 | dl, 0) == UP_DLSS && up_choose(2, f4 | f3, 0) == UP_FSR3, "the player's pick");
    CHECK(up_choose(3, f4 | f3, 0) == UP_FSR4, "a pick that isn't there: the best one");
    CHECK(up_choose(1, f4 | f3, f4) == UP_FSR3 && up_choose(1, f4 | f3, f4 | f3) == UP_LIGHT, "one that failed isn't asked again");
    CHECK(up_choose(4, f4 | f3 | dl | qs, 0) == UP_LIGHT, "light on purpose");
    CHECK(up_choose(5, f4 | qs, 0) == UP_QSSR && up_choose(5, f4, 0) == UP_FSR4 && up_choose(1, f4 | qs, 0) == UP_FSR4, "QSSR as a pick, and FSR 4 beside it");
    CHECK(up_fits(UP_QSSR, (const int32_t[2]){1920, 1080}, (const int32_t[2]){3840, 2160}) && up_fits(UP_QSSR, (const int32_t[2]){1813, 1850}, (const int32_t[2]){2720, 2776}) &&
          up_fits(UP_QSSR, (const int32_t[2]){2720, 1388}, (const int32_t[2]){5440, 2776}) && !up_fits(UP_QSSR, (const int32_t[2]){2200, 2244}, (const int32_t[2]){2720, 2776}) &&
          !up_fits(UP_QSSR, (const int32_t[2]){300, 300}, (const int32_t[2]){1600, 1504}) && !up_fits(UP_QSSR, (const int32_t[2]){1000, 1000}, (const int32_t[2]){900, 1000}) &&
          up_fits(UP_FSR4, (const int32_t[2]){3000, 3000}, (const int32_t[2]){6000, 6000}), "the sizes QSSR draws");
    static const uint32_t sizes[][4] = {{3840, 2160, 3840, 2160}, {1920, 1080, 1920, 1080}, {1603, 1661, 1608, 1664}, {2720, 2776, 2120, 2160},
                                        {5440, 2776, 3840, 1960}, {4096, 2160, 3840, 2024}, {3841, 100, 3840, 96}, {1, 1, 8, 8}};
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        uint32_t drawn[2];
        qssr_size(sizes[i], drawn);
        CHECK(drawn[0] == sizes[i][2] && drawn[1] == sizes[i][3], "%ux%u is drawn at %ux%u", sizes[i][0], sizes[i][1], drawn[0], drawn[1]);
    }
    CHECK(up_picked(-1) == -1 && up_picked(6) == -1 && up_choose(99, f3, 0) == UP_FSR3, "a pick from nowhere");
    /* the settings list and up_picked() say the same */
    const vrset_def *d = vrset_defs;
    CHECK(d[VRSET_UPSCALER].lo == 0 && d[VRSET_UPSCALER].hi == 5 && d[VRSET_UPWHERE].hi == UP_WHOLE && d[VRSET_UPPART].hi == 2, "the settings go as far as the lists");
    for (int w = 0; w < 2; w++)
        CHECK(up_share(w, 1) < up_share(w, 0) && up_share(w, 0) < up_share(w, 2) && up_share(w, 9) == up_share(w, 0), "sizes");
    CHECK(up_share(UP_MIDDLE, 0) > up_share(UP_EYES, 0), "the middle is bigger");
    double sum = 0;
    for (int i = 1; i <= 32; i++)
        sum += up_halton(i, 2);
    CHECK(fabs(sum / 32 - 0.5) < 0.03 && up_halton(1, 2) == 0.5f && fabsf(up_halton(1, 3) - 1 / 3.0f) < 1e-6f, "Halton");
}

int main(void)
{
    parts_fit();
    parts_kinds();
    eyes();
    expose();
    choose();
    printf(failed ? "test_upscale_plan: %d failed\n" : "test_upscale_plan: all ok\n", failed);
    return failed != 0;
}
