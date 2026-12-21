// SPDX-License-Identifier: GPL-3.0-or-later
// Blood & Truth's "look at the square" screen (reports 212 335 695 698 701 702: the calibration ends, the player stays
// on it) on a simulated PS5, with the game's own code. Its HeadsetPositionInCameraCalibration (1.10 eboot 0x1d7c400,
// 1.11 0x1d7b240) says the head is in place ("in the square", the event at its +0x88) only when the tracker poll's copy
// of the headset's result (1.10 0x100bee0, 1.11 0x100bab0, into 0x2d38498) has the headset tracked, at least one of
// its lights in the chosen camera's picture, and all of them inside the box the game's script set (+0x70 .. +0x7c).
// TGOVR's sceVrTrackerGetResult gave no lights (-DOLD: 1.4.8's vrtracker.c, fe22672), so it never said so. The agent's
// real vrtracker.c answers here; the headset's places are 702's own ("-> game" lines, camera space). The decrypted
// eboots are GVR_BT_110 / GVR_BT_111 (kept outside the repo); without them only TGOVR's side is checked.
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
static u64 g_clock = 50000000;
static u64 time_stub(void) { return g_clock; }
u64 (*sceKernelGetProcessTime)(void) = time_stub;
struct vr_state g_vr = {.ipd = 0.063f, .user_id = 1};
void agent_tick(void) {}
void astro_head_pose(const float w[3], u64 now) { (void)w, (void)now; }
void hand_wanted(void) {}
void vr_recenter(void) {}
void vr_reset_controller(u32 type, s32 handle) { (void)type, (void)handle; }
/* the headset, where vr.c would put it in camera space (the seat is 0 0 1.5) */
static float g_head[3] = {0, 0, 1.5f};
static u32 g_status = VRT_STATUS_TRACKING;
void vr_device_pose(u32 type, s32 handle, u64 time, struct tracked *o) {
  (void)type, (void)handle, (void)time;
  memset(o, 0, sizeof *o);
  memcpy(o->pose.pos, g_head, sizeof g_head);
  o->pose.rot[3] = 1, o->head = o->pose, o->eye[0] = o->eye[1] = o->pose;
  o->status = g_status, o->quality = 9;
}
#include "vrtracker.c" /* run.sh: the agent's own, or 1.4.8's with -DOLD */

static struct vrt_result g_r;
static void tracker_reads(void) {
  struct vrt_get_result_param p = {.size = sizeof p, .handle = 0x0f000000, .usage_type = 1};
  g_clock += 16667;
  h_sceVrTrackerGetResult(&p, &g_r);
}

