/* What runs in the game's own engine: the frame rate it goes at (its page's "Game frames", 90 or 120) and "Less delay".
 * The clock a game paces on, and when it can't keep up: core/game_rate.h. What the payload found in the game's code
 * before it ran: core/engine_rate.h, handed over in g_engine_in.
 *  - Every engine: its PS VR events come twice a refresh, so it draws a frame a refresh where it drew one every two.
 *  - Unreal 4: the payload wrote its PS VR plugin's native 90 or 120 mode, and its limiter (60 with r.VSync on) goes by
 *    t.MaxFPS, kept here at the headset's own rate (SummerLessonVR2 by mtp, GPL-3.0, measured that a limit above the
 *    refresh makes the game's time step uneven).
 *  - Unity: PlayStationVR.ChangeOutputModeHMD, the function its own scripts have for this.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "game_rate.h"

__attribute__((used)) struct engine_in g_engine_in; /* from the payload */
static int engine_known(void) { return g_engine_in.size == sizeof g_engine_in; }
static int in_game(u64 p) { return p >= 0x100000 && !(p & 7) && p < 0x800000000000ull; }

/* ---------------------------------------------------------------- Unreal's console variables */
u64 *object_table(u64 obj) {
  u64 vt = in_game(obj) ? *(u64 *)obj : 0;
  return in_game(vt) ? (u64 *)vt : 0;
}

/* IConsoleManager::FindConsoleVariable: 0 while there is no manager yet, or no such variable */
u64 cvar_find(const char *name) {
  const struct er_console *c = &g_engine_in.con;
  if (!engine_known() || !c->manager)
    return 0;
  const u64 con = *(volatile u64 *)c->manager;
  u64 *vt = object_table(con);
  u16 wide[72];
  u32 n = 0;
  for (; name[n] && n < 71; n++)
    wide[n] = (u8)name[n];
  wide[n] = 0;
  return vt ? ((u64(*)(u64, const u16 *, int))vt[c->find / 8])(con, wide, 0) : 0;
}

/* a float variable's value: the game thread's, then the render thread's; 0 if it isn't a float */
static volatile float *cvar_float(u64 var) {
  u64 *vt = object_table(var);
  const u64 p = vt ? ((u64(*)(u64))vt[g_engine_in.con.as_float / 8])(var) : 0;
  return p >= 0x100000 && !(p & 3) && p < 0x800000000000ull ? (volatile float *)p : 0;
}

/* ---------------------------------------------------------------- the frame rate */
static struct {
  int known;          /* the setting is read: from the game's start on */
  u32 want;           /* 0 = the game's own, 90, 120 */
  gr_rate r;
  gr_late l;
  volatile u32 lock;  /* both are stepped on the event thread and fed from the headset's */
  volatile u32 later; /* us */
  u64 next;
  volatile float *max_fps;
  u32 said;
} g_rt;

static void rt_lock(void) {
  while (__atomic_exchange_n(&g_rt.lock, 1, __ATOMIC_ACQUIRE))
    sceKernelUsleep(50);
}
static void rt_unlock(void) { __atomic_store_n(&g_rt.lock, 0, __ATOMIC_RELEASE); }

static u32 rate_want(void) {
  if (!g_rt.known) {
    /* (Astro Bot 1.00 with its own extras has patches for that: payload/astrobot.c) */
    const float v = g_astro.on ? 0 : setting(VRSET_RATE);
    g_rt.want = v >= 105 ? 120 : v >= 45 ? 90 : 0;
    gr_start(&g_rt.r, (int)g_rt.want);
    g_rt.known = 1;
    if (g_rt.want)
      LOG("rate: %u frames a second asked for, the headset at %u Hz%s", g_rt.want, g_rt.want,
          engine_known() && g_engine_in.sequence ? " (Unreal's own mode for it)"
          : engine_known() && g_engine_in.unity_change ? " (Unity's own mode for it)" : "");
  }
  return g_rt.want;
}

