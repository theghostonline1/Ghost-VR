// SPDX-License-Identifier: GPL-3.0-or-later
// How fast a Move turns, as a PS VR game reads it from sceVrTrackerGetResult (angular velocity +0x58, angular
// acceleration +0x64), on a simulated PS5. PS VR's camera tracker gave both; PS VR2's tracker reads zero for a Sense
// controller's turn (LESSONS, measured 10-31) and TGOVR passed that on and never gave the acceleration (-DOLD: 1.4.10's
// vr.c and vrtracker.c, 7ddfa6b: a wrist turning at 115 deg/s reaches the game as 0, reproduced). Blood & Truth's lock
// picks are turned with both wrists (706 708 715 717: the lock never opened) and the game copies both values into its
// record of each Move (1.10 eboot 0x100bee0, 1.11 0x100bab0, at +0x174 and +0x188: record +0x88 and +0x94). The
// agent's real vr.c, vrtracker.c and move.c, a Sense pair on a simulated clock at 60 fps, and the decrypted eboots
// GVR_BT_110 / GVR_BT_111 (kept outside the repo; without them only TGOVR's side is checked). What the lock's script
// asks for is in the game's data, so this shows what reaches the game, not that the lock opens.
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "eboot_map.h"

static int fails, checks;
#define EXPECT(what, cond) do { checks++; if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } else printf("ok   %s\n", what); } while (0)
static char g_log[1 << 16];
void agent_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  size_t n = strlen(g_log);
  if (n < sizeof g_log - 512)
    vsnprintf(g_log + n, sizeof g_log - n, fmt, ap), strcat(g_log, "\n");
  va_end(ap);
}
int agent_snprintf(char *out, size_t n, const char *fmt, ...) { /* vr.c's head watch */
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(out, n, fmt, ap);
  va_end(ap);
  return r;
}
static u64 g_clock = 50000000;
static u64 time_stub(void) { return g_clock; }
u64 (*sceKernelGetProcessTime)(void) = time_stub;
struct vr_state g_vr = {.ipd = 0.063f, .user_id = 1};
struct agent_header tgovr_hdr;
vrset_live g_vrset;
u32 vr_profile(void) { return 0; }
int hand_palm(int side, float p[3]) { (void)side, (void)p; return 0; }
/* the headset: still, the player seated */
int vr2_head_pose(u64 t, float p[3], float q[4]) {
  (void)t;
  p[0] = 0.02f, p[1] = 1.1f, p[2] = -0.09f, q[0] = q[1] = q[2] = 0, q[3] = 1;
  return 1;
}
int vr2_device_pose(int w, u64 t, float p[3], float q[4], float v[3], float a[3]) { (void)w, (void)t, (void)p, (void)q, (void)v, (void)a; return 0; }
/* The Sense pair, as PS VR2 reports it: held in front, each turning about its own aim axis (-Z, a wrist turning a pick)
 * at g_rate rad/s from g_t0, the tracker's angular velocity zero (as measured), the controller's own gyro the turn. */
static float g_rate[2], g_angle[2];
static u64 g_t0;
static int g_snap; /* a tracking jump: the right one's orientation reads a half turn off for one moment */
static void turn_state(int side, float q[4]) {
  float a = g_angle[side];
  if (g_snap && side)
    a += (float)M_PI;
  q[0] = q[1] = 0, q[2] = sinf(a / 2), q[3] = cosf(a / 2);
}
int sense_read(int side, u64 t, struct sense_state *s) {
  (void)t;
  memset(s, 0, sizeof *s);
  s->connected = s->tracked = 1;
  s->pos[0] = side ? 0.2f : -0.2f, s->pos[1] = 0.9f, s->pos[2] = -0.4f;
  turn_state(side, s->rot);
  s->imu_acc[1] = 1.0f;
  s->imu_gyro[1] = g_rate[side];
  return 1;
}
int sense_connected(int side) { (void)side; return 1; }
int sense_is_pad(void) { return 0; }
void sense_vibrate(int side, float amp, u32 ms) { (void)side, (void)amp, (void)ms; }
void sense_start_early(void) {}
int buttons_side(int side) { return side; }
int feel_hand(int side, float amp) { (void)side, (void)amp; return 0; }
int menu_open(void) { return 0; }
u32 vr2_made_delay(void) { return 0; }
void graphics_tick(int status) { (void)status; }
int buttons_crouched(void) { return 0; }
int vr2_tracking_live(void) { return 1; }
void agent_tick(void) {}
void astro_head_pose(const float w[3], u64 now) { (void)w, (void)now; }
void hand_wanted(void) {}
#include "vr.c" /* run.sh: the agent's own, or 1.4.10's with -DOLD */
#include "standin.c"
#include "comfort.c"
#include "move.c"
#include "vrtracker.c"

