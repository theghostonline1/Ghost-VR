/* libSceMove (PS Move controllers) on PS VR2 Sense controllers, and the old camera trackers
 * (libSceMoveTracker, libScePadTracker) and libSceDepth, which have no camera to work on.
 *
 * A Move's buttons from a Sense controller: the trigger is T, the grip button is the Move button,
 * the controller's own two face buttons are themselves and the stick gives the other two (up
 * triangle, down cross, left square, right circle); Options is START, Create is SELECT. Move 0 is
 * the right hand and Move 1 the left; PROFILE_MOVE_SWAP (the app's Swap hands) turns that round, since
 * games take Move 0 as either hand and a PS4 player could hold the wands either way. Its pose comes from
 * vr.c (the Sense pose moved to the sphere and turned to the Move's axes).
 * The player can keep the stick off the buttons (vr.ini movestick), or have the Sense pair as the game's DualShock 4
 * instead (gamepad, aim.c): the Moves then read as not connected.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"

#define MOVE_HANDLE_BASE 0x4d0000
#define MAX_MOVES 4

static struct {
  volatile u32 inited;
  struct {
    u32 open;
    s32 user, type, index;
    u8 sphere[3];
    u8 motor;
    s32 counter;
    struct move_data last;
  } m[MAX_MOVES];
} g_mv;

/* 1 for the right hand: index 0, or index 1 when the profile swaps them */
static int right_hand(s32 index) { return !(index & 1) ^ !!(vr_profile() & PROFILE_MOVE_SWAP); }

int move_side_of_handle(s32 handle) {
  u32 i = (u32)(handle - MOVE_HANDLE_BASE);
  if (i >= MAX_MOVES || !g_mv.m[i].open)
    return -1;
  return right_hand(g_mv.m[i].index);
}

/* The Sense controllers are the PS VR2 player's: Moves another user opens (Dreams opens them for
 * every signed-in user) read as not connected, as on a PS4 where that user has none. */
static int players_move(u32 i) {
  if (sense_is_pad())
    return 0;
  s32 u = g_vr.user_id >= 0 ? g_vr.user_id : g_mv.m[0].user;
  return g_mv.m[i].user == u;
}

s32 h_sceMoveInit(void) {
  LOG("move: Init");
  g_mv.inited = 1;
  return 0;
}
s32 h_sceMoveTerm(void) {
  LOG("move: Term");
  memset(&g_mv, 0, sizeof g_mv);
  return 0;
}

s32 h_sceMoveOpen(s32 user, s32 type, s32 index) {
  if (!g_mv.inited)
    return MOVE_ERR_NOT_INIT;
  if (index < 0 || index > 1)
    return MOVE_ERR_INVALID_PORT;
  for (int i = 0; i < MAX_MOVES; i++)
    if (g_mv.m[i].open && g_mv.m[i].user == user && g_mv.m[i].index == index &&
        g_mv.m[i].type == type)
      return MOVE_ERR_ALREADY_OPENED;
  for (int i = 0; i < MAX_MOVES; i++)
    if (!g_mv.m[i].open) {
      memset(&g_mv.m[i], 0, sizeof g_mv.m[i]);
      g_mv.m[i].open = 1, g_mv.m[i].user = user, g_mv.m[i].type = type, g_mv.m[i].index = index;
      LOG("move: Open(user %d, type %d, index %d) -> 0x%x (%s Sense controller)", user, type,
          index, MOVE_HANDLE_BASE + i, right_hand(index) ? "right" : "left");
      /* a Move game needs the buttons before its first VR frame (Dreams' controller and camera
       * screens come first) */
      sense_start_early();
      return MOVE_HANDLE_BASE + i;
    }
  return MOVE_ERR_MAX_CONTROLLERS;
}

