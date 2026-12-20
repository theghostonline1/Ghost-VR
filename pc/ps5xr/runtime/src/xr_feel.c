/* Headset rumble, adaptive triggers, the rumble's strength and its watchdog for every game (xr_feel.h). What happens
 * when is core/haptics.h's; here it meets the game's OpenXR haptics, the pad's rumble (prospero-win's title hands that
 * over with each sample of the pad, ps5xr_host_pad) and psvr2.c's motors.
 *
 * It steps with the game's frames and with the host's pad, whichever comes: the pad's go on while a game loads or
 * hangs, so a headset left shaking is stopped then too. Everything is off by default, and then nothing is sent that
 * wasn't before. SPDX-License-Identifier: GPL-3.0-or-later */
#include "xr_feel.h"

#include <pthread.h>
#include <string.h>

#include "haptics.h"
#include "xr_buttons.h"
#include "xr_internal.h"
#include "xr_set.h"

#define STEP_US 4000u
#define PULL_FRESH_US 200000u
#define HOST_FRESH_US 500000u

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    bool started;
    haptics h;
    uint64_t step_us, hands_us, host_us;
    uint32_t sense;               /* hands that can feel: a Sense controller's or a remote headset's */
    float hand_pull[2], pad_pull[2];
    uint8_t large, small;         /* the pad's motors as the host last said */
    int pad_out[2];               /* motors the host is to set at its next sample; -1 = none */
    bool own_triggers;            /* the game's */
    int head;
    struct { uint8_t v; uint64_t from_us, us; } pair[2]; /* the gamepad's motors in the hands that are it (pair_rumble) */
    hap_fx trigger[2];
    unsigned said;
} F;

void feel_start(void)
{
    pthread_mutex_lock(&lock);
    memset(&F, 0, sizeof F);
    F.pad_out[0] = F.pad_out[1] = -1;
    F.started = true;
    pthread_mutex_unlock(&lock);
}

static void give_triggers(const hap_fx fx[2])
{
    uint32_t mode[2];
    uint8_t data[8];
    for (int i = 0; i < 2; i++) {
        mode[i] = fx[i].mode;
        memcpy(data + 4 * i, fx[i].p, 4);
        psvr2_set_trigger(i, mode[i], data + 4 * i);
        F.trigger[i] = fx[i];
    }
    psvr2_set_pad_triggers(mode, data);
}

void feel_stop(void)
{
    static const hap_fx off[2];
    pthread_mutex_lock(&lock);
    if (F.head)
        psvr2_headset_haptic(0);
    if (!F.own_triggers && (F.trigger[0].mode || F.trigger[1].mode))
        give_triggers(off);
    F.started = false;
    pthread_mutex_unlock(&lock);
}

static float gain(void) { return set_value(VRSET_RUMBLE); }

/* under the lock */
static void step(uint64_t now)
{
    if (!F.started || (now > F.step_us && now - F.step_us < STEP_US))
        return;
    F.step_us = now;
    const bool hands = now < F.hands_us + PULL_FRESH_US, host = now < F.host_us + HOST_FRESH_US;
    hap_in in = {
        .head = set_value(VRSET_HEADRUMBLE), .triggers = (int)set_value(VRSET_TRIGGERS), .force = set_value(VRSET_FORCE),
        .stop_s = set_value(VRSET_RUMBLESTOP), .sense = hands ? F.sense : 0,
    };
    for (int i = 0; i < 2; i++)
        in.pull[i] = hap_max(hands ? F.hand_pull[i] : 0, host ? F.pad_pull[i] : 0);
    hap_out o;
    hap_step(&F.h, &in, now, &o);
    for (int i = 0; i < 2; i++) {
        if (o.motor[HAP_LEFT + i] >= 0)
            psvr2_haptic(i, o.motor[HAP_LEFT + i] * gain(), 1);
        const float pad = o.motor[HAP_LARGE + i];
        if (pad >= 0 && host)
            F.pad_out[i] = (int)(hap_max(0, pad * gain() > 1 ? 1 : pad * gain()) * 255.0f + 0.5f);
        else if (pad >= 0) /* a native title's DualSense: its stand-in hands */
            psvr2_haptic(i, pad * gain(), 1);
    }
    if (o.head != F.head) {
        F.head = o.head;
        psvr2_headset_haptic((float)o.head / HAP_HEAD_MAX);
        if (F.said < 12)
            F.said++, XRLOG("feel: the headset's motor at %d of %d", o.head, HAP_HEAD_MAX);
    }
    if (!F.own_triggers && !(hap_fx_same(&o.trigger[0], &F.trigger[0]) && hap_fx_same(&o.trigger[1], &F.trigger[1])))
        give_triggers(o.trigger);
}

