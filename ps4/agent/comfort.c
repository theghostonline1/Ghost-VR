/* What makes moving about easier on the stomach in a PS4 game (core/comfort.h, the same rules PS5XR has in
 * xr_comfort.c): the player's sticks on their way to the game, and what they ask for. The turning itself is done where
 * the game's poses are counted from (vr.c, the seat), the blinders in the compositor.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "comfort.h"
#include "vr2.h"

static comfort g_comfort;

/* One read of a Sense controller, after the menu. The right stick's part that turns the player isn't the game's, also
 * where it would press a Move's buttons (move.c). */
void comfort_sense(int side, struct sense_state *s) {
  if (!s->connected || s->intercepted)
    return;
  if (!(side & 1)) {
    cmf_left(&g_comfort, CMF_SENSE, s->stick, now_us());
    return;
  }
  float v[VRSET_N];
  settings(v);
  cmf_right(&g_comfort, v, CMF_SENSE, s->stick, now_us());
}

/* One sample of the player's controller (0x78 bytes, ScePadData), after the menu. */
void comfort_pad(u8 *d) {
  if (*(u32 *)d & 0x80000000u) /* the console's own screen has the pad */
    return;
  float v[VRSET_N], l[2] = {((float)d[4] - 128.0f) / 127.0f, (128.0f - (float)d[5]) / 127.0f};
  float r[2] = {((float)d[6] - 128.0f) / 127.0f, (128.0f - (float)d[7]) / 127.0f}, x = r[0], y = r[1];
  settings(v);
  cmf_left(&g_comfort, CMF_PAD, l, now_us());
  if (!cmf_right(&g_comfort, v, CMF_PAD, r, now_us()))
    return;
  if (r[0] != x)
    d[6] = 128;
  if (r[1] != y)
    d[7] = 128;
}

/* Degrees the player turns now, to the left positive; once a read of the head. */
float comfort_turn(u64 now) {
  float v[VRSET_N];
  settings(v);
  return cmf_turn(&g_comfort, v, now);
}

float comfort_neck(float yaw) { return cmf_neck(setting(VRSET_NECK), yaw); }

/* Metres the view is lower while the player crouches with a button (buttons.c), eased; once a read of the head. none: the
 * game is about to count its poses from the head where it is, so they aren't crouching for it. */
float comfort_low(int none, u64 now) {
  if (none)
    return g_comfort.low = 0;
  return cmf_crouch(&g_comfort, buttons_crouched(), now);
}

/* The blinders for this frame's pictures, for the compositor: the view tangent where the dark begins and what the way
 * past it is multiplied with; 0, 0: none. */
void comfort_cone(int flat, float out[2]) {
  float v[VRSET_N];
  settings(v);
  float closed = cmf_blind(&g_comfort, v, now_us());
  cmf_cone(v[VRSET_BLINDERS], flat ? 0 : closed, out);
}