s32 h_sceMoveClose(s32 handle) {
  u32 i = (u32)(handle - MOVE_HANDLE_BASE);
  if (i >= MAX_MOVES || !g_mv.m[i].open)
    return MOVE_ERR_INVALID_HANDLE;
  g_mv.m[i].open = 0;
  return 0;
}
/* A Sense trigger as the Move's T, 0..255. The pad's L2/R2 bit sets on a light pull and this used to read it as a
 * full one: Iron Man VR's thrusters follow how far T is pulled and "triggers always boost" (report 273); 413's
 * trigger lines are only ever 0 or 255 with the trigger held through the flight. As PS5XR does
 * (psvr2.c sense_trigger, Beat Saber PC 403): once the analog channel has moved, T is the analog value; a
 * trigger whose analog channel never moved keeps the bit standing for a full pull. */
static u32 move_trigger(u32 analog, int bit, u8 *seen) {
  if (analog > 10)
    *seen = 1;
  if (!*seen && bit && analog < 128)
    return 255;
  return analog;
}


s32 h_sceMoveIsValidHandle(s32 handle) { return move_side_of_handle(handle) >= 0; }

/* The stick as one of the Move's face buttons: the way it is pushed most, so a push a little off the straight isn't two
 * of them, held until it comes back some way. `was` is what it pressed at the last read. */
static u32 stick_button(float x, float y, u32 was) {
  const float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
  const u32 way = ax > ay ? (x < 0 ? MOVE_BTN_SQUARE : MOVE_BTN_CIRCLE) : y < 0 ? MOVE_BTN_CROSS : MOVE_BTN_TRIANGLE;
  const float far = ax > ay ? ax : ay, near = ax > ay ? ay : ax;
  if (was && was != way && far - near < 0.15f && far > 0.45f)
    return was; /* on the line between two: the one it has */
  return far > (was == way ? 0.45f : 0.6f) ? way : 0;
}

