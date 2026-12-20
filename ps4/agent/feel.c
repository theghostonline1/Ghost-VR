/* What the player feels in a PS4 game (core/haptics.h, the same rules PS5XR has in xr_feel.c): the PS VR2 headset's
 * motor and the adaptive triggers from the game's own rumble, that rumble's strength, its watchdog and the menu's
 * test, as the game's vr.ini says. With every setting at its default nothing here sends anything.
 *
 *  - The game's rumble comes from its own calls: a Move's (move.c), the Aim's and the DualShock 4's (aim.c).
 *  - feel_tick steps it on the VR thread's loop, which goes on while the game loads or hangs: it drives the headset
 *    (astro_head.c's motor and its 2 s cap) and the Sense pair's triggers, which libScePad takes from a PS5 thread.
 *  - The DualSense's triggers are set on the game's thread as it reads the pad, as Astro Bot's extras do.
 *  - Astro Bot 1.00 with those extras on drives the motor and the triggers itself: left to it.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "astro.h"
#include "haptics.h"

#define STEP_US 4000u
#define FRESH_US 200000u

static struct {
  volatile u32 lock;
  haptics h;
  u64 next;
  float pull[2][2]; /* [0] the Sense pair's, [1] the DualSense's: L2, R2 */
  u64 pull_us[2][2];
  volatile u32 ended; /* a hand's rumble the watchdog ended: bit 0 left, bit 1 right */
  int off_head;       /* the headset isn't worn */
  int head;
  hap_fx want[2];     /* the triggers now, for both kinds of controller */
  volatile u32 want_n, sense_n, pad_n; /* counts changes; which one the Sense pair and the DualSense have */
  u64 sense_retry, pad_retry;
  int sense_on, pad_on;
  volatile s32 pad;   /* the DualSense the game rumbles */
  volatile u32 motors; /* and how: large | small << 8 */
  struct { u32 v; u64 us; } pair[2]; /* that rumble in the Sense pair, when it is the game's gamepad */
} g_feel = {.pad = -1};

static void feel_lock(void) {
  while (__atomic_exchange_n(&g_feel.lock, 1, __ATOMIC_ACQUIRE))
    __builtin_ia32_pause();
}
static int feel_try(void) { return !__atomic_exchange_n(&g_feel.lock, 1, __ATOMIC_ACQUIRE); }
static void feel_unlock(void) { __atomic_store_n(&g_feel.lock, 0, __ATOMIC_RELEASE); }

/* A hand's rumble as the game sets it (0..1, until it changes it). 1 = the watchdog had ended the last one, so the
 * controller needs it again even when it is the same. */
int feel_hand(int side, float amp) {
  feel_lock();
  hap_game(&g_feel.h, HAP_LEFT + (side & 1), amp, 0, now_us());
  feel_unlock();
  u32 bit = 1u << (side & 1);
  return (__atomic_fetch_and(&g_feel.ended, ~bit, __ATOMIC_ACQ_REL) & bit) != 0;
}

/* The DualShock 4's two motors. Back in out: what the DualSense gets, the game's own strength at the default. */
void feel_pad_rumble(s32 handle, const u8 v[2], u8 out[2]) {
  float gain = setting(VRSET_RUMBLE);
  feel_lock();
  g_feel.pad = handle;
  g_feel.motors = v[0] | (u32)v[1] << 8;
  hap_game(&g_feel.h, HAP_LARGE, (float)v[0] / 255.0f, 0, now_us());
  hap_game(&g_feel.h, HAP_SMALL, (float)v[1] / 255.0f, 0, now_us());
  feel_unlock();
  for (int i = 0; i < 2; i++) {
    float a = (float)v[i] * gain;
    out[i] = gain == 1.0f ? v[i] : a > 255.0f ? 255 : (u8)(a + 0.5f);
  }
}

static void pulls(int kind, int side, float v) {
  g_feel.pull[kind][side] = v;
  __atomic_store_n(&g_feel.pull_us[kind][side], now_us(), __ATOMIC_RELEASE);
}

/* every read of a Sense controller, before the menu takes it away from the game */
void feel_sense(int side, const struct sense_state *s) { pulls(0, side & 1, s->connected ? (float)s->trigger / 255.0f : 0); }

/* every read of the DualSense (0x78 bytes, ScePadData), on the game's thread */
void feel_pad(s32 handle, const u8 *d) {
  pulls(1, 0, (float)d[8] / 255.0f), pulls(1, 1, (float)d[9] / 255.0f);
  u32 n = __atomic_load_n(&g_feel.want_n, __ATOMIC_ACQUIRE);
  if (!n || g_astro.on || !scePadSetTriggerEffect)
    return;
  int on = d[0x4c] != 0;
  if (on != g_feel.pad_on)
    g_feel.pad_on = on, g_feel.pad_n = 0; /* it came back: told again */
  u64 now = now_us();
  if (!on || g_feel.pad_n == n || now < g_feel.pad_retry)
    return;
  hap_fx fx[2];
  feel_lock();
  memcpy(fx, g_feel.want, sizeof fx);
  feel_unlock();
  hap_param e;
  hap_give(&e, fx, 3);
  s32 rc = scePadSetTriggerEffect(handle, &e);
  g_feel.pad_n = rc == 0 ? n : 0;
  g_feel.pad_retry = rc == 0 ? 0 : now + 5000000;
  static u32 said, bad;
  if (rc == 0)
    LOG_FIRST(said, 6, "feel: DualSense 0x%x triggers L2 %u R2 %u -> 0x0", handle, fx[0].mode, fx[1].mode);
  else
    LOG_FIRST(bad, 6, "feel: DualSense 0x%x triggers L2 %u R2 %u -> 0x%x", handle, fx[0].mode, fx[1].mode, rc);
}