/* The headset's: the one asked for, else that of the PS VR mode the game chose */
u32 rate_hz(void) {
  const u32 want = rate_want();
  return want ? want : g_vr.refresh_code == 0x23 ? 90 : 120;
}

/* the engine's own part, twice a second on the event thread once the game is in VR */
static void engine_rate(u64 now) {
  if (!engine_known() || now < g_rt.next)
    return;
  g_rt.next = now + 500000;
  if (g_engine_in.con.manager) {
    if (!g_rt.max_fps)
      g_rt.max_fps = cvar_float(cvar_find("t.MaxFPS"));
    volatile float *p = g_rt.max_fps;
    const float want = (float)g_rt.want * 1000.0f / 1001.0f;
    if (p && p[0] != want) {
      if (g_rt.said++ < 6)
        LOG("rate: Unreal's t.MaxFPS %d -> %d (%p)", (int)p[0], (int)(want + 0.5f), (void *)p);
      p[0] = want, p[1] = want;
    } else if (!p && g_rt.said++ < 2) {
      LOG("rate: Unreal's t.MaxFPS isn't there yet");
    }
  }
  if (g_engine_in.unity_change && g_engine_in.unity_rate) {
    const int is = ((int (*)(void))g_engine_in.unity_rate)();
    if (is != (int)g_rt.want) {
      ((void (*)(int))g_engine_in.unity_change)((int)g_rt.want);
      if (g_rt.said++ < 6)
        LOG("rate: Unity's PlayStationVR.ChangeOutputModeHMD(%u), it was %d and is %d", g_rt.want, is,
            ((int (*)(void))g_engine_in.unity_rate)());
    }
  }
}

int rate_events(u32 refresh, int in_vr) {
  if (!rate_want())
    return 1;
  const u64 now = now_us();
  if (in_vr)
    engine_rate(now);
  rt_lock();
  const int changed = gr_step(&g_rt.r, now, g_vr.frames_in, in_vr);
  const int n = in_vr ? gr_events(&g_rt.r, refresh) : 1;
  const gr_rate r = g_rt.r;
  rt_unlock();
  if (changed) {
    static u32 said;
    LOG_FIRST(said, 40, "rate: %s: %u frames a second, the game's events %s",
              r.state == GR_FAST ? "a frame a refresh" : r.state == GR_HELD ? "too much for it, half the rate" : "looking",
              (u32)(r.fps + 0.5f), r.per2 == 4 ? "twice a refresh" : r.per2 == 2 ? "once a refresh" : "every second refresh");
  }
  return n;
}

int rate_every_second(void) { return g_rt.want && g_rt.r.per2 == 1; }
u32 rate_later_us(void) { return g_rt.later; }

void rate_frame(u64 pose_time, int alone) {
  const u64 at = gen1_refresh_us(), now = now_us();
  const int later = setting(VRSET_LATER) >= 0.5f && alone && !g_astro.on;
  if (!later && (g_rt.later || g_rt.l.started)) {
    gr_late_reset(&g_rt.l);
    g_rt.later = 0;
  }
  if (!at || now < at)
    return;
  const float period = 1001000.0f / (float)rate_hz(), phase = (float)(now - at);
  if (g_rt.want && pose_time) {
    rt_lock();
    gr_age(&g_rt.r, (s64)(now - pose_time), phase);
    rt_unlock();
  }
  if (later) {
    /* (the end event comes 1.5 ms after the start, and the next refresh is looked for 1.3 ms ahead) */
    gr_late_frame(&g_rt.l, phase, period, g_rt.want && g_rt.r.per2 == 4 ? period * 0.5f - 3000 : period - 3500);
    const u32 us = g_rt.l.delay > 0 ? (u32)g_rt.l.delay : 0;
    static u32 said;
    if (us >= g_rt.later + 1000 || us + 1000 <= g_rt.later)
      LOG_FIRST(said, 12, "rate: less delay: the game's events %u us after the refresh", us);
    g_rt.later = us;
  }
}