static int read_one(s32 handle, struct move_data *d) {
  int side = move_side_of_handle(handle);
  if (side < 0)
    return MOVE_ERR_INVALID_HANDLE;
  u32 i = (u32)(handle - MOVE_HANDLE_BASE);
  struct sense_state s;
  struct tracked t;
  memset(d, 0, sizeof *d);
  if (!players_move(i) || !sense_read(side, 0, &s) || !s.connected) {
    d->timestamp = (s64)now_us();
    d->counter = g_mv.m[i].counter;
    d->accelerometer[1] = 1.0f;
    return (s32)0x80ee0008; /* not connected */
  }
  vr_move_pose(side, 0, &t);
  /* motion sensors in the Move's own frame: gravity (+1 g up at rest) and the turn rate */
  float q[4];
  vr_move_imu_frame(t.pose.rot, q);
  float x = q[0], y = q[1], z = q[2], w = q[3];
  d->accelerometer[0] = 2 * (x * y + w * z);
  d->accelerometer[1] = 1 - 2 * (x * x + z * z);
  d->accelerometer[2] = 2 * (y * z - w * x);
  vr_world_to_local(q, t.ang_vel, d->gyro);
  /* The Sense controller's own IMU, measured 10-31 (research/03 sec. 4): accelerometer in g,
   * gyro in rad/s, Move's axes = (x, -z, y) of the Sense's. The pose-derived gravity above stays
   * only for a controller that reports no IMU; the pose's angular velocity reads zero on PS VR2,
   * so before this Move games had no gyro at all. */
  float am = s.imu_acc[0] * s.imu_acc[0] + s.imu_acc[1] * s.imu_acc[1] + s.imu_acc[2] * s.imu_acc[2];
  if (am > 0.01f) {
    d->accelerometer[0] = s.imu_acc[0];
    d->accelerometer[1] = -s.imu_acc[2];
    d->accelerometer[2] = s.imu_acc[1];
    d->gyro[0] = s.imu_gyro[0];
    d->gyro[1] = -s.imu_gyro[2];
    d->gyro[2] = s.imu_gyro[1];
  }
  {
    /* Sony's Move frame is the one above turned a half turn about x: Dreams, which fuses the raw
     * sensors itself (MmTracker), drew its imps upside down until it was (console 11-16, the user in
     * the headset). The 10-31 mapping only matched TGOVR's own pose frame, which games that track
     * through Sony's libraries never check. A half turn about one axis keeps that axis and negates
     * the other two (a proper rotation: the gyro turns with the gravity). The profile's RX/RY/RZ add
     * one more, for comparison (RX gives back the old frame). */
    u32 pf = vr_profile();
    int extra = (pf & PROFILE_MOVE_IMU_RX) ? 0 : (pf & PROFILE_MOVE_IMU_RY) ? 1 : (pf & PROFILE_MOVE_IMU_RZ) ? 2 : -1;
    for (int pass = 0; pass < 2; pass++) {
      int keep = pass ? extra : 0;
      if (keep < 0)
        continue;
      for (int a = 0; a < 3; a++)
        if (a != keep) {
          d->accelerometer[a] = -d->accelerometer[a];
          d->gyro[a] = -d->gyro[a];
        }
    }
    static u32 said;
    if (!said && extra >= 0) {
      said = 1;
      LOG("move: motion sensors turned a further half turn about %c (profile)", "xyz"[extra]);
    }
  }
  u32 b = s.buttons, o = 0;
  const u32 L2 = 0x100, R2 = 0x200, L1 = 0x400, R1 = 0x800, TRI = 0x1000, CIR = 0x2000,
            CRO = 0x4000, SQU = 0x8000, OPT = 0x8, L3 = 0x2, R3 = 0x4, CREATE = 0x1;
  if (b & (L1 | R1))
    o |= MOVE_BTN_MOVE;
  if (b & TRI)
    o |= MOVE_BTN_TRIANGLE;
  if (b & CIR)
    o |= MOVE_BTN_CIRCLE;
  if (b & CRO)
    o |= MOVE_BTN_CROSS;
  if (b & SQU)
    o |= MOVE_BTN_SQUARE;
  if (b & OPT)
    o |= MOVE_BTN_START;
  if (b & CREATE)
    o |= MOVE_BTN_SELECT;
  if (b & (L3 | R3))
    o |= side ? MOVE_BTN_START : MOVE_BTN_SELECT;
  /* a PS4 reset the view when START was held on a Move (vr.c vr_options_held): only the Sense
   * controller's own Options, not a stick press that also reads as START */
  vr_options_held(1 + (side & 1), (b & OPT) != 0, side ? "Options held on the right Move" : "Options held on the left Move");
  const u32 own = o;
  static u32 stuck[MAX_MOVES];
  stuck[i] = setting(VRSET_MOVESTICK) != 0 ? 0 : stick_button(s.stick[0], s.stick[1], stuck[i]);
  o |= stuck[i];
  static u8 analog_seen[2];
  u32 trig = move_trigger(s.trigger, (b & (L2 | R2)) != 0, &analog_seen[side & 1]);
  if (trig > 20)
    o |= MOVE_BTN_T;
  /* a game that reads its Moves says so, and which presses the stick made (VR Karts, report 114: its
   * left stick pressed face buttons and no line showed through which controller). T is in before
   * the comparison: compared without it, a held trigger logged "buttons 0x0" on every read and the
   * 40 lines were gone in a second (reports 218, 220: no press after that showed). After those 40,
   * each Move's presses still show in its 10 s line. */
  static u32 changes, first[MAX_MOVES];
  if (!first[i & 3]) {
    first[i & 3] = 1;
    LOG("move: the game reads Move %u", i);
  }
  if ((u16)o != g_mv.m[i].last.buttons && changes < 40) {
    changes++;
    LOG("move: %u buttons 0x%x (0x%x of them from the stick), trigger %u", i, o, o & ~own & ~MOVE_BTN_T, trig);
  }
  /* every 10 s per Move the game reads: how often, every button it saw pressed, the deepest trigger
   * (Beat Saber 220: "can't choose region" and no line said whether a press reached the game) */
  static struct { u64 since; u32 reads, seen, tmax; } sum[MAX_MOVES];
  u64 now = now_us();
  if (!sum[i].since)
    sum[i].since = now;
  sum[i].reads++, sum[i].seen |= o, sum[i].tmax = trig > sum[i].tmax ? trig : sum[i].tmax;
  if (now - sum[i].since >= 10000000) {
    LOG("move: %u in 10 s: %u reads, buttons seen 0x%x, trigger up to %u", i, sum[i].reads, sum[i].seen,
        sum[i].tmax);
    sum[i].since = now, sum[i].reads = sum[i].seen = sum[i].tmax = 0;
  }
  d->buttons = (u16)o;
  d->trigger = (u16)trig;
  d->timestamp = (s64)now_us();
  d->counter = ++g_mv.m[i].counter;
  d->temperature = 30.0f;
  g_mv.m[i].last = *d;
  return 0;
}