/* -- the game ------------------------------------------------------------------------------------------------- */
static const struct build {
  const char *env, *name;
  u64 convert;
} k_builds[] = {
    {"GVR_BT_110", "1.10", 0x100bee0},
    {"GVR_BT_111", "1.11", 0x100bab0},
};
static u8 *g_game;
static const struct build *g_build;
static int game(const struct build *b) {
  u8 *e = eboot_map(getenv(b->env));
  if (!e)
    return 0;
  /* the code read by hand: mov rax, [rsi+0x58]; mov ecx, [rsi+0x60]; mov [rdi+0x88], rax (and +0x64 -> +0x94) */
  static const u8 copy_w[] = {0x48, 0x8b, 0x46, 0x58, 0x8b, 0x4e, 0x60, 0x48, 0x89, 0x87, 0x88, 0x00, 0x00, 0x00},
                  copy_a[] = {0x48, 0x8b, 0x46, 0x64, 0x8b, 0x4e, 0x6c, 0x48, 0x89, 0x87, 0x94, 0x00, 0x00, 0x00},
                  start[] = {0x48, 0x8b, 0x46, 0x10, 0x48, 0x89, 0x87, 0xa0, 0x00, 0x00, 0x00};
  if (memcmp(e + b->convert, start, sizeof start) || memcmp(e + b->convert + 0x174, copy_w, sizeof copy_w) ||
      memcmp(e + b->convert + 0x188, copy_a, sizeof copy_a)) {
    printf("FAIL %s: not the code these addresses were read from\n", b->name);
    fails++;
    return 0;
  }
  g_game = e, g_build = b;
  return 1;
}

/* What the game holds for a Move after its tracker poll: its own copy with the game, else the result itself. Indexed
 * by hand (0 left, 1 right); the game's first Move (index 0, handle 0x4d0000) is the right one, as every report says
 * ("move: Open(user .., type 0, index 0) -> 0x4d0000 (right Sense controller)"). */
static s32 handle_of(int side) { return MOVE_HANDLE_BASE + (side ? 0 : 1); }
static u8 g_record[2][0x400];
static struct vrt_result g_r[2];
static void game_poll(int side) {
  struct vrt_get_result_param p = {.size = sizeof p, .handle = handle_of(side), .usage_type = 1};
  h_sceVrTrackerGetResult(&p, &g_r[side]);
  if (g_game)
    ((void (*)(u8 *, const struct vrt_result *, u32))(g_game + g_build->convert))(g_record[side], &g_r[side], VRT_DEVICE_MOVE);
}
static void told(int side, float w[3], float a[3]) {
  if (g_game) {
    memcpy(w, g_record[side] + 0x88, 12);
    memcpy(a, g_record[side] + 0x94, 12);
  } else {
    memcpy(w, g_r[side].ang_vel, 12);
    memcpy(a, g_r[side].ang_acc, 12);
  }
}
static float len(const float v[3]) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

/* a frame at 60 fps: the game reads its Moves (sceMove and its tracker poll) and its head */
static float g_peak[2];
static void frames(double seconds) {
  struct move_data m;
  struct tracked head;
  for (int n = (int)(seconds * 60); n > 0; n--) {
    g_clock += 16667;
    for (int side = 0; side < 2; side++) {
      g_angle[side] += g_rate[side] * 0.016667f;
      h_sceMoveReadStateLatest(handle_of(side), &m);
      game_poll(side);
      float w[3], a[3];
      told(side, w, a);
      if (len(w) > g_peak[side])
        g_peak[side] = len(w);
    }
    vr_get_pose(1, 0, &head);
  }
}

