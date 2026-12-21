// SPDX-License-Identifier: GPL-3.0-or-later
// "Game frames" and "Less delay" for PS4 PS VR games: the agent's own event thread (system.c vblank_thread and vr_events,
// cut out by run.sh) and its engine.c, in virtual time between a headset that refreshes and simulated games that wait for
// the events as real ones do (an event raised while nobody waits counts once, however often it came):
//  - nothing set: one of each event a refresh, at once after it, at the rate of the mode the game chose
//  - 120 or 90 asked for: a game that waits for two start events, vblanks or flips a frame draws a frame a refresh; one
//    too slow for it runs at an even half rate; Unreal's limiter (t.MaxFPS) and Unity's own mode go along
//  - less delay: newer frames, as many of them; nothing while made pictures fill in, and off again at once
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

char *strcat(char *, const char *), *strstr(const char *, const char *);
int strcmp(const char *, const char *);
static int fails;
#define EXPECT(cond, ...) do { if (cond) printf("ok   "); else printf("FAIL "), fails++; printf(__VA_ARGS__); printf("\n"); } while (0)

static int g_log_on;
static char g_said[65536];
void agent_log(const char *fmt, ...) {
  va_list ap;
  char line[512];
  va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  if (strlen(g_said) + strlen(line) + 2 < sizeof g_said)
    strcat(strcat(g_said, line), "\n");
  if (g_log_on)
    printf("  log: %s\n", line);
}
static void run_to(u64 t);
static u64 g_clock;
static u64 time_stub(void) { return g_clock; }
/* a short sleep lasts about a millisecond on the console */
static int usleep_stub(u32 us) { run_to(g_clock + (us < 1000 ? 1000 : us + 60)); return 0; }
static int trigger_stub(void *eq, s32 id, void *u);
int (*sceKernelUsleep)(u32) = (int (*)(u32))usleep_stub;
u64 (*sceKernelGetProcessTime)(void) = time_stub;
int (*sceKernelTriggerUserEvent)(void *, s32, void *) = (void *)trigger_stub;
static int add_stub(void *eq, s32 id) { (void)eq, (void)id; return 0; }
int (*sceKernelAddUserEvent)(void *, s32) = (void *)add_stub;
struct vr_state g_vr;
struct agent_header tgovr_hdr;
struct agent_shared g_shared;
struct astro_cfg g_astro;
vrset_live g_vrset;
static u32 g_refresh_n;
static u64 g_refresh_at;
u32 gen1_refreshes(void) { return g_refresh_n; }
u64 gen1_refresh_us(void) { return g_refresh_at; }
void waitprof_stalls(u64 us, const char *why) { (void)us, (void)why; }
void vr2_say_where(const char *why) { (void)why; }
void defaults_report(void) {}
void calib_tick(void) {} /* calib.c: Blood & Truth only */
static int g_half;
int vr2_half_rate(void) { return g_half; }

#include "engine.c"
#include "rate_clock_src.inc"

/* ---------------------------------------------------------------- the game and the headset */
enum { WAIT_START, WAIT_VBLANK, WAIT_FLIP, WAIT_START_END };
static struct {
  int kind, need;
  double cpu, gpu;      /* us a frame */
  int limiter;          /* it paces on t.MaxFPS too (0 there: 60) */
  int unity;            /* its events a frame follow g_unity_mode */
} G;
static float g_max_fps[2];
static int g_unity_mode, g_unity_calls;

static struct {
  int pending[4], got;  /* events: raised and not yet waited for (once), counted for this frame */
  double busy_until;    /* the CPU's part */
  int running;
  double gpu_free, last_start;
  u64 pose[64];
  double done[64];      /* when frame n's pictures are drawn */
  u32 sent, pick, taken; /* frames handed over; picked up by the headset's thread; on their way to the headset */
  u32 events, at_phase_n;
  double phase_sum, event_gap_min, last_event;
} S;
static struct { u32 shown, again, refreshes; double age; u32 last; } H;
static double g_next_refresh, g_poll_at, g_end;
static int g_vr_on_at, g_made_run;