void feel_hand(int side, float amplitude, float seconds)
{
    const uint64_t now = psvr2_now_us();
    pthread_mutex_lock(&lock);
    if (F.started)
        hap_game(&F.h, HAP_LEFT + (side & 1), amplitude, seconds > 0 ? seconds : 0.05f, now);
    pthread_mutex_unlock(&lock);
    psvr2_haptic(side, amplitude * gain(), seconds);
}

void feel_own_triggers(void)
{
    if (!__atomic_exchange_n(&F.own_triggers, true, __ATOMIC_ACQ_REL))
        XRLOG("feel: the game sets its own trigger effects: the setting leaves them alone");
}

void feel_controllers(const psvr2_controller c[2])
{
    const uint64_t now = psvr2_now_us();
    pthread_mutex_lock(&lock);
    F.hands_us = now;
    F.sense = 0;
    for (int i = 0; i < 2; i++) {
        if (c[i].connected && (c[i].source == 1 || c[i].source == 4))
            F.sense |= 1u << i;
        F.hand_pull[i] = c[i].connected ? c[i].trigger : 0;
    }
    pthread_mutex_unlock(&lock);
}

/* The Sense pair is the game's gamepad (xr_buttons.c): its large motor in the left hand, the small one in the right. A
 * Sense controller's rumble ends by itself, the gamepad's lasts until the game ends it: asked for again every half
 * second. Under the lock. */
static void pair_rumble(const ps5xr_pad *p, uint64_t now)
{
    const bool is = buttons_as_pad();
    const float stop = set_value(VRSET_RUMBLESTOP);
    for (int i = 0; i < 2; i++) {
        const uint8_t v = !is ? 0 : i ? p->small : p->large;
        if (v != F.pair[i].v)
            F.pair[i].v = v, F.pair[i].from_us = now;
        else if (!v || now - F.pair[i].us < 500000)
            continue;
        const bool stuck = stop > 0 && (float)(now - F.pair[i].from_us) > stop * 1e6f;
        const float a = stuck ? 0 : (float)v / 255.0f * gain();
        F.pair[i].us = now;
        psvr2_haptic(i, a > 1 ? 1 : a, 1);
    }
}

void feel_pad(ps5xr_pad *p, uint64_t now)
{
    pthread_mutex_lock(&lock);
    p->motors = 0;
    p->rumble = (uint8_t)(gain() * 100.0f + 0.5f);
    if (F.started) {
        F.host_us = now;
        F.pad_pull[0] = (float)p->l2 / 255.0f, F.pad_pull[1] = (float)p->r2 / 255.0f;
        /* Wine's sink says a rumble only when it changes: one asked for again looks like one left alone */
        if (p->large != F.large)
            hap_game(&F.h, HAP_LARGE, (float)p->large / 255.0f, 0, now);
        if (p->small != F.small)
            hap_game(&F.h, HAP_SMALL, (float)p->small / 255.0f, 0, now);
        F.large = p->large, F.small = p->small;
        pair_rumble(p, now);
        step(now);
        if (F.pad_out[0] >= 0 || F.pad_out[1] >= 0) {
            p->motors = 1;
            p->large = (uint8_t)(F.pad_out[0] > 0 ? F.pad_out[0] : 0);
            p->small = (uint8_t)(F.pad_out[1] > 0 ? F.pad_out[1] : 0);
            F.pad_out[0] = F.pad_out[1] = -1;
        }
    }
    pthread_mutex_unlock(&lock);
}

void feel_frame(uint64_t now)
{
    pthread_mutex_lock(&lock);
    step(now);
    pthread_mutex_unlock(&lock);
}

void feel_test(void)
{
    pthread_mutex_lock(&lock);
    hap_test(&F.h, psvr2_now_us());
    pthread_mutex_unlock(&lock);
}