/* -- the game ------------------------------------------------------------------------------------------------- */
static const struct build {
  const char *env, *name;
  u64 convert, square, memcpy_stub, fire, guard, state;
} k_builds[] = {
    {"GVR_BT_110", "1.10", 0x100bee0, 0x1d7c400, 0x2141300, 0x10ebf60, 0x2988f80, 0x2d38498},
    {"GVR_BT_111", "1.11", 0x100bab0, 0x1d7b240, 0x2140130, 0x10ebb30, 0x2988f80, 0x2d38498},
};
static u64 g_guard = 0x1122334455667788ull, *g_guard_at = &g_guard;
static const void *g_fired;
static int g_fires;
static void game_fire(const void *event, u64 a, u64 b, u64 c, u64 d) { (void)a, (void)b, (void)c, (void)d, g_fired = event, g_fires++; }
static void *game_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
static void nothing(void *self) { (void)self; }
static u8 *g_game;
static const struct build *g_build;
static int game(const struct build *b) {
  u8 *e = eboot_map(getenv(b->env));
  if (!e)
    return 0;
  /* the code is the one read by hand: the copy takes the lights (+0x1d8, +0x1f8), the square reads the copy */
  static const u8 conv_start[] = {0x48, 0x8b, 0x46, 0x10, 0x48, 0x89, 0x87, 0xa0, 0x00, 0x00, 0x00, 0x83, 0x7e, 0x20, 0x04},
                  conv_count[] = {0x8b, 0x86, 0xd8, 0x01, 0x00, 0x00}, conv_light[] = {0x48, 0x8b, 0x8e, 0xf8, 0x01, 0x00, 0x00},
                  sq_start[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x53, 0x48, 0x81, 0xec, 0xc8, 0x01, 0x00, 0x00},
                  sq_tracked[] = {0x83, 0x7d, 0xdc, 0x04}; /* cmp [copy +0x1bc], 4 */
  int count = 0, light = 0, tracked = 0;
  for (u64 at = 0; at < 0x80; at++) {
    count |= !memcmp(e + b->convert + at, conv_count, sizeof conv_count);
    light |= !memcmp(e + b->convert + at, conv_light, sizeof conv_light);
    tracked |= !memcmp(e + b->square + at, sq_tracked, sizeof sq_tracked);
  }
  int32_t d;
  memcpy(&d, e + b->square + 0x1d, 4); /* lea rsi, [rip + d]: the copy the square reads */
  if (memcmp(e + b->convert, conv_start, sizeof conv_start) || !count || !light || memcmp(e + b->square, sq_start, sizeof sq_start) ||
      !tracked || b->square + 0x21 + (u64)(int64_t)d != b->state || e[b->memcpy_stub] != 0xff) {
    printf("FAIL %s: not the code these addresses were read from\n", b->name);
    fails++;
    return 0;
  }
  eboot_put(e, b->guard, (u64)g_guard_at, 8); /* __stack_chk_guard */
  eboot_stub(e, b->memcpy_stub, (const void *)game_memcpy);
  eboot_stub(e, b->fire, (const void *)game_fire);
  g_game = e, g_build = b;
  return 1;
}

/* the game's HeadsetPositionInCameraCalibration, as its script set it up: a box in one camera's picture */
static void *g_vtable[0x40];
static u8 g_square[0x100], g_in[16], g_out[16];
static void square_setup(u32 camera, float x0, float y0, float x1, float y1) {
  memset(g_square, 0, sizeof g_square);
  g_vtable[0xe8 / 8] = g_vtable[0xf0 / 8] = (void *)nothing;
  *(void **)g_square = g_vtable;
  float box[4] = {x0, y0, x1, y1};
  memcpy(g_square + 0x70, box, sizeof box);
  *(void **)(g_square + 0x88) = g_in, *(void **)(g_square + 0x98) = g_out;
  memcpy(g_square + 0xa4, &camera, 4);
}
/* one frame: the tracker poll copies the headset's result, the square looks at the copy; what it fired */
static const void *frame(void) {
  tracker_reads();
  ((void (*)(u8 *, const struct vrt_result *, u32))(g_game + g_build->convert))(g_game + g_build->state, &g_r, 0);
  g_fired = 0;
  ((u8 (*)(void *))(g_game + g_build->square))(g_square);
  return g_fired;
}
static int in_square(void) { return g_square[0xa0]; }

/* 702's head, camera space ("vr: head tracker ... -> game x y z") */
static const float k_702[][3] = {
    {0.0000f, 0.0000f, 1.5000f},  /* 19:53:39.960, the seat */
    {-0.0028f, -0.0055f, 1.4916f}, /* 19:53:41.845 */
    {0.0006f, -0.1010f, 1.4121f}, /* 19:53:48.875 */
};
static const float k_702_away[3] = {0.2588f, 0.5434f, 0.5205f}; /* 19:53:58.874: leant in, looking up and round */

