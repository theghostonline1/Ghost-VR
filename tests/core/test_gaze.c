/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * core/gaze.h on made-up eyes: scatter at rest, saccades, slow drifts, blinks, the tracker lost and back, and the cone
 * look.h look_area draws from it. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gaze.h"
#include "look.h"

static int failed;
#define CHECK(ok, ...) do { if (!(ok)) { failed++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static float rnd(void) { return (float)(rand() % 20001) / 10000.0f - 1.0f; }
static float scatter(void) { return (rnd() + rnd() + rnd()) * 0.03f; } /* an sd of about 0.03 of tangent */
#define FRAME 11111

/* the share at an angle (degrees) to the right of tangents (gx, gy)'s cone */
static float share(const float c[4], float deg_x, float deg_y)
{
    return look_area(tanf(deg_x * 0.0174533f), tanf(deg_y * 0.0174533f), c[0], c[1], c[2], c[3]);
}

int main(void)
{
    gaze_state g;
    float c[4], t[2];
    uint64_t now = 1000000;
    memset(&g, 0, sizeof g);

    /* never tracked: the middle, wider */
    gaze_step(&g, 0, now);
    gaze_cone(c, 1, 20, &g, 0);
    CHECK(share(c, 0, 0) == 1 && share(c, 27, 0) > 0.99f && share(c, 35, 0) == 0, "not tracked: the middle, 8 degrees wider");
    gaze_cone(c, 1, 20, 0, 0);
    CHECK(share(c, 27, 0) > 0.99f && share(c, 35, 0) == 0, "no tracker at all: the same");

    /* a look held: the area stays put through the tracker's scatter */
    float worst = 0;
    for (int i = 0; i < 900; i++) {
        t[0] = 0.2f + scatter(), t[1] = -0.1f + scatter();
        gaze_step(&g, t, now += FRAME);
        if (i > 180) {
            const float e = hypotf(g.at[0] - 0.2f, g.at[1] + 0.1f);
            worst = e > worst ? e : worst;
        }
    }
    printf("  a look held with scatter: the area strays %.3f of tangent (%.1f degrees) at most\n", (double)worst, (double)worst * 55);
    CHECK(worst < 0.05f, "the area moves %f with the scatter", (double)worst);
    CHECK(g.follow == 1, "on the gaze");
    gaze_cone(c, 1, 20, &g, 0);
    const float gx = atanf(0.2f) * 57.29578f, gy = atanf(-0.1f) * 57.29578f;
    CHECK(share(c, gx, gy) == 1 && share(c, gx + 15, gy) == 1 && share(c, gx + 30, gy) == 0 && share(c, gx - 30, gy) == 0, "the cone is around the gaze");
    gaze_cone(c, 1, 20, &g, 1);
    CHECK(share(c, gx, -gy + 18) == 1 && share(c, gx, -gy + 30) == 0, "the same with tangents running down");

    /* a saccade: there in its first frame */
    t[0] = -0.4f, t[1] = 0.2f;
    gaze_step(&g, t, now += FRAME);
    CHECK(g.at[0] == t[0] && g.at[1] == t[1], "a saccade is followed at once");

    /* a drift of 0.35 of tangent a second (a look held while the head turns): smooth and close behind */
    float lag = 0, step = 0, was = g.at[0];
    for (int i = 0; i < 180; i++) {
        t[0] = -0.4f + 0.35f * (float)i * 0.011111f + scatter() * 0.3f, t[1] = 0.2f;
        gaze_step(&g, t, now += FRAME);
        const float d = fabsf(g.at[0] - (-0.4f + 0.35f * (float)i * 0.011111f));
        lag = i > 30 && d > lag ? d : lag, step = fabsf(g.at[0] - was) > step ? fabsf(g.at[0] - was) : step, was = g.at[0];
    }
    printf("  a drift of 19 degrees a second: at most %.3f of tangent behind, steps under %.3f\n", (double)lag, (double)step);
    CHECK(lag < 0.13f && step < 0.12f, "a drift followed: %f behind, steps %f", (double)lag, (double)step);

    /* a blink of 250 ms: nothing moves */
    const float x = g.at[0];
    for (int i = 0; i < 22; i++)
        gaze_step(&g, 0, now += FRAME);
    CHECK(g.follow == 1 && g.at[0] == x, "a blink holds the area");
    t[0] = x + 0.01f;
    gaze_step(&g, t, now += FRAME);

    /* lost: to the middle without a jump, then back on the gaze */
    float biggest = 0, middle = x;
    for (int i = 0; i < 120; i++) {
        gaze_step(&g, 0, now += FRAME);
        gaze_cone(c, 1, 20, &g, 0);
        const float m = c[0] / c[2];
        biggest = fabsf(m - middle) > biggest ? fabsf(m - middle) : biggest, middle = m;
    }
    CHECK(g.follow == 0 && middle == 0 && share(c, 27, 0) > 0.99f, "lost: the middle of the view, wider");
    CHECK(biggest < 0.03f, "a jump of %f on the way to the middle", (double)biggest);
    t[0] = 0.3f, t[1] = 0;
    int frames = 0;
    while (g.follow < 1 && frames < 100)
        gaze_step(&g, t, now += FRAME), frames++;
    CHECK(frames <= 11 && g.at[0] == 0.3f, "back on the gaze after %d frames", frames);

    /* rubbish samples */
    t[0] = NAN, t[1] = 0;
    gaze_step(&g, t, now += FRAME);
    CHECK(g.at[0] == 0.3f, "a sample that isn't a number is no sample");
    t[0] = 50;
    gaze_step(&g, t, now += FRAME);
    CHECK(g.at[0] == 0.3f, "nor one at the edge of the world");

    /* the whole picture and the middle; every size; the rim */
    gaze_cone(c, 0, 20, &g, 0);
    for (float a = -60; a <= 60; a += 5)
        CHECK(share(c, a, a / 2) == 1, "the whole picture: all of it");
    for (float size = 5; size <= 45; size += 5) {
        gaze_cone(c, 2, size, &g, 0);
        CHECK(share(c, size - 0.3f, 0) > 0.99f && share(c, 0, size + GAZE_RIM + 0.3f) == 0 && share(c, size + 3, 0) > 0.2f && share(c, size + 3, 0) < 0.8f,
              "the middle, %g degrees: %f %f %f", (double)size, (double)share(c, size - 0.3f, 0), (double)share(c, size + 3, 0), (double)share(c, 0, size + GAZE_RIM + 0.3f));
    }
    for (float d = 0; d <= 60; d += 1)
        CHECK(fabsf(gaze_cos(d) - cosf(d * 0.017453293f)) < 2e-6f, "cosine of %g", (double)d);
    /* Hmd2's result: new and valid only */
    uint8_t ask[0x10], r[0x38];
    gaze_last last;
    memset(&last, 0, sizeof last);
    gaze_ask(ask, r, 5);
    CHECK(ask[0] == 0x10 && ask[4] == 5 && r[0] == 0x38 && !gaze_sample(0, r, &last, t), "an empty result is no sample");
    const float d[3] = {0.6f, 0, -0.8f}, behind[3] = {0, 0, 1};
    r[8] = 1, r[0x10] = 1;
    memcpy(r + 0x14, d, 12);
    CHECK(gaze_sample(0, r, &last, t) && fabsf(t[0] - 0.75f) < 1e-6f && t[1] == 0, "a sample's tangents");
    CHECK(!gaze_sample(0, r, &last, t), "the same one again isn't new");
    r[8] = 2;
    CHECK(gaze_sample(0, r, &last, t), "the same direction later is");
    r[8] = 3, r[4] = 1;
    CHECK(!gaze_sample(0, r, &last, t), "a status");
    r[8] = 4, r[4] = 0;
    CHECK(!gaze_sample(-1, r, &last, t), "an error");
    r[8] = 5;
    memcpy(r + 0x14, behind, 12);
    CHECK(!gaze_sample(0, r, &last, t), "eyes that look backwards");
    /* when it may start */
    uint64_t calm = 0, s0 = 50000000;
    CHECK(!gaze_may_start(&calm, 1, 0, s0) && !gaze_may_start(&calm, 1, 0, s0 + 4900000) && gaze_may_start(&calm, 1, 0, s0 + 5000000), "worn for 5 s");
    CHECK(!gaze_may_start(&calm, 0, 0, s0 + 6000000) && !gaze_may_start(&calm, 1, 0, s0 + 7000000) && !gaze_may_start(&calm, 1, 0, s0 + 11000000) &&
              gaze_may_start(&calm, 1, 0, s0 + 12000000), "taken off: from the start again");
    CHECK(!gaze_may_start(&calm, 1, s0 + 11000000, s0 + 13000000) && !gaze_may_start(&calm, 1, s0 + 11000000, s0 + 16000000) &&
              gaze_may_start(&calm, 1, s0 + 11000000, s0 + 21000000), "hand tracking started: 5 s after, 5 s more");
    uint64_t since = 0;
    CHECK(!gaze_never(&since, 1, 0, s0) && !gaze_never(&since, 1, 0, s0 + 29000000) && !gaze_never(&since, 0, 0, s0 + 29500000) &&
              !gaze_never(&since, 1, 0, s0 + 31000000) && !gaze_never(&since, 1, 0, s0 + 60000000) && gaze_never(&since, 1, 0, s0 + 61000000) &&
              !gaze_never(&since, 1, 0, s0 + 99000000), "no samples for 30 s on a head: said once");
    since = 0;
    CHECK(!gaze_never(&since, 1, 1, s0) && !gaze_never(&since, 1, 0, s0 + 99000000), "a sample: never said");
    printf("test_gaze: %d failed\n", failed);
    return failed != 0;
}