static int trigger_stub(void *eq, s32 id, void *u) {
  (void)u;
  const int kind = eq == (void *)0x10 ? WAIT_START : eq == (void *)0x20 ? WAIT_START_END : eq == (void *)0x30 ? WAIT_VBLANK : WAIT_FLIP;
  (void)id;
  if (kind == WAIT_START) {
    S.events++;
    S.phase_sum += (double)(g_clock - g_refresh_at), S.at_phase_n++;
    const double gap = (double)g_clock - S.last_event;
    if (S.last_event && gap < S.event_gap_min)
      S.event_gap_min = gap;
    S.last_event = (double)g_clock;
  }
  S.pending[kind] = 1;
  return 0;
}

static void game_at(double now) {
  const double period = 1001000.0 / rate_hz();
  if (S.running) {
    if (now < S.busy_until)
      return;
    /* the frame's commands go to the GPU and the headset's library */
    const u32 n = S.sent++ & 63;
    S.gpu_free = fmax(S.gpu_free, now) + G.gpu;
    S.done[n] = S.gpu_free;
    g_vr.frame[(g_vr.frame_w + 1) & 3].flip_arg = S.sent;
    g_vr.frame_w++, g_vr.frames_in++;
    S.running = 0;
  }
  if (S.pending[G.kind]) {
    S.pending[G.kind] = 0, S.got++;
  }
  const int need = G.unity ? (g_unity_mode == 60 ? 2 : 1) : G.need;
  if (S.got < need && S.sent > 1) /* (the first frames wait for nothing) */
    return;
  /* a game has at most two frames under way */
  if (S.sent >= 2 && S.done[(S.sent - 2) & 63] > now)
    return;
  if (G.limiter) {
    const double least = 1e6 / (g_max_fps[0] > 0 ? g_max_fps[0] : 60);
    if (now - S.last_start < least - 20)
      return;
  }
  S.got = 0, S.running = 1, S.last_start = now;
  S.busy_until = now + G.cpu;
  S.pose[S.sent & 63] = (u64)now;
  (void)period;
}

static void run_to(u64 t) {
  while (g_clock < t) {
    g_clock += 20;
    const double now = (double)g_clock;
    if (now >= g_end)
      g_shared.cmd = CMD_QUIT;
    const double period = 1001000.0 / rate_hz();
    if (now >= g_next_refresh) {
      g_next_refresh += period;
      g_refresh_n++, g_refresh_at = g_clock;
      H.refreshes++;
      if (S.taken != H.last)
        H.shown++, H.age += now - (double)S.pose[(S.taken - 1) & 63], H.last = S.taken;
      else
        H.again++;
    }
    game_at(now);
    if (now >= g_poll_at) { /* the headset's thread (vr2.c game_loop): the newest frame, when it is drawn */
      g_poll_at = now + 1000;
      if (S.pick == S.taken)
        S.pick = S.sent; /* (then its wait for the label) */
      if (S.pick != S.taken && S.done[(S.pick - 1) & 63] <= now) {
        S.taken = S.pick;
        rate_frame(S.pose[(S.taken - 1) & 63], !g_made_run);
      }
    }
  }
}

static void fresh(int rate, int later) {
  memset(&S, 0, sizeof S), memset(&H, 0, sizeof H), memset(&g_rt, 0, sizeof g_rt), memset((void *)&g_shared, 0, sizeof g_shared);
  memset(&g_vr, 0, sizeof g_vr), memset(&g_engine_in, 0, sizeof g_engine_in);
  S.event_gap_min = 1e9;
  g_clock = 5000000, g_next_refresh = 5004000, g_poll_at = 0;
  g_refresh_n = 0, g_refresh_at = 0, g_half = 0, g_made_run = 0;
  g_vrset.n = VRSET_N, vrset_defaults(g_vrset.v);
  g_vrset.v[VRSET_RATE] = (float)rate, g_vrset.v[VRSET_LATER] = (float)later;
  g_vr.start_eq = (void *)0x10, g_vr.start_id = 1, g_vr.end_eq = (void *)0x20, g_vr.end_id = 2;
  g_vr.vbl_eq = (void *)0x30, g_vbl[0].eq = (void *)0x30, g_vbl[0].moved = 1;
  g_vr.flip_eq = (void *)0x40;
  g_vr.vr_active = 1, g_vr.refresh_code = 0x0d;
  g_max_fps[0] = g_max_fps[1] = 0, g_unity_mode = 60, g_unity_calls = 0;
  g_said[0] = 0;
}

