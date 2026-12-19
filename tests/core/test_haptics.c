/* SPDX-License-Identifier: GPL-3.0-or-later
 * core/haptics.h on a simulated clock: when the headset shakes and for how long, the triggers at rest and while the
 * game rumbles, the watchdog, the test of the menu's page, and how often anything is sent. */
#include <stdio.h>
#include <string.h>

#include "haptics.h"

static int failed, checks;
static void expect(const char *what, int ok)
{
    checks++;
    if (!ok)
        failed++, printf("FAIL %s\n", what);
}

static haptics H;
static hap_in I;
static hap_out O;
static uint64_t now;
static int sent[2], lit, most; /* trigger changes, steps with the headset's motor on, its highest level */

/* runs ms of steps, 4 ms apart as the fastest caller */
static void run(int ms)
{
    for (int t = 0; t < ms; t += 4) {
        now += 4000;
        hap_fx was[2] = {O.trigger[0], O.trigger[1]};
        hap_step(&H, &I, now, &O);
        for (int i = 0; i < 2; i++)
            sent[i] += !hap_fx_same(&was[i], &O.trigger[i]);
        lit += O.head > 0;
        most = O.head > most ? O.head : most;
    }
}
static void fresh(hap_in in)
{
    memset(&H, 0, sizeof H), memset(&O, 0, sizeof O);
    I = in, now = 1000000000;
    sent[0] = sent[1] = lit = most = 0;
    run(8);
}
static int fx(int side, uint32_t mode, int a, int b, int c, int d)
{
    const hap_fx f = {mode, {(uint8_t)a, (uint8_t)b, (uint8_t)c, (uint8_t)d}};
    return hap_fx_same(&f, &O.trigger[side]);
}

