/* SPDX-License-Identifier: GPL-3.0-or-later
 * core/comfort.h: its angles against libm, turning in steps and smoothly with the stick taken from the game, turning
 * round, looking further without a jump at the back, the blinders' easing and cone, and the presets. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "comfort.h"

static int failed, checks;
static void expect(const char *what, int ok)
{
    checks++;
    if (!ok)
        failed++, printf("FAIL %s\n", what);
}
static const double R = 3.14159265358979 / 180;

static float v[VRSET_N];
static comfort c;
static uint64_t now = 1000000;
static void begin(void) { vrset_defaults(v), memset(&c, 0, sizeof c), now += 5000000; }

/* frames at 90 Hz with the right stick here; back: how far it turned, and what of the stick the game had last */
static float game[2];
static float hold(int kind, float x, float y, int frames)
{
    float sum = 0;
    for (int i = 0; i < frames; i++) {
        now += 11111;
        game[0] = x, game[1] = y;
        cmf_right(&c, v, kind, game, now);
        sum += cmf_turn(&c, v, now);
    }
    return sum;
}

/* a head at `at` with a yaw, as poses counted from (pos, q) */
static void seen(const float pos[3], const float q[4], const float at[3], float yaw, float out[3], float *out_yaw)
{
    const float a = cmf_yaw(q);
    const double s = sin(-a * R), k = cos(-a * R), x = at[0] - pos[0], z = at[2] - pos[2];
    out[0] = (float)(x * k + z * s), out[1] = at[1] - pos[1], out[2] = (float)(-x * s + z * k);
    *out_yaw = cmf_wrap(yaw - a);
}