/* `seconds` more; what came out in them */
static struct out { double fps, again, age, events, phase, gap; } run(double seconds) {
  memset(&H, 0, sizeof H), H.last = S.taken;
  S.events = S.at_phase_n = 0, S.phase_sum = 0, S.event_gap_min = 1e9;
  g_end = (double)g_clock + seconds * 1e6;
  g_shared.cmd = 0;
  vblank_thread(0);
  return (struct out){H.shown / seconds, 100.0 * H.again / H.refreshes, H.age / (H.shown ? H.shown : 1) / 1000,
                      S.events / seconds, S.phase_sum / (S.at_phase_n ? S.at_phase_n : 1), S.event_gap_min};
}
static void say(const char *what, struct out o) {
  printf("%-58s %6.1f a second, %4.1f%% again, %4.1f ms old; %5.1f start events a second, %4.0f us after a refresh\n", what,
         o.fps, o.again, o.age, o.events, o.phase);
}

/* ---------------------------------------------------------------- an Unreal console manager and a float variable */
static u64 k_var_vt[16], k_con_vt[32];
static struct { u64 *vt; char pad[0x5c]; float value[2]; } k_var __attribute__((aligned(16)));
static struct { u64 *vt; } k_con;
static u64 k_manager;
static int k_finds;
static u64 fake_find(u64 self, const u16 *name, int track) {
  char n[80] = {0};
  for (int i = 0; i < 79 && name[i]; i++)
    n[i] = (char)name[i];
  k_finds++;
  return self == (u64)&k_con && !strcmp(n, "t.MaxFPS") && !track ? (u64)&k_var : 0;
}
static u64 fake_as_float(u64 self) { return self == (u64)&k_var ? (u64)g_max_fps : 0; }
static void fake_change(int fps) { g_unity_mode = fps, g_unity_calls++; }
static int fake_rate(void) { return g_unity_mode; }