static void run(const char *who) {
  printf("-- %s\n", who);
  g_log[0] = 0;
  memset(g_record, 0, sizeof g_record);
  g_rate[0] = g_rate[1] = 0;
  vr_recenter();
  frames(5); /* VR starts, the seat settles */
  float w[3], a[3];
  told(1, w, a);
  EXPECT("held still: the game is told no turn", len(w) < 0.01f);
  /* both wrists turn the picks: the right one 2 rad/s (115 deg/s) one way, the left one 1 rad/s back */
  g_rate[1] = 2.0f, g_rate[0] = -1.0f;
  frames(0.05);
  told(1, w, a);
  float start_acc = len(a);
  frames(1);
  told(1, w, a);
  float wl[3], al[3];
  told(0, wl, al);
#ifdef OLD
  EXPECT("1.4.10: a wrist turning at 115 deg/s reaches the game as 0 (706 708 715 717)", len(w) == 0 && len(wl) == 0);
  EXPECT("1.4.10: and no angular acceleration, starting or not", start_acc == 0 && len(a) == 0);
#else
  printf("     right told %.3f rad/s (%.3f %.3f %.3f), left %.3f; acceleration at the start %.1f rad/s2\n", len(w), w[0], w[1],
         w[2], len(wl), start_acc);
  EXPECT("the right wrist turning at 2 rad/s: the game is told 2 rad/s (within 5%)", fabsf(len(w) - 2.0f) < 0.1f);
  EXPECT("  about the controller's own aim axis (the game's z, seated facing ahead)", fabsf(w[2]) > 0.95f * len(w));
  EXPECT("  the left one 1 rad/s the other way", fabsf(len(wl) - 1.0f) < 0.05f && wl[2] * w[2] < 0);
  EXPECT("  starting to turn: an angular acceleration; turning steadily: almost none", start_acc > 10.0f && len(a) < 2.0f);
#endif
  /* a tracking jump: the right one's orientation reads a half turn off for one frame */
  g_peak[1] = 0, g_snap = 1, frames(1.0 / 60), g_snap = 0, frames(0.5);
#ifndef OLD
  EXPECT("a tracking jump (a half turn in one frame) is not taken for a turn", g_peak[1] < 2.5f);
#endif
  /* the player recentres while turning: the seat's new yaw is no turn either */
  g_peak[1] = 0;
  vr_recenter();
  frames(5);
#ifndef OLD
  EXPECT("a new seat while turning: no spike", g_peak[1] < 2.5f);
#endif
  /* the wrists stop */
  g_rate[0] = g_rate[1] = 0;
  frames(1);
  told(1, w, a);
  EXPECT("stopped: no turn again", len(w) < 0.01f);
  /* the log's 10 s summary says what the game was told, the tracker's and the gyro's (706 708 715 717 had none) */
  g_rate[1] = 2.0f;
  frames(11);
  g_rate[1] = 0;
#ifdef OLD
  EXPECT("1.4.10: the 10 s line says nothing of the turn", !strstr(g_log, "turned up to"));
#else
  const char *line = strstr(g_log, "move: right Sense fastest in 10 s");
  const char *turn = line ? strstr(line, "turned up to ") : 0;
  int to_game = 0, tracker = -1, gyro = 0;
  if (turn)
    sscanf(turn, "turned up to %d deg/s to the game, %d from the tracker, %d by its own gyro", &to_game, &tracker, &gyro);
  printf("     %.*s\n", turn ? (int)strcspn(turn, "\n") : 0, turn ? turn : "");
  EXPECT("the 10 s line: 115 deg/s to the game, 0 from the tracker, 115 by its own gyro",
         to_game >= 109 && to_game <= 121 && tracker == 0 && gyro >= 114 && gyro <= 116);
#endif
}

int main(void) {
  h_sceMoveInit(), h_sceMoveOpen(1, 0, 0), h_sceMoveOpen(1, 0, 1);
  h_sceVrTrackerRegisterDevice(VRT_DEVICE_MOVE, MOVE_HANDLE_BASE);
  h_sceVrTrackerRegisterDevice(VRT_DEVICE_MOVE, MOVE_HANDLE_BASE + 1);
  int games = 0;
  for (size_t i = 0; i < sizeof k_builds / sizeof *k_builds; i++) {
    if (!game(&k_builds[i]))
      continue;
    games++;
    run(k_builds[i].name);
  }
  if (!games) {
    g_game = 0;
    run("without the game (GVR_BT_110, GVR_BT_111: Blood & Truth's decrypted eboots)");
  }
  if (fails) {
    printf("test_move_turn: %d of %d FAILED\n", fails, checks);
    return 1;
  }
  printf("test_move_turn: %d ok%s\n", checks, games ? "" : " (the game's own code skipped)");
  return 0;
}