int main(void)
{
    /* the angles */
    double worst_sc = 0, worst_at = 0, worst_tan = 0;
    for (int i = -3600; i <= 3600; i++) {
        float s, k;
        const float d = (float)i / 10;
        cmf_sincos(d, &s, &k);
        worst_sc = fmax(worst_sc, fmax(fabs(s - sin(d * R)), fabs(k - cos(d * R))));
        const double a = atan2(sin(d * R), cos(d * R)) / R;
        double off = fabs(cmf_atan2((float)sin(d * R) * 3, (float)cos(d * R) * 3) - a);
        worst_at = fmax(worst_at, fmin(off, 360 - off));
        if (fabsf(d) < 80)
            worst_tan = fmax(worst_tan, fabs(cmf_tan(d) - tan(d * R)) / (1 + fabs(tan(d * R))));
    }
    expect("sine and cosine to 1e-5", worst_sc < 1e-5);
    expect("the angle of a direction to 0.005 degrees", worst_at < 0.005);
    expect("tangents to 1e-4", worst_tan < 1e-4);

    /* turning about the head: it stays where it is, its yaw changes by the turn */
    {
        float pos[3] = {0.4f, 1.1f, -0.7f}, q[4] = {0, 0, 0, 1}, total = 0;
        const float at[3] = {-0.3f, 1.6f, 0.9f};
        float was[3], is[3], y0, y1, worst = 0, off = 0;
        seen(pos, q, at, 12, was, &y0);
        for (int i = 0; i < 20000; i++) { /* three minutes of smooth turning */
            const float step = i % 7 ? 1.3f : -0.4f;
            cmf_turn_about(pos, q, at, step), total += step;
            total = cmf_wrap(total);
            seen(pos, q, at, 12, is, &y1);
            for (int k = 0; k < 3; k++)
                worst = fmaxf(worst, fabsf(is[k] - was[k]));
            off = fmaxf(off, fabsf(cmf_wrap(y1 - y0 - total)));
        }
        expect("the player stays on the spot over 20000 turns (2 mm)", worst < 0.002f);
        expect("and has turned as far as asked (0.2 degrees over 14 turns round)", off < 0.2f);
        expect("the origin's height is left alone", pos[1] == 1.1f);
        const float n = q[1] * q[1] + q[3] * q[3];
        expect("still a unit quaternion about up", fabsf(n - 1) < 1e-5f && q[0] == 0 && q[2] == 0);
        float p2[3] = {0, 0, 0}, q2[4] = {0, 0, 0, 1};
        const float here[3] = {0, 0, 0};
        cmf_turn_about(p2, q2, here, 90); /* to the left: in the game the player faces its left (-x), still seeing what was ahead */
        float ahead[3] = {0, 0, -1}, o[3], y;
        seen(p2, q2, ahead, 0, o, &y);
        expect("left is left", o[0] < -0.999f && fabsf(o[2]) < 1e-3f && fabsf(y - 90) < 0.01f);
    }
    {
        const float down[4] = {-0.7071068f, 0, 0, 0.7071068f}; /* straight down, turned by nothing */
        expect("looking straight down isn't a turn", fabsf(cmf_yaw(down)) < 0.01f);
    }

    /* nothing chosen */
    begin();
    expect("off: no turn, and the game has its stick", hold(CMF_SENSE, 1, -1, 90) == 0 && game[0] == 1 && game[1] == -1);
    expect("off: no blinders", cmf_blind(&c, v, now) == 0);

    /* in steps */
    begin(), v[VRSET_TURN] = 1;
    expect("a stick already over when it is switched on turns nothing", hold(CMF_PAD, 1, 0, 30) == 0);
    hold(CMF_PAD, 0, 0, 2);
    expect("a push to the right: one step of 30 degrees, however long it's held", fabsf(hold(CMF_PAD, 1, 0, 200) + 30) < 1e-4f);
    expect("the game gets none of it", game[0] == 0);
    expect("half back isn't rest", hold(CMF_PAD, 0.5f, 0, 20) == 0 && hold(CMF_PAD, 1, 0, 20) == 0);
    hold(CMF_PAD, 0.1f, 0, 2);
    expect("to the left", fabsf(hold(CMF_PAD, -0.9f, 0.2f, 3) - 30) < 1e-4f);
    hold(CMF_PAD, 0, 0, 2);
    expect("ahead is the game's (teleport, scrolling)", hold(CMF_PAD, 0.75f, 0.9f, 20) == 0 && game[1] == 0.9f);
    hold(CMF_PAD, 0, 0, 2), v[VRSET_TURNSTEP] = 45;
    expect("the step the player picked", fabsf(hold(CMF_SENSE, -1, 0, 5) - 45) < 1e-4f);
    expect("down still reaches the game", hold(CMF_SENSE, 0, -1, 20) == 0 && game[1] == -1);
    /* two controllers at once: one at rest doesn't hold the other back */
    begin(), v[VRSET_TURN] = 1;
    float sum = 0;
    for (int i = 0; i < 60; i++) {
        float still[2] = {0, 0};
        cmf_right(&c, v, CMF_SENSE, still, now);
        sum += hold(CMF_PAD, i < 5 ? 0 : 1, 0, 1);
    }
    expect("the DualSense turns while the Sense pair rests", fabsf(sum + 30) < 1e-4f);
    float gone = 0;
    for (int i = 0; i < 100; i++)
        now += 11111, gone += cmf_turn(&c, v, now);
    expect("a controller that isn't read any more is at rest", gone == 0);

    /* smoothly */
    begin(), v[VRSET_TURN] = 2;
    hold(CMF_PAD, 0, 0, 2);
    const float second = hold(CMF_PAD, 1, 0, 90);
    expect("smooth: 90 degrees to the right in a second", fabsf(second + 90) < 1.5f);
    const float slow = hold(CMF_PAD, 0.5f, 0, 90);
    expect("slower with less of a push", slow < -10 && slow > -45);
    expect("a resting stick's wobble is nothing", hold(CMF_PAD, 0.15f, 0.1f, 90) == 0);
    expect("nor is the drift of a push ahead", hold(CMF_PAD, 0.3f, 0.95f, 90) == 0);
    now += 3000000; /* the game loads */
    expect("a pause isn't made up for", fabsf(hold(CMF_PAD, 1, 0, 1)) < 5);

    /* round */
    begin(), v[VRSET_TURNBACK] = 1;
    hold(CMF_SENSE, 0, 0, 2);
    expect("down: round, once", fabsf(hold(CMF_SENSE, 0, -1, 90) - 180) < 1e-4f && game[1] == 0);
    expect("sideways is the game's then", hold(CMF_SENSE, 1, 0, 5) == 0 && game[0] == 1);
    hold(CMF_SENSE, 0, 0, 2);
    expect("a corner isn't down", hold(CMF_SENSE, 0.8f, -0.85f, 20) == 0);

    /* further than the neck goes */
    expect("off: nothing on top", cmf_neck(1, 70) == 0);
    expect("twice as far", fabsf(cmf_neck(2, 45) - 45) < 1e-4f && fabsf(cmf_neck(1.5f, -60) + 30) < 1e-4f);
    float jump = 0, prev = cmf_neck(2, -180);
    for (int i = -1800; i <= 1800; i++) {
        const float n = cmf_neck(2, (float)i / 10);
        jump = fmaxf(jump, fabsf(n - prev)), prev = n;
    }
    expect("no jump all the way round", jump < 0.2f && cmf_neck(2, 180) == 0 && cmf_neck(2, -180) == 0);

    /* blinders */
    begin(), v[VRSET_BLINDERS] = 0.6f;
    float l[2] = {0, 1}, b = 0, cone[2];
    for (int i = 0; i < 4; i++)
        now += 11111, cmf_left(&c, CMF_SENSE, l, now), b = cmf_blind(&c, v, now);
    expect("walking: they close, not at once", b > 0.1f && b < 0.6f);
    for (int i = 0; i < 20; i++)
        now += 11111, cmf_left(&c, CMF_SENSE, l, now), b = cmf_blind(&c, v, now);
    expect("closed within a quarter of a second", b == 1);
    l[1] = 0;
    for (int i = 0; i < 40; i++)
        now += 11111, cmf_left(&c, CMF_SENSE, l, now), b = cmf_blind(&c, v, now);
    expect("open again after the stick comes to rest", b == 0);
    v[VRSET_TURN] = 1;
    hold(CMF_PAD, 0, 0, 2), hold(CMF_PAD, -1, 0, 1), hold(CMF_PAD, 0, 0, 1);
    for (int i = 0; i < 10; i++)
        now += 11111, b = cmf_blind(&c, v, now);
    expect("a step closes them for a moment too", b > 0.5f);
    cmf_cone(0.6f, 0, cone);
    expect("open: no cone at all", cone[0] == 0 && cone[1] == 0);
    cmf_cone(0.6f, 1, cone);
    expect("medium: clear to 34 degrees, black from 45", fabs(cone[0] - tan(34 * R)) < 1e-3 && fabs(1 / cone[1] + cone[0] - tan(45 * R)) < 1e-3);
    float last = 100;
    int closing = 1;
    for (int i = 1; i <= 100; i++) {
        cmf_cone(1, (float)i / 100, cone);
        closing &= cone[0] < last && cone[1] > 0, last = cone[0];
    }
    expect("the cone narrows all the way, from outside the view", closing && fabs(last - tan(22 * R)) < 1e-3);
    cmf_cone(1, 0.01f, cone);
    expect("it starts past PS VR2's edges", cone[0] > 1.9f);

    /* the presets */
    vrset_defaults(v);
    const vrset_preset_list *list = vrset_presets_of(VRP_COMFORT);
    expect("the defaults are the first preset", vrset_preset(list, v) == 0 && !cmf_wants_turn(v));
    for (int p = 0; p < VRSET_PRESET_N; p++) {
        vrset_preset_set(list, v, p);
        expect("a preset is found again", vrset_preset(list, v) == p);
        for (int i = 0; i < list->sets; i++)
            expect("and is inside every setting's range", v[list->ids[i]] == vrset_clamp(list->ids[i], v[list->ids[i]]));
    }
    v[VRSET_TURNSTEP] = 15;
    expect("a mix of one's own is none", vrset_preset(list, v) == -1);
    vrset_preset_set(list, v, 0);
    float d[VRSET_N];
    vrset_defaults(d);
    expect("back to the first is back to the defaults", !memcmp(v, d, sizeof v));

    if (failed) {
        printf("test_comfort: %d of %d FAILED\n", failed, checks);
        return 1;
    }
    printf("test_comfort: %d ok\n", checks);
    return 0;
}