int main(void)
{
    /* nothing chosen: nothing happens, whatever the game does */
    fresh((hap_in){.force = 0.6f, .sense = 3, .pull = {1, 1}});
    int touched = 0;
    for (int i = 0; i < 400; i++) {
        hap_game(&H, i % HAP_SRCS, (float)(i % 5) / 4, i % 3 ? 0 : 0.1f, now);
        run(8);
        for (int k = 0; k < HAP_SRCS; k++)
            touched += O.motor[k] >= 0;
    }
    expect("everything off: no motor, headset or trigger is ever touched", !touched && !lit && !sent[0] && !sent[1] && fx(0, 0, 0, 0, 0, 0));

    /* the headset's rule */
    const hap_in head = {.head = 1, .force = 0.6f, .sense = 3};
    fresh(head), hap_game(&H, HAP_RIGHT, 1, 0.2f, now), run(300);
    expect("one hand's shot leaves the headset still", !lit);
    fresh(head), hap_game(&H, HAP_RIGHT, 0.8f, 0.2f, now), hap_game(&H, HAP_LEFT, 0.8f, 0.2f, now), run(300);
    expect("both hands hard: it shakes, as long as they do", lit >= 48 && lit <= 51 && most > 15 && !O.head);
    fresh(head), hap_game(&H, HAP_RIGHT, 1, 0.2f, now), hap_game(&H, HAP_LEFT, 0.3f, 0.2f, now), run(300);
    expect("one of them weak: it doesn't", !lit);
    fresh((hap_in){.head = 1, .force = 0.6f}), hap_game(&H, HAP_RIGHT, 1, 0.2f, now), run(300);
    expect("no Sense controller on: one hand's rumble reaches the head, at full strength 25", lit >= 48 && most == HAP_HEAD_MAX);
    fresh(head), hap_game(&H, HAP_LARGE, 1, 0, now), run(300);
    expect("the pad's large motor reaches the head, also beside Sense controllers", O.head == HAP_HEAD_MAX);
    hap_game(&H, HAP_LARGE, 0, 0, now), run(8);
    expect("and lets go with it", !O.head);
    fresh(head), hap_game(&H, HAP_SMALL, 0.8f, 0, now), run(300);
    expect("the small one alone is too fine for the head", !lit);
    fresh(head), hap_game(&H, HAP_LARGE, 0.3f, 0, now), run(5000);
    expect("a road's soft rumble stays in the hands", !lit);
    for (int k = 0; k < 3; k++) {
        static const float s[] = {0.4f, 0.7f, 1};
        static const int at[] = {10, 18, 25};
        fresh((hap_in){.head = s[k], .sense = 3}), hap_game(&H, HAP_LARGE, 1, 0, now), run(40);
        expect("light, medium and strong are 10, 18 and 25", O.head == at[k]);
    }

    /* the 2 s */
    fresh(head), hap_game(&H, HAP_LARGE, 1, 0, now), run(10000);
    expect("a rumble left on: 2 s in the headset, no more", lit >= 499 && lit <= 502 && !O.head);
    hap_game(&H, HAP_LARGE, 1, 0, now), run(1000);
    expect("and not again while it goes on", !O.head);
    hap_game(&H, HAP_LARGE, 0, 0, now), run(20), hap_game(&H, HAP_LARGE, 1, 0, now), run(20);
    expect("the next one shakes again", O.head == HAP_HEAD_MAX);
    fresh(head);
    int changes = 0, before = 0;
    for (int i = 0; i < 400; i++) { /* a rumble trembling by 5% */
        hap_game(&H, HAP_LARGE, i & 1 ? 0.75f : 0.8f, 0, now), run(4);
        changes += O.head != before, before = O.head;
    }
    expect("small changes aren't sent to the headset", changes == 1);

    /* triggers at rest */
    static const struct { int t; float f; hap_fx fx; const char *what; } k_rest[] = {
        {HAP_TRIG_LIGHT, 0.6f, {HAP_FX_FEEDBACK, {2, 2}}, "light, medium: 2 of 8 from a fifth of the way, as Astro Bot's"},
        {HAP_TRIG_GUN, 0.6f, {HAP_FX_WEAPON, {4, 6, 5}}, "gun, medium: the click of the Half-Life: Alyx port"},
        {HAP_TRIG_GUN, 1, {HAP_FX_WEAPON, {4, 6, 8}}, "gun, strong"},
        {HAP_TRIG_GUN, 0.3f, {HAP_FX_WEAPON, {4, 6, 2}}, "gun, light"},
        {HAP_TRIG_BOW, 0.6f, {HAP_FX_SLOPE, {1, 8, 1, 5}}, "bow, medium: harder the further it is drawn"},
        {HAP_TRIG_RUMBLE, 1, {HAP_FX_OFF, {0}}, "rumble only: free while nothing rumbles"},
    };
    for (unsigned i = 0; i < sizeof k_rest / sizeof k_rest[0]; i++) {
        fresh((hap_in){.triggers = k_rest[i].t, .force = k_rest[i].f, .sense = 3}), run(100);
        expect(k_rest[i].what, hap_fx_same(&O.trigger[0], &k_rest[i].fx) && hap_fx_same(&O.trigger[1], &k_rest[i].fx));
    }
    int bad = 0;
    for (int t = 0; t <= HAP_TRIG_RUMBLE; t++)
        for (float f = 0.1f; f <= 1.001f; f += 0.05f) {
            const hap_fx r = hap_rest(t, f);
            bad += r.mode == HAP_FX_WEAPON && (r.p[0] < 2 || r.p[0] > 7 || r.p[1] <= r.p[0] || r.p[1] > 8 || r.p[2] > 8);
            bad += r.mode == HAP_FX_SLOPE && (r.p[0] > 8 || r.p[1] <= r.p[0] || r.p[1] > 9 || r.p[2] < 1 || r.p[2] > 8 || r.p[3] < 1 || r.p[3] > 8);
            bad += r.mode == HAP_FX_FEEDBACK && (r.p[0] > 9 || r.p[1] < 1 || r.p[1] > 8);
        }
    expect("every strength is one libScePad takes", !bad);

    /* shots */
    const hap_in gun = {.triggers = HAP_TRIG_GUN, .force = 0.6f, .sense = 3, .pull = {0, 0.9f}};
    fresh(gun), run(100), sent[0] = sent[1] = 0;
    hap_game(&H, HAP_RIGHT, 1, 0.1f, now), run(8);
    expect("a shot shakes the trigger that is held, 5 of 8", fx(1, HAP_FX_VIBRATION, 1, 5, 30, 0) && fx(0, HAP_FX_WEAPON, 4, 6, 5, 0));
    run(300);
    expect("then it is a gun's trigger again: two sends in all", fx(1, HAP_FX_WEAPON, 4, 6, 5, 0) && sent[1] == 2 && !sent[0]);
    I.pull[1] = 0, hap_game(&H, HAP_RIGHT, 1, 0.1f, now), run(200);
    expect("a trigger nobody holds doesn't shake", sent[1] == 2);
    fresh(gun), run(100), hap_game(&H, HAP_LEFT, 1, 0.1f, now), run(50);
    expect("nor for the other hand's rumble", fx(1, HAP_FX_WEAPON, 4, 6, 5, 0));
    fresh(gun), run(100), hap_game(&H, HAP_LARGE, 0.5f, 0, now), run(8);
    expect("a pad's rumble shakes the trigger held on it, half as hard", fx(1, HAP_FX_VIBRATION, 1, 2, 30, 0));
    fresh(gun), run(100), sent[1] = 0;
    for (int i = 0; i < 250; i++) /* a machine gun: 12 shots a second, 20 ms each */
        hap_game(&H, HAP_RIGHT, 1, 0.02f, now), run(84);
    expect("a machine gun sends at most every 50 ms", sent[1] <= 21000 / 50 && sent[1] > 200);
    fresh((hap_in){.triggers = HAP_TRIG_RUMBLE, .force = 1, .pull = {0.5f, 0.5f}}), hap_game(&H, HAP_LARGE, 1, 0, now), run(60);
    expect("rumble only: both held triggers shake", O.trigger[0].mode == HAP_FX_VIBRATION && O.trigger[1].mode == HAP_FX_VIBRATION && O.trigger[0].p[1] == 8);
    I.triggers = HAP_TRIG_OFF, run(100);
    expect("switched off in the menu: both free", fx(0, 0, 0, 0, 0, 0) && fx(1, 0, 0, 0, 0, 0));

    /* the watchdog */
    fresh((hap_in){.sense = 3, .stop_s = 3}), hap_game(&H, HAP_LEFT, 0.5f, 0, now), run(2900);
    expect("a rumble left on goes on for its 3 s", O.motor[HAP_LEFT] < 0 && H.src[HAP_LEFT].amp > 0);
    int stops = 0;
    for (int i = 0; i < 100; i++)
        run(4), stops += O.motor[HAP_LEFT] == 0;
    expect("then it is ended, once", stops == 1 && H.src[HAP_LEFT].amp == 0);
    hap_game(&H, HAP_LEFT, 0.5f, 0, now);
    for (int i = 0; i < 500; i++) /* 8 s of a game that says it every frame */
        hap_game(&H, HAP_LEFT, 0.5f, 0, now), run(16), stops += O.motor[HAP_LEFT] == 0;
    expect("one the game keeps asking for isn't", stops == 1);
    fresh((hap_in){.sense = 3, .stop_s = 3}), hap_game(&H, HAP_RIGHT, 1, 6, now), run(5000);
    expect("nor one with an end of its own", H.src[HAP_RIGHT].amp == 1);
    fresh((hap_in){.sense = 3}), hap_game(&H, HAP_RIGHT, 1, 0, now), run(60000);
    expect("off: the game's rumble is the game's", H.src[HAP_RIGHT].amp == 1 && O.motor[HAP_RIGHT] < 0);

    /* the test */
    for (int sense = 0; sense < 2; sense++) {
        fresh((hap_in){.head = 0.7f, .triggers = HAP_TRIG_GUN, .force = 0.6f, .sense = sense ? 3 : 0});
        const int l = sense ? HAP_LEFT : HAP_LARGE, r = l + 1;
        char order[64];
        int n = 0;
        float left = 0, right = 0;
        hap_test(&H, now);
        for (int i = 0; i < 500; i++) {
            run(4);
            if (O.motor[l] >= 0) left = O.motor[l], order[n++] = left > 0 ? 'L' : 'l';
            if (O.motor[r] >= 0) right = O.motor[r], order[n++] = right > 0 ? 'R' : 'r';
            if (O.head && (!n || order[n - 1] != 'H')) order[n++] = 'H';
        }
        order[n] = 0;
        expect(sense ? "the test: left, right, headset, each ended" : "the same on the pad's two motors", !strcmp(order, "LlRrH") && !left && !right && !O.head);
        I.pull[0] = 1, run(8);
        expect("then a pulled trigger kicks", O.trigger[0].mode == HAP_FX_VIBRATION && O.trigger[1].mode == HAP_FX_WEAPON);
        run(300);
        expect("once a pull", O.trigger[0].mode == HAP_FX_WEAPON);
        run(8000), I.pull[0] = 0, run(50), I.pull[0] = 1, sent[0] = 0, run(50);
        expect("and after 9 s the test is over", !hap_testing(&H) && !sent[0]);
    }

    /* libScePad's parameter */
    hap_param e;
    const hap_fx two[2] = {{HAP_FX_WEAPON, {4, 6, 5}}, {HAP_FX_SLOPE, {1, 8, 1, 5}}};
    hap_give(&e, two, 2);
    const uint8_t *b = (const uint8_t *)&e;
    expect("the parameter as libScePad reads it: the mask, L2 at 8, R2 at 0x40", b[0] == 2 && b[8] == 2 && b[0x10] == 4 && b[0x12] == 5 && b[0x40] == 5 && b[0x49] == 8 && b[0x4b] == 5);

    printf(failed ? "test_haptics: %d of %d FAILED\n" : "test_haptics: all %d ok\n", failed ? failed : checks, checks);
    return failed != 0;
}
