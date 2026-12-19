/* What each button does in a PS4 game (core/buttons.h, the same rules PS5XR has in xr_buttons.c): the player's map and
 * settings on the controllers, between the menu in the headset and comfort.c.
 *
 *  - A game's two Moves have the same buttons, so each Sense controller goes through by itself: a button made into
 *    another stays in the hand that pressed it. Holding the second set's button on one counts for both.
 *  - Swapped hands: sense_read gives the game's left side the right controller, pose and all (buttons_side), and its
 *    buttons become the left one's here.
 *  - The map comes from the payload (g_buttons: the game's buttons.txt, read beside its vr.ini).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "buttons.h"
#include "vr2.h"

__attribute__((used)) btn_live g_buttons;

static struct {
  btn_state sense[2], pad;
  volatile float stick[2][2]; /* each Sense controller's own, as last read */
  volatile u32 held[2];
} g_b;

const btn_map *buttons_map(u32 *serial) {
  static btn_map plain;
  static volatile u32 ready;
  if (!ready)
    btn_plain(&plain), __atomic_store_n(&ready, 1, __ATOMIC_RELEASE);
  u32 n = __atomic_load_n(&g_buttons.serial, __ATOMIC_ACQUIRE);
  if (serial)
    *serial = n;
  return n ? &g_buttons.map : &plain;
}

int buttons_side(int side) { return (side & 1) ^ (setting(VRSET_HANDS) != 0); }
int buttons_crouched(void) { return setting(VRSET_CROUCH) != 0 && (g_b.sense[0].crouched || g_b.sense[1].crouched || g_b.pad.crouched); }

static u32 byte_of(float pull) { return (u32)(pull * 255.0f + 0.5f); }

/* One read of the Sense controller `phys` (0 the left one), after the menu; after it s is the game's buttons_side(phys). */
void buttons_sense(int phys, struct sense_state *s) {
  float v[VRSET_N];
  const btn_map *m = buttons_map(0);
  btn_state *st = &g_b.sense[phys];
  settings(v);
  if (!s->connected) {
    btn_gone(st, ~0u);
    g_b.stick[phys][0] = g_b.stick[phys][1] = 0, g_b.held[phys] = 0;
    return;
  }
  if (s->intercepted || menu_open()) {
    btn_rest(st);
    g_b.held[phys] = 0;
    return;
  }
  g_b.stick[phys][0] = s->stick[0], g_b.stick[phys][1] = s->stick[1], g_b.held[phys] = s->buttons;
  btn_pad p = {.held = s->buttons};
  p.pull[phys] = (s->buttons & btn_defs[BTN_L1 + phys].bit) != 0;
  p.pull[2 + phys] = (float)s->trigger / 255.0f;
  for (int i = 0; i < 2; i++)
    p.stick[i][0] = g_b.stick[i][0], p.stick[i][1] = g_b.stick[i][1];
  if (m->shift < BTN_N)
    p.held |= g_b.held[!phys] & btn_defs[m->shift].bit;
  if (!btn_step(st, m, v, BTN_SENSE, &p))
    return;
  const int side = btn_side(v, phys);
  s->buttons = p.held;
  s->l2 = byte_of(p.pull[2]), s->r2 = byte_of(p.pull[3]);
  s->trigger = s->l2 > s->r2 ? s->l2 : s->r2;
  s->stick[0] = p.stick[side][0], s->stick[1] = p.stick[side][1];
}

static u8 axis(float was, float now, u8 raw, float way) {
  if (was == now)
    return raw;
  int i = (int)(now * 127.0f * way + 128.5f);
  return (u8)(i < 0 ? 0 : i > 255 ? 255 : i);
}

/* A button already down when the game first reads its controller isn't a press of the player's: it counts from its first
 * let-go on. Blood & Truth takes the controller pressed first for the whole game ("You've selected a wireless
 * controller"), and in report 652 a DualSense lay on its R2 for the game's first 17 s: every Cross and Options on the
 * Sense controllers then went past it, on the headset's calibration screen for 6 minutes. A trigger's pull goes with it. */
void buttons_held_first(u8 *d) {
  static u32 began, held;
  u32 b = *(u32 *)d;
  if (!d[0x4c] || (b & 0x80000000u))
    return; /* no controller yet, or the system has its buttons */
  if (!began++) {
    held = b;
    if (held)
      LOG("pad: buttons 0x%x are down at the game's first read of the controller: not presses until they are let go", held);
  }
  if (!held)
    return;
  u32 still = held & b;
  if (still != held)
    LOG("pad: buttons 0x%x let go after %u reads: they count from now on", held & ~b, began);
  held = still;
  *(u32 *)d = b & ~held;
  if (held & 0x100)
    d[8] = 0;
  if (held & 0x200)
    d[9] = 0;
}

/* One sample of the player's controller (0x78 bytes, ScePadData), after the menu. */
void buttons_pad(u8 *d) {
  float v[VRSET_N];
  u32 b = *(u32 *)d;
  settings(v);
  if ((b & 0x80000000u) || menu_open()) {
    btn_rest(&g_b.pad);
    return;
  }
  btn_pad p = {.held = b};
  p.pull[0] = (b & btn_defs[BTN_L1].bit) != 0, p.pull[1] = (b & btn_defs[BTN_R1].bit) != 0;
  p.pull[2] = (float)d[8] / 255.0f, p.pull[3] = (float)d[9] / 255.0f;
  for (int i = 0; i < 2; i++)
    p.stick[i][0] = ((float)d[4 + 2 * i] - 128.0f) / 127.0f, p.stick[i][1] = (128.0f - (float)d[5 + 2 * i]) / 127.0f;
  const btn_pad was = p;
  if (!btn_step(&g_b.pad, buttons_map(0), v, BTN_PAD, &p))
    return;
  *(u32 *)d = p.held;
  d[8] = (u8)byte_of(p.pull[2]), d[9] = (u8)byte_of(p.pull[3]);
  for (int i = 0; i < 2; i++) {
    d[4 + 2 * i] = axis(was.stick[i][0], p.stick[i][0], d[4 + 2 * i], 1);
    d[5 + 2 * i] = axis(was.stick[i][1], p.stick[i][1], d[5 + 2 * i], -1);
  }
}