s32 h_sceMoveReadStateLatest(s32 handle, struct move_data *d) {
  if (!d)
    return MOVE_ERR_INVALID_ARG;
  if (!g_mv.inited)
    return MOVE_ERR_NOT_INIT;
  return read_one(handle, d);
}

/* samples newer than `since`, newest last */
s32 h_sceMoveReadStateRecent(s32 handle, s64 since, struct move_data *d, s32 *count) {
  if (!d || !count)
    return MOVE_ERR_INVALID_ARG;
  if (!g_mv.inited)
    return MOVE_ERR_NOT_INIT;
  s32 rc = read_one(handle, d);
  *count = rc == 0 && d->timestamp > since ? 1 : 0;
  return rc;
}
s32 h_sceMoveReadStateRecentForTracker(s32 handle, s64 since, struct move_data *d, s32 *count) {
  return h_sceMoveReadStateRecent(handle, since, d, count);
}

s32 h_sceMoveSetLightSphere(s32 handle, u8 r, u8 g, u8 b) {
  u32 i = (u32)(handle - MOVE_HANDLE_BASE);
  if (i >= MAX_MOVES || !g_mv.m[i].open)
    return MOVE_ERR_INVALID_HANDLE;
  u8 *c = g_mv.m[i].sphere;
  /* A lit sphere is for tracking: the Sense controllers go on VrTracker2 also for a game that finds
   * the spheres in the camera's pictures itself instead of registering them (Dreams' MmTracker). */
  if ((r | g | b) && !g_vr.wants_sense) {
    g_vr.wants_sense = 1;
    LOG("move: the game lights a sphere: Sense controllers tracked");
  }
  if (c[0] != r || c[1] != g || c[2] != b) {
    static u32 n;
    LOG_FIRST(n, 16, "move: 0x%x sphere %u %u %u", handle, r, g, b);
  }
  c[0] = r, c[1] = g, c[2] = b;
  return 0;
}
s32 h_sceMoveSetLightSphereForTracker(s32 handle, u8 r, u8 g, u8 b) {
  return h_sceMoveSetLightSphere(handle, r, g, b);
}
s32 h_sceMoveResetLightSphere(s32 handle) { return h_sceMoveSetLightSphere(handle, 0, 0, 0); }

int move_camera_spheres(struct cam_sphere *out, int max) {
  int n = 0;
  for (u32 i = 0; i < MAX_MOVES && n < max; i++) {
    const u8 *c = g_mv.m[i].sphere;
    if (!g_mv.m[i].open || !players_move(i) || !(c[0] | c[1] | c[2]))
      continue;
    int side = right_hand(g_mv.m[i].index);
    if (!sense_connected(buttons_side(side)))
      continue;
    /* where the sphere is; a controller PS VR2 doesn't see is held at the player's side (vr.c),
     * where a PS Camera would see it */
    struct tracked t;
    vr_move_pose(side, 0, &t);
    memcpy(out[n].pos, t.pose.pos, 12);
    out[n].radius = 0.0225f;
    memcpy(out[n].rgb, c, 3);
    n++;
  }
  return n;
}

s32 h_sceMoveSetVibration(s32 handle, u8 motor) {
  int side = move_side_of_handle(handle);
  if (side < 0)
    return MOVE_ERR_INVALID_HANDLE;
  u32 i = (u32)(handle - MOVE_HANDLE_BASE);
  side = buttons_side(side); /* the controller the player holds it with */
  if (feel_hand(side, (float)motor / 255.0f) || g_mv.m[i].motor != motor) {
    g_mv.m[i].motor = motor;
    sense_vibrate(side, (float)motor / 255.0f, 0);
  }
  return 0;
}

