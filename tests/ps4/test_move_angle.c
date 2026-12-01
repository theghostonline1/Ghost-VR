// SPDX-License-Identifier: GPL-3.0-or-later
// The hand angle on a Move's pose (vr.c vr_move_pose, PROFILE_MOVE_HAND_ANGLE; Beat Saber 338, "hands pointing down"):
// the Sense pose points 32 degrees below the hand, as PS5XR's grip_pitch says. The real quaternion code from vr.c.
#include <math.h>
#include <stdio.h>
#include <string.h>
static float fsqrt(float x) { return sqrtf(x); }
#include "move_angle_src.inc"

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
static int near(float a, float b) { return fabsf(a - b) < 0.002f; }

static void aim_of(const float q[4], float out[3]) {
  static const float forward[3] = {0, 0, -1};
  float turned[4], n[4];
  qmul(q, up, turned);
  memcpy(n, turned, sizeof n);
  qnorm(n);
  qrot(n, forward, out);
}

int main(void) {
  float aim[3];
  const float level[4] = {0, 0, 0, 1};
  aim_of(level, aim);
  EXPECT("a level controller aims 32 degrees higher", near(aim[1], sinf(32 * (float)M_PI / 180)) && near(aim[2], -cosf(32 * (float)M_PI / 180)) && near(aim[0], 0));
  /* held 32 degrees down (the hand level): the game gets a level hand */
  const float s = sinf(-16 * (float)M_PI / 180), c = cosf(-16 * (float)M_PI / 180);
  const float down[4] = {s, 0, 0, c};
  aim_of(down, aim);
  EXPECT("the hand held level reads level", near(aim[1], 0) && near(aim[2], -1));
  /* turned 90 degrees to the left first: the angle stays the controller's own, not the room's */
  const float yaw[4] = {0, sinf((float)M_PI / 4), 0, cosf((float)M_PI / 4)};
  aim_of(yaw, aim);
  EXPECT("facing another way it still rises, and keeps its heading", near(aim[1], sinf(32 * (float)M_PI / 180)) && near(aim[0], -cosf(32 * (float)M_PI / 180)) && near(aim[2], 0));
  /* the player's angle for one game (handangle.txt, Creed 477: gloves 5-8 degrees low): the payload's quaternion
   * (sin, 0, 0, cos of half the angle) turns a level controller's aim up by exactly that many degrees, about the
   * controller's own x, whatever way it faces */
  {
    const float deg = 8, half = deg * (float)M_PI / 360;
    const float tilt[4] = {sinf(half), 0, 0, cosf(half)}, forward[3] = {0, 0, -1};
    float q[4], v[3];
    qmul(level, tilt, q);
    qrot(q, forward, v);
    EXPECT("handangle 8: a level controller aims 8 degrees up", near(v[1], sinf(8 * (float)M_PI / 180)) && near(v[2], -cosf(8 * (float)M_PI / 180)));
    qmul(yaw, tilt, q);
    qrot(q, forward, v);
    EXPECT("handangle 8: facing another way, 8 degrees up on its own heading", near(v[1], sinf(8 * (float)M_PI / 180)) && near(v[0], -cosf(8 * (float)M_PI / 180)));
  }
  printf(fails ? "move angle: %d FAILED\n" : "move angle: all passed\n", fails);
  return fails != 0;
}
