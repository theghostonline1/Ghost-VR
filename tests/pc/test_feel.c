/* SPDX-License-Identifier: GPL-3.0-or-later
 * PS5XR's rumble and triggers (xr_feel.c, core/haptics.h inside) between a game, the player's controllers and
 * psvr2.c, all three played by this file on a simulated clock: a game's OpenXR haptics, a hosted game's pad rumble as
 * prospero-win's title hands it over, a game that stops drawing, one with trigger effects of its own, the end. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "xr_feel.h"
#include "haptics.h"
#include "vrset.h"

static int failed, checks;
static void expect(const char *what, int ok)
{
    checks++;
    if (!ok)
        failed++, printf("FAIL %s\n", what);
}

/* the console */
static uint64_t now = 5000000;
static float set[VRSET_N];
static struct { int haptic[2], head, sense_fx, pad_fx, calls; float amp[2], head_amp; uint32_t sense_mode[2], pad_mode[2]; uint8_t pad[8]; } D;
uint64_t psvr2_now_us(void) { return now; }
float set_value(int id) { return set[id]; }
void psvr2_haptic(int side, float a, float s) { (void)s, D.haptic[side]++, D.amp[side] = a, D.calls++; }
void psvr2_headset_haptic(float a) { D.head++, D.head_amp = a, D.calls++; }
void psvr2_set_trigger(int side, uint32_t m, const uint8_t d[4]) { (void)d, D.sense_fx++, D.sense_mode[side] = m, D.calls++; }
void psvr2_set_pad_triggers(const uint32_t m[2], const uint8_t d[8]) { D.pad_fx++, D.pad_mode[0] = m[0], D.pad_mode[1] = m[1], memcpy(D.pad, d, 8), D.calls++; }
void ps5xr_log(const char *f, ...) { (void)f; }
bool buttons_as_pad(void) { return false; } /* xr_buttons.c: test_picture.c plays with the pair as the gamepad */

static void begin(void)
{
    vrset_defaults(set), memset(&D, 0, sizeof D), now += 60000000;
    feel_start();
}
static psvr2_controller c[2];
static ps5xr_pad pad(uint8_t large, uint8_t small, uint8_t r2)
{
    ps5xr_pad p = {.size = sizeof p, .r2 = r2, .large = large, .small = small};
    feel_pad(&p, now);
    return p;
}

int main(void)
{
    for (int i = 0; i < 2; i++)
        c[i].connected = 1, c[i].source = 1;

    /* nothing chosen: a game's haptics arrive as they always did, and nothing else does */
    begin();
    for (int i = 0; i < 600; i++) {
        now += 11111, c[1].trigger = (float)(i % 9) / 8;
        feel_controllers(c);
        if (i % 20 == 0)
            feel_hand(0, 0.8f, 0.1f), feel_hand(1, 0.9f, 0.1f);
        const ps5xr_pad p = pad((uint8_t)(i / 3), 40, 255);
        expect("the host's pad: its motors are left to it, at the game's strength", !p.motors && p.rumble == 100);
        feel_frame(now);
    }
    expect("every default: only the game's own haptics reach the controllers", D.haptic[0] == 30 && D.haptic[1] == 30 && D.calls == 60);
    expect("at the game's strength", D.amp[0] == 0.8f && D.amp[1] == 0.9f);

    /* the strength of this game's rumble */
    begin(), set[VRSET_RUMBLE] = 0.5f, feel_hand(1, 0.8f, 0.1f);
    expect("half the rumble on a Sense controller", fabsf(D.amp[1] - 0.4f) < 1e-6f);
    expect("and for the host's pad", pad(200, 0, 0).rumble == 50);

    /* a hosted game's pad rumble */
    begin(), set[VRSET_HEADRUMBLE] = 1, set[VRSET_TRIGGERS] = HAP_TRIG_GUN;
    now += 16000, pad(0, 0, 0);
    expect("the gun's trigger is there before anything rumbles, on every controller", D.pad_mode[1] == HAP_FX_WEAPON && D.sense_mode[0] == HAP_FX_WEAPON && D.pad[0] == 4 && D.pad[5] == 6);
    for (int i = 0; i < 10; i++)
        now += 16000, pad(0, 0, 200);
    now += 16000, pad(255, 0, 200);
    expect("the pad's rumble: the headset at full, the held trigger shakes", D.head_amp == 1 && D.pad_mode[1] == HAP_FX_VIBRATION && D.pad_mode[0] == HAP_FX_WEAPON);
    for (int i = 0; i < 200; i++) /* the game hangs: no frames, the host's pad goes on */
        now += 16000, pad(255, 0, 0);
    expect("a game that hangs: the headset stops after 2 s all the same", D.head == 2 && D.head_amp == 0);

    /* the watchdog */
    begin(), set[VRSET_RUMBLESTOP] = 3;
    int stopped = 0, at = 0;
    for (int i = 0; i < 400; i++) {
        now += 16000;
        const ps5xr_pad p = pad(120, 60, 0);
        if (p.motors)
            stopped++, at = i, expect("off it goes", p.large == 0 && p.small == 0);
    }
    expect("a stuck pad rumble is ended once, after 3 s", stopped == 1 && at > 180 && at < 195);
    now += 16000;
    expect("the game's next one is its own", !pad(121, 60, 0).motors);

    /* the test, on the pad and on the hands */
    begin(), feel_test();
    char order[32];
    int n = 0, sent[2] = {0, 0};
    for (int i = 0; i < 150; i++) {
        now += 16000;
        const ps5xr_pad p = pad(0, 0, 0);
        if (p.motors)
            order[n++] = p.large ? 'L' : p.small ? 'R' : '-', sent[0] = p.large, sent[1] = p.small;
    }
    order[n] = 0;
    expect("the test on the pad: large, off, small, off", !strcmp(order, "L-R-") && !sent[0] && !sent[1] && !D.haptic[0]);
    begin(), feel_controllers(c), feel_test();
    for (int i = 0; i < 150; i++)
        now += 11111, feel_controllers(c), feel_frame(now);
    expect("the test on the Sense controllers: each on and off", D.haptic[0] == 2 && D.haptic[1] == 2 && !D.amp[0] && !D.amp[1]);

    /* trigger effects of the game's own */
    begin(), set[VRSET_TRIGGERS] = HAP_TRIG_BOW, feel_own_triggers();
    for (int i = 0; i < 50; i++)
        now += 11111, feel_controllers(c), feel_frame(now);
    expect("a game with its own trigger effects keeps them", !D.sense_fx && !D.pad_fx);
    feel_stop();
    expect("also at its end", !D.sense_fx);

    /* the end */
    begin(), set[VRSET_TRIGGERS] = HAP_TRIG_LIGHT, set[VRSET_HEADRUMBLE] = 0.7f, c[1].trigger = 0;
    for (int i = 0; i < 20; i++)
        now += 11111, feel_controllers(c), feel_hand(0, 1, 0.5f), feel_hand(1, 1, 0.5f), feel_frame(now);
    expect("shaking with resistance", D.head_amp > 0 && D.sense_mode[1] == HAP_FX_FEEDBACK);
    feel_stop();
    expect("the session ends: the motor stops and the triggers are free", D.head_amp == 0 && !D.sense_mode[0] && !D.sense_mode[1] && !D.pad_mode[0]);
    const int calls = D.calls;
    now += 11111, feel_frame(now), feel_frame(now += 11111);
    expect("and nothing follows", D.calls == calls);

    printf(failed ? "test_feel: %d of %d FAILED\n" : "test_feel: all %d ok\n", failed ? failed : checks, checks);
    return failed != 0;
}