s32 h_sceMoveGetDeviceInfo(s32 handle, struct move_device_info *info) {
  if (!info)
    return MOVE_ERR_INVALID_ARG;
  if (move_side_of_handle(handle) < 0)
    return MOVE_ERR_INVALID_HANDLE;
  info->sphere_radius = 0.0225f; /* the Move's sphere is 45 mm across */
  info->accelerometer_offset[0] = 0.0f;
  info->accelerometer_offset[1] = -0.07f;
  info->accelerometer_offset[2] = 0.0f;
  return 0;
}

s32 h_sceMoveGetExtensionPortInfo(s32 handle, u8 *info) {
  if (!info)
    return MOVE_ERR_INVALID_ARG;
  memset(info, 0, 0x28); /* nothing in the extension port */
  return 0;
}
s32 h_sceMoveSetExtensionPortOutput(s32 handle, void *d) { return 0; }
s32 h_sceMoveGetCalibrationInfo(s32 handle, void *info) { return 0; }
s32 h_sceMoveWriteCalibrationInfo(s32 handle, void *info) { return 0; }
s32 h_sceMoveSetCalibrationMode(s32 handle, s32 mode) { return 0; }
s32 h_sceMoveIsReproductionModel(s32 handle) { return 0; }
s32 h_sceMoveGetDeviceId(s32 handle, s32 *id) {
  int side = move_side_of_handle(handle);
  if (id)
    *id = side < 0 ? -1 : 1 - side;
  return side < 0 ? (s32)MOVE_ERR_INVALID_HANDLE : 0;
}
s32 h_sceMoveGetBluetoothAddress(s32 handle, u8 *addr) {
  int side = move_side_of_handle(handle);
  if (side < 0)
    return MOVE_ERR_INVALID_HANDLE;
  if (addr) {
    static const u8 k[6] = {0x00, 0x06, 0xf7, 0x56, 0x52, 0x00};
    memcpy(addr, k, 6);
    addr[5] = (u8)side;
  }
  return 0;
}

/* ---------------------------------------------------------------- camera trackers */
/* libScePadTracker / libSceMoveTracker find light bars and spheres in camera pictures: there is
 * no camera picture, so they answer "not tracked" (zeroed states). */
s32 h_scePadTrackerInit(u64 a, u64 b, s32 c, s32 d) { return 0; }
s32 h_scePadTrackerTerm(void) { return 0; }
s32 h_scePadTrackerUpdate(void *p) { return 0; }
s32 h_scePadTrackerCalibrate(void) { return 0; }
s32 h_scePadTrackerGetWorkingMemorySize(u32 *a, u32 *b) {
  if (a)
    *a = 0x10000;
  if (b)
    *b = 0x10000;
  return 0;
}
s32 h_scePadTrackerReadState(s32 handle, u8 *st) {
  if (!st)
    return (s32)0x80c40003;
  memset(st, 0, 0x18);
  return 0;
}

s32 h_sceMoveTrackerInit(u64 a, u64 b, s32 c, s32 d) { return 0; }
s32 h_sceMoveTrackerTerm(void) { return 0; }
s32 h_sceMoveTrackerGetWorkingMemorySize(s32 *a, u32 *b) {
  if (a)
    *a = 0x10000;
  if (b)
    *b = 0x10000;
  return 0;
}
s32 h_sceMoveTrackerCameraUpdate(s32 a, void *b) { return 0; }
s32 h_sceMoveTrackerControllersUpdate(void *a) { return 0; }
s32 h_sceMoveTrackerCalibrateReset(void) { return 0; }
s32 h_sceMoveTrackerCalibrateYaw(s32 a, void *b) { return 0; }
s32 h_sceMoveTrackerGetState(s32 handle, u32 a, u8 *st) {
  if (!st)
    return (s32)0x80ef0003;
  memset(st, 0, 160); /* the whole record (AnyPS5 measured 160 bytes), not just its head */
  return 0;
}
s32 h_sceMoveTrackerGetVersion(void) { return 2; /* as the FW */ }