void feel_test(void) {
  feel_lock();
  hap_test(&g_feel.h, now_us());
  feel_unlock();
}

void feel_worn(int worn) {
  g_feel.off_head = !worn;
  if (!worn && g_feel.head) {
    g_feel.head = 0;
    head_off();
  }
}

/* The Sense pair is the game's DualShock 4 (aim.c): its large motor in the left hand, the small one in the right. A
 * DualShock 4's rumble lasts until the game ends it, a Sense controller's ends by itself: asked for again every half
 * second, as PS5XR does (xr_feel.c pair_rumble). */
static void pair_rumble(u64 now) {
  const int is = sense_pad_held(now);
  for (int i = 0; i < 2; i++) {
    const u32 v = is ? (g_feel.motors >> (8 * i)) & 0xff : 0;
    if (v == g_feel.pair[i].v && (!v || now - g_feel.pair[i].us < 500000))
      continue;
    g_feel.pair[i].v = v, g_feel.pair[i].us = now;
    sense_vibrate(i, (float)v / 255.0f, v ? 1000 : 0);
  }
}

/* The VR thread's loop. It never waits: a game thread that holds the lock costs one turn. */
void feel_tick(u64 now) {
  if (now < g_feel.next)
    return;
  g_feel.next = now + STEP_US;
  int own = g_astro.on; /* Astro Bot's extras have the motor and the triggers */
  hap_in in = {.head = own || g_feel.off_head ? 0 : setting(VRSET_HEADRUMBLE), .triggers = own ? 0 : (int)setting(VRSET_TRIGGERS),
               .force = setting(VRSET_FORCE), .stop_s = setting(VRSET_RUMBLESTOP)};
  for (int side = 0; side < 2; side++) {
    in.sense |= sense_connected(side) ? 1u << side : 0;
    for (int kind = 0; kind < 2; kind++)
      if (now < __atomic_load_n(&g_feel.pull_us[kind][side], __ATOMIC_ACQUIRE) + FRESH_US)
        in.pull[side] = hap_max(in.pull[side], g_feel.pull[kind][side]);
  }
  hap_out o;
  if (!feel_try())
    return;
  hap_step(&g_feel.h, &in, now, &o);
  if (!hap_fx_same(&o.trigger[0], &g_feel.want[0]) || !hap_fx_same(&o.trigger[1], &g_feel.want[1])) {
    g_feel.want[0] = o.trigger[0], g_feel.want[1] = o.trigger[1];
    __atomic_store_n(&g_feel.want_n, g_feel.want_n + 1, __ATOMIC_RELEASE);
  }
  s32 pad = g_feel.pad;
  feel_unlock();

  for (int side = 0; side < 2; side++)
    if (o.motor[HAP_LEFT + side] >= 0) {
      if (o.motor[HAP_LEFT + side] == 0 && !hap_testing(&g_feel.h))
        __atomic_fetch_or(&g_feel.ended, 1u << side, __ATOMIC_ACQ_REL);
      sense_vibrate(side, o.motor[HAP_LEFT + side], o.motor[HAP_LEFT + side] > 0 ? 1000 : 0);
    }
  for (int i = 0; i < 2; i++)
    if (o.motor[HAP_LARGE + i] == 0 && !hap_testing(&g_feel.h))
      __atomic_fetch_and(&g_feel.motors, ~(0xffu << (8 * i)), __ATOMIC_ACQ_REL); /* the watchdog ended it */
  pair_rumble(now);
  if ((o.motor[HAP_LARGE] >= 0 || o.motor[HAP_SMALL] >= 0) && scePadSetVibration) {
    if (pad < 0) /* a game that never rumbled it */
      pad = scePadGetHandle ? scePadGetHandle(g_vr.user_id, 0, 0) : -1;
    u8 v[2];
    for (int i = 0; i < 2; i++)
      v[i] = (u8)(hap_max(0, o.motor[HAP_LARGE + i]) * 255.0f);
    if (pad >= 0)
      scePadSetVibration(pad, v);
  }
  if (!own) {
    if (o.head != g_feel.head)
      g_feel.head = o.head, head_buzz((u32)o.head, 0);
    head_watchdog_try(now);
  }
  /* the Sense pair's triggers: again when one of them came back, or 5 s after a refusal */
  if (!g_feel.want_n)
    return;
  int both = in.sense == 3;
  if (both != g_feel.sense_on)
    g_feel.sense_on = both, g_feel.sense_n = 0;
  if (both && g_feel.sense_n != g_feel.want_n && now >= g_feel.sense_retry) {
    hap_param e;
    hap_give(&e, o.trigger, 3);
    s32 rc = sense_triggers(&e);
    g_feel.sense_n = rc == 0 ? g_feel.want_n : 0;
    g_feel.sense_retry = rc == 0 ? 0 : now + 5000000;
    static u32 said, bad;
    if (rc == 0)
      LOG_FIRST(said, 6, "feel: Sense triggers L2 %u R2 %u -> 0x0", o.trigger[0].mode, o.trigger[1].mode);
    else
      LOG_FIRST(bad, 6, "feel: Sense triggers L2 %u R2 %u -> 0x%x", o.trigger[0].mode, o.trigger[1].mode, rc);
  }
}
