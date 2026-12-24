/* The stand-in headset for console runs (core/standin.h): the payload copies g_standin in from the run's file and port,
 * the agent says what it sees in g_standin_out. With g_standin.on clear (every player's console) nothing here changes
 * what a game gets.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "standin.h"

__attribute__((used)) standin_in g_standin;      /* from the payload */
__attribute__((used)) standin_out g_standin_out; /* to the payload */

static struct {
  u32 on, head_logged;
  float head_pos[3];
  u32 head_pos_ok;
} g_si;

/* what the game is told: the sensor, or worn while a run stands in */
int standin_worn(int real) {
  const u32 on = __atomic_load_n(&g_standin.on, __ATOMIC_ACQUIRE) != 0;
  if (on != g_si.on) {
    g_si.on = on;
    LOG("vr2: headset %s", on ? "worn (stand-in)" : "stand-in ended: the sensor again");
  }
  g_standin_out.real_worn = real != 0;
  g_standin_out.worn = on || real;
  return on || real;
}

int standin_on(void) { return __atomic_load_n(&g_standin.on, __ATOMIC_ACQUIRE) != 0; }

/* vr.c, with the tracker's head (ok = it had one): 1 while the run gives the head instead. p is where the head last was
 * (or 1.6 m up at the origin) and stays there; rel is the run's turn from the seat's forward, which vr.c turns by the
 * seat. */
int standin_head(int ok, float p[3], float rel[4]) {
  if (!g_standin.on || !g_standin.head_on) {
    g_si.head_pos_ok = 0;
    if (g_si.head_logged)
      LOG("vr2: stand-in head off"), g_si.head_logged = 0;
    return 0;
  }
  if (!g_si.head_pos_ok) {
    if (ok)
      memcpy(g_si.head_pos, p, 12);
    else
      g_si.head_pos[0] = 0, g_si.head_pos[1] = 1.6f, g_si.head_pos[2] = 0;
    g_si.head_pos_ok = 1;
  }
  memcpy(rel, g_standin.head_rot, 16);
  memcpy(p, g_si.head_pos, 12);
  if (!g_si.head_logged) {
    g_si.head_logged = 1;
    LOG("vr2: stand-in head q %f %f %f %f (from the seat's forward)", rel[0], rel[1], rel[2], rel[3]);
  }
  return 1;
}

/* sense.c, after the controller's own read (on = it answered): the run's buttons, trigger and stick for that hand */
int standin_hand(int side, int on, struct sense_state *s) {
  side &= 1;
  if (!g_standin.on || !g_standin.hand_on[side])
    return on;
  if (!on) {
    memset(s, 0, sizeof *s);
    s->rot[3] = 1.0f;
  }
  s->connected = 1;
  s->intercepted = 0;
  s->buttons = g_standin.buttons[side];
  s->trigger = g_standin.trigger[side] > 255 ? 255 : g_standin.trigger[side];
  *(side ? &s->r2 : &s->l2) = s->trigger;
  s->stick[0] = g_standin.stick[side][0];
  s->stick[1] = g_standin.stick[side][1];
  return 1;
}

/* twice a second (vr2.c watch_headset): what the payload reads for `state` */
void standin_tick(void) {
  g_standin_out.vr_active = g_vr.vr_active;
  g_standin_out.frames = g_vr.frames_in;
  __atomic_fetch_add(&g_standin_out.serial, 1, __ATOMIC_RELEASE);
}

/* vr.c: the head the game was given, tracker space */
void standin_head_seen(const float p[3], const float q[4]) {
  memcpy(g_standin_out.head_pos, p, 12);
  memcpy(g_standin_out.head_rot, q, 16);
  g_standin_out.tracking_live = 1;
}

/* mirror.c: a picture of both eyes is asked for and not given yet */
int standin_shot_wanted(void) {
  return g_standin.on && __atomic_load_n(&g_standin.shot_ask, __ATOMIC_ACQUIRE) != g_standin_out.shot_done;
}