static void run(const char *who) {
  printf("-- %s\n", who);
  for (u32 camera = 0; camera < 2; camera++) {
    /* a square round the middle of the picture; the script's own sizes are in the game's data, not its code */
    square_setup(camera, 0.35f, 0.35f, 0.65f, 0.65f);
    g_status = VRT_STATUS_TRACKING;
    memcpy(g_head, k_702[0], sizeof g_head);
    g_fires = 0;
    const void *first = frame();
    for (int n = 0; n < 120; n++)
      frame();
#ifdef OLD
    EXPECT(camera ? "1.4.8, right camera: the head is never in the square (the screen stays, 702)"
                  : "1.4.8, left camera: the head is never in the square (the screen stays, 702)",
           !first && g_fires == 0 && !in_square());
#else
    EXPECT(camera ? "right camera: the seated head is in the square at once, one event" : "left camera: the seated head is in the square at once, one event",
           first == g_in && g_fires == 1 && in_square());
    int all = 1;
    for (unsigned i = 1; i < sizeof k_702 / sizeof *k_702; i++) {
      memcpy(g_head, k_702[i], sizeof g_head);
      all &= !frame() && in_square();
    }
    EXPECT("  702's head as it looked at the screen stays in it, no events", all);
    memcpy(g_head, k_702_away, sizeof g_head);
    EXPECT("  leant in and looking up (702 19:53:58): out of the picture, the square says so", frame() == g_out && !in_square());
    memcpy(g_head, k_702[0], sizeof g_head);
    EXPECT("  back on the seat: in again", frame() == g_in && in_square());
    g_status = VRT_STATUS_NOT_TRACKING;
    EXPECT("  headset not tracked: out (no lights, and the copy says not tracked)", frame() == g_out && !in_square());
    g_status = VRT_STATUS_TRACKING;
    frame();
#endif
  }
}

int main(void) {
  /* TGOVR's side, with or without the game */
  g_vr.hmd_tracker_handle = 0x0f000000;
  tracker_reads();
#ifdef OLD
  EXPECT("1.4.8: the headset's result has no lights in either picture", g_r.number_of_led_result[0] == 0 && g_r.number_of_led_result[1] == 0);
#else
  EXPECT("the seat (0 0 1.5): one light in each picture, at the middle (0.5, 0.5)",
         g_r.number_of_led_result[0] == 1 && g_r.number_of_led_result[1] == 1 && g_r.led[0][0].rx == 0.5f && g_r.led[0][0].ry == 0.5f &&
             g_r.led[1][0].rx == 0.5f && g_r.led[1][0].ry == 0.5f && g_r.led[0][0].x == 0.5f && g_r.timestamp_of_led_result == g_clock);
  EXPECT("  and the log says the picture has it", strstr(g_log, "vrt: the PS Camera's picture has the headset's light") != 0);
  /* the edges of Sony's camera view (play_area_at): 0.777 m to each side and 0.4857 m up and down a metre out */
  float u, v;
  const float right[3] = {0.777f, 0, 1.0f}, up[3] = {0, 0.4856f, 1.0f}, behind[3] = {0, 0, -0.5f}, past[3] = {0.8f, 0, 1.0f};
  EXPECT("a metre out, 0.777 m to the side: the picture's edge (1, 0.5)", hmd_lights_at(right, &u, &v) && fabsf(u - 1.0f) < 0.001f && v == 0.5f);
  EXPECT("a metre out, 0.4856 m up: the top edge (0.5, 0)", hmd_lights_at(up, &u, &v) && u == 0.5f && fabsf(v) < 0.001f);
  EXPECT("past the side or behind the camera: no light", !hmd_lights_at(past, &u, &v) && !hmd_lights_at(behind, &u, &v));
  /* a lean: the light moves with the head, mirrored as the player sees the picture (right of the seat, right of the middle) */
  const float lean[3] = {0.1f, 0.05f, 1.5f};
  EXPECT("0.1 m right and 0.05 m up of the seat: (0.543, 0.466)", hmd_lights_at(lean, &u, &v) && fabsf(u - 0.5429f) < 0.001f && fabsf(v - 0.4657f) < 0.001f);
  g_status = VRT_STATUS_NOT_TRACKING;
  tracker_reads();
  EXPECT("headset not tracked: no lights", g_r.number_of_led_result[0] == 0 && g_r.number_of_led_result[1] == 0);
  g_status = VRT_STATUS_TRACKING;
#endif
  int games = 0;
  for (size_t i = 0; i < sizeof k_builds / sizeof *k_builds; i++) {
    if (!game(&k_builds[i]))
      continue;
    games++;
    run(k_builds[i].name);
  }
  if (fails) {
    printf("test_bt_camera: %d of %d FAILED\n", fails, checks);
    return 1;
  }
  printf("test_bt_camera: %d ok%s\n", checks, games ? "" : " (the game's own code skipped)");
  return 0;
}