int main(int argc, char **argv) {
  g_log_on = argc > 1;
  struct out o, was;
  const double at120 = 120 / 1.001, at90 = 90 / 1.001;

  G = (typeof(G)){WAIT_START, 2, 3000, 4000};
  fresh(0, 0), o = run(10), say("as it is: two events a frame", o);
  EXPECT(fabs(o.fps - at120 / 2) < 1 && fabs(o.events - at120) < 1 && o.phase < 1100, "nothing set: 60 frames, an event a refresh, at once after it");
  EXPECT(!strstr(g_said, "rate:"), "nothing said about it");
  g_vr.refresh_code = 0x23, run(1), o = run(5), say("as it is: the game's own 90 mode", o);
  EXPECT(fabs(o.events - at90) < 1, "nothing set: the game's own refresh rate");

  static const char *const kinds[] = {"start events", "vblanks", "flips"};
  for (int k = 0; k < 3; k++)
    for (int rate = 120; rate >= 90; rate -= 30) {
      char what[80];
      G = (typeof(G)){k, 2, 3000, 4000};
      fresh(rate, 0), run(6), o = run(10);
      snprintf(what, sizeof what, "%d asked: a game that waits for two %s", rate, kinds[k]), say(what, o);
      EXPECT(fabs(o.fps - rate / 1.001) < 1 && o.again < 1, "a frame for every refresh");
    }

  G = (typeof(G)){WAIT_START, 2, 3000, 10500};
  fresh(120, 0), run(6), o = run(60), say("120 asked: 10.5 ms of GPU work a frame", o);
  EXPECT(o.fps > 59 && o.again > 46 && o.again < 51.5, "a game too heavy for it: an even 60, next to no tries");
  EXPECT(strstr(g_said, "too much for it") != 0, "the log says so");

  G = (typeof(G)){WAIT_START, 2, 3000, 4000, 1};
  fresh(120, 0), run(6), o = run(10), say("120 asked: an engine with a limiter at 60", o);
  EXPECT(o.fps < 61, "a limiter nobody lifts holds it at 60");
  k_con_vt[0x88 / 8] = (u64)fake_find, k_var_vt[0x40 / 8] = (u64)fake_as_float;
  k_con.vt = k_con_vt, k_var.vt = k_var_vt, k_manager = 0;
  fresh(120, 0);
  g_engine_in = (struct engine_in){.size = sizeof g_engine_in, .con = {.manager = (u64)&k_manager, .find = 0x88, .as_int = 0x38, .as_float = 0x40}};
  o = run(3);
  EXPECT(g_max_fps[0] == 0 && k_finds == 0, "no console manager yet: nothing is called");
  k_manager = (u64)&k_con;
  run(6), o = run(10), say("120 asked: Unreal, its limiter kept at the refresh", o);
  EXPECT(fabs(o.fps - at120) < 1, "a frame for every refresh");
  EXPECT(fabs(g_max_fps[0] - 119.88f) < 0.01f && g_max_fps[1] == g_max_fps[0] && k_finds == 1, "t.MaxFPS: 119.88 for both threads, found once");
  g_max_fps[0] = 60, run(1);
  EXPECT(g_max_fps[0] > 119, "written again when the game sets it back");

  G = (typeof(G)){WAIT_VBLANK, 2, 3000, 4000, 0, 1};
  fresh(90, 0);
  g_engine_in = (struct engine_in){.size = sizeof g_engine_in, .unity_change = (u64)fake_change, .unity_rate = (u64)fake_rate};
  run(6), o = run(10), say("90 asked: Unity's own mode", o);
  EXPECT(fabs(o.fps - at90) < 1 && g_unity_mode == 90 && g_unity_calls == 1, "ChangeOutputModeHMD(90), once");
  EXPECT(fabs(o.events - at90) < 2, "then an event a refresh is enough");
  g_unity_mode = 60, run(1), run(6), o = run(5);
  EXPECT(g_unity_mode == 90 && g_unity_calls == 2 && fabs(o.fps - at90) < 1, "again when the game goes back to 60");
  fresh(90, 0);
  g_engine_in = (struct engine_in){.size = 8, .unity_change = (u64)fake_change, .unity_rate = (u64)fake_rate};
  run(4);
  EXPECT(g_unity_calls == 0, "a payload of another version: nothing of its is used");

  static const struct { const char *what; double cpu, gpu, newer; } late[] = {
    {"a quick game at 60", 1500, 1500, 1.5}, {"a game that just misses a refresh, at 60", 3000, 7500, 2.0}, {"a game with nothing to spare", 2000, 5000, -0.2}};
  for (int i = 0; i < 3; i++) {
    char what[80];
    G = (typeof(G)){WAIT_START, 2, late[i].cpu, late[i].gpu};
    fresh(0, 0), run(3), was = run(10), say(late[i].what, was);
    fresh(0, 1), run(6), o = run(10), snprintf(what, sizeof what, "less delay: %s", late[i].what), say(what, o);
    EXPECT(o.fps > was.fps - 0.5 && o.age < was.age - late[i].newer, "as many frames, %.1f ms newer", was.age - o.age);
    EXPECT(fabs(o.events - at120) < 1, "still one event a refresh");
  }
  G = (typeof(G)){WAIT_START, 2, 1500, 1500}, fresh(0, 1), run(6);
  g_vrset.v[VRSET_LATER] = 0, run(1), o = run(3);
  EXPECT(o.phase < 1100, "switched off in the game: at once after the refresh again");
  G = (typeof(G)){WAIT_START, 2, 2000, 1500};
  fresh(120, 0), run(6), was = run(10), say("120 asked: a quick game", was);
  fresh(120, 1), run(8), o = run(10), say("120 asked, less delay: the same", o);
  EXPECT(o.fps > at120 - 1 && o.age < was.age + 0.1, "both at once: still a frame a refresh, no older (%.1f, %.1f ms)", was.age, o.age);
  G = (typeof(G)){WAIT_START, 2, 2000, 2500};
  fresh(0, 1), g_made_run = 1, run(4), o = run(5);
  EXPECT(o.phase < 1100, "made pictures fill in: their timing, no later start");

  G = (typeof(G)){WAIT_START, 2, 3000, 4000};
  fresh(120, 1), g_astro.on = 1, run(4), o = run(5), g_astro.on = 0;
  EXPECT(fabs(o.fps - at120 / 2) < 1 && o.phase < 1100, "Astro Bot with its own extras: left to them");
  fresh(120, 0), g_vr.vr_active = 0, o = run(5);
  EXPECT(fabs(o.events - at120) < 1, "out of VR: an event a refresh");
  printf("%s: test_rate_clock\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
