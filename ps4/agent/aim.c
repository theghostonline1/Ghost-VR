/* The PS VR Aim controller from the two Sense controllers (PLAN A5, research/03 sec. 4).
 * A game finds the Aim by opening libScePad's special port (type 2) and reading its device class
 * (Gun, 9) from scePadGetControllerInformation (Farpoint); its buttons then come from scePadRead /
 * scePadReadState on that handle and its pose from VrTracker's gun device (vrtracker.c: the right
 * Sense controller, -Z along the barrel). On PS5 nothing answers on the special port, so the handle
 * here is ours. The Aim has a DualShock 4's buttons and two sticks: the Sense controllers already
 * report DualShock 4 bits for their own half (01d sec. 4.1), so the hands' bits OR together, each
 * hand's trigger is its L2 / R2, and the motion sensors are the right Sense's (measured 10-31: g,
 * rad/s, a pad's axes: +Y up, -Z forward).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"
#include "sense_pad.h"

#define PAD_PORT_SPECIAL 2
#define PAD_CLASS_STANDARD 0
#define PAD_CLASS_GUN 9
#define AIM_HANDLE 0x41494d00 /* "AIM" */

static volatile u32 g_aim_open;
static s32 g_aim_user;
static u32 g_aim_count;

int aim_handle(s32 h) { return h == AIM_HANDLE && g_aim_open; }

/* A real special controller wins over the Aim. The PS5's own special port does answer when one is
 * plugged in (a racing wheel, class 6; a flight stick, 8; libScePad keeps them there for PS4 games),
 * so the Aim's open also opens Sony's port for that user, and while a controller of a special class
 * is connected on it, every call on the Aim's handle goes to that port: the game finds its wheel
 * (DRIVECLUB VR, DiRT Rally) as on a PS4. With nothing there the Aim answers as before. */
static s32 g_real = -1;
static s32 g_real_class = -1; /* the real port's class while one is connected, else -1 */

static int real_on(void) {
  static u64 next;
  if (g_real < 0)
    return 0;
  u64 now = now_us();
  if (now >= next) {
    if (!HAVE_REAL(scePadGetControllerInformation) || !HAVE_REAL(scePadReadState) || !HAVE_REAL(scePadRead)) {
      agent_request(CMD_RESOLVE);
      if (!HAVE_REAL(scePadGetControllerInformation) || !HAVE_REAL(scePadReadState) || !HAVE_REAL(scePadRead)) {
        static u32 n;
        LOG_FIRST(n, 2, "pad: the console's pad calls have no address yet (%p %p %p): the Aim answers",
                  REAL_FN(scePadGetControllerInformation), REAL_FN(scePadReadState), REAL_FN(scePadRead));
        next = now + 2000000;
        return 0;
      }
    }
    u8 info[0x1c];
    memset(info, 0, sizeof info);
    s32 rc = CALL_REAL(s32(*)(s32, u8 *), scePadGetControllerInformation, g_real, info);
    s32 cls = rc == 0 && info[0xc] ? *(s32 *)(info + 0x10) : -1;
    if (cls == PAD_CLASS_STANDARD)
      cls = -1; /* only a special class is a controller the game looks for there */
    if (cls != g_real_class)
      LOG("pad: the special port (handle 0x%x) %s (info -> 0x%x, connected %u, class %d)", g_real,
          cls >= 0 ? "has a controller: the game gets it, not the Aim" : "has nothing: the Aim answers", rc, info[0xc],
          *(s32 *)(info + 0x10));
    g_real_class = cls;
    next = now + 500000;
  }
  return g_real_class >= 0;
}

/* Sony's libScePad gives one special handle per user: a second open by that user is
 * ALREADY_OPENED (0x80920004, measured on a PS4 Pro by AnyPS5's survey; the code is in the 13.60
 * PS4 libScePad). Farpoint's UE4 pad layer opens the special port again before every standard pad
 * and closes whatever handle it gets, so a second handle here closed the Aim (research/03 sec. 4).
 * The one Aim belongs to the first user who opens it; other users get Sony's own special port.
 * With no Sense controller on, the port reads as a PS4's does with no Aim plugged in: open, not
 * connected, class Standard, so the game plays with the pad in hand (a DualSense, 11-01: Farpoint
 * sat on the Aim's calibration otherwise). It connects as the Gun once a Sense controller is on. */
s32 h_scePadOpen(s32 user, s32 type, s32 index, const void *param) {
  if (type == PAD_PORT_SPECIAL && index == 0 && (!g_aim_open || user == g_aim_user)) {
    if (g_aim_open)
      return (s32)0x80920004;
    sense_poll();
    int ok = sense_connected(1) || sense_connected(0);
    g_real = CALL_ORIG(s32(*)(s32, s32, s32, const void *), scePadOpen, user, type, index, param);
    static u32 n; /* Farpoint opens it again before every pad */
    LOG_FIRST(n, 2, "aim: scePadOpen(special) -> %s; the console's special port -> 0x%x",
              ok ? "the Aim (two Sense controllers)" : "no Sense controller on: not connected for now", g_real);
    if (g_real < 0)
      g_real = -1;
    g_real_class = -1;
    g_aim_user = user;
    g_aim_open = 1;
    return AIM_HANDLE;
  }
  s32 h = CALL_ORIG(s32(*)(s32, s32, s32, const void *), scePadOpen, user, type, index, param);
  static u32 n;
  LOG_FIRST(n, 8, "pad: Open(user 0x%x, type %d, index %d) -> 0x%x", user, type, index, h);
  return h;
}

s32 h_scePadClose(s32 h) {
  if (aim_handle(h)) {
    g_aim_open = 0;
    if (g_real >= 0)
      CALL_ORIG(s32(*)(s32), scePadClose, g_real);
    g_real = g_real_class = -1;
    return 0;
  }
  return CALL_ORIG(s32(*)(s32), scePadClose, h);
}

/* The Sense pair is the game's DualShock 4, by the player's choice (vr.ini gamepad = 1): the game has no Move and no
 * Aim, as on a PS4 with none switched on, and takes its DualShock 4 controls (sense_into_pad). */
int sense_is_pad(void) { return (int)setting(VRSET_GAMEPAD) == 1; }
/* ... or by itself in a game with no Move and no Aim controller, unless the player has that off */
static int pair_is_pad(void) {
  int way = (int)setting(VRSET_GAMEPAD);
  return way == 1 || (way == 0 && !g_vr.wants_sense && !g_aim_open);
}

/* One press, one action. A game that has two Moves tracked and never the Aim reads the Aim as one more controller beside
 * them: Borderlands 2 VR (report 668) adds every controller's buttons and sticks up, so each Sense press came twice, as
 * the Move's button and as the Aim's, and a pushed stick both walked and pressed a Move button ("inputs overlap");
 * Blood & Truth took the first press as the Move's and the Aim's at once. While that is so the Aim is there, with
 * nothing pressed. Its sticks are the game's only with the stick left a stick (VRSET_MOVESTICK), and then they are no
 * Move buttons (move.c). A game that has the Aim tracked, now or before, gets all of it. */
static int aim_beside_moves(void) { return vrt_tracks(VRT_DEVICE_MOVE) && !vrt_tracked(VRT_DEVICE_GUN); }

/* is a Sense controller on? read again at most every 0.5 s, as the game may not read a pad that
 * isn't connected */
static int aim_connected(void) {
  static u64 next;
  static int was = -1;
  u64 now = now_us();
  if (now >= next) {
    struct sense_state s;
    sense_read(0, 0, &s);
    sense_read(1, 0, &s);
    next = now + 500000;
  }
  int on = !sense_is_pad() && (sense_connected(0) || sense_connected(1));
  if (on != was)
    LOG("aim: %s", on ? "a Sense controller is on: the Aim is connected" : "no Sense controller on: the Aim is not connected");
  was = on;
  return on;
}

/* ScePadControllerInformation: touch pad {float density, u16 x, u16 y}, stick dead zones (2),
 * connectionType, connectedCount, connected, device class (s32 at +0x10), reserved */
s32 h_scePadGetControllerInformation(s32 h, u8 *info) {
  if (!aim_handle(h)) {
    s32 rc = CALL_ORIG(s32(*)(s32, u8 *), scePadGetControllerInformation, h, info);
    if (rc == 0 && info && !info[0xc] && player_pad_handle(h) && pair_is_pad() && (sense_connected(0) || sense_connected(1)))
      info[0xb] = info[0xc] = 1; /* the DualSense is off: the Sense pair is the controller (sense_into_pad) */
    return rc;
  }
  if (real_on())
    return CALL_ORIG(s32(*)(s32, u8 *), scePadGetControllerInformation, g_real, info);
  if (!info)
    return (s32)0x80920001;
  memset(info, 0, 0x1c);
  float density = 44.86f;
  memcpy(info, &density, 4);
  *(u16 *)(info + 4) = 1920, *(u16 *)(info + 6) = 942;
  info[8] = info[9] = 13;
  int on = aim_connected();
  info[0xa] = 0;                      /* local */
  info[0xb] = (u8)on;                 /* connected count */
  info[0xc] = (u8)on;                 /* connected */
  *(s32 *)(info + 0x10) = on ? PAD_CLASS_GUN : PAD_CLASS_STANDARD;
  return 0;
}

static u8 stick8(float v) {
  int i = (int)(v * 127.0f + 128.0f);
  return (u8)(i < 0 ? 0 : i > 255 ? 255 : i);
}

/* A game with no Move and no Aim controller reads only its DualShock 4: Invasion! (report 213) never saw a press but PS
 * at its select screen while its player held the Sense controllers. Their buttons (each its own half of the DualShock
 * 4's bits already, as the Aim takes them), sticks and triggers are added to the DualSense's own: a stick or trigger
 * the Sense moves further wins, the DualSense keeps working as it is, and a game with Moves or the Aim is left
 * alone unless the player has it so (pair_is_pad). The D-pad is Options held with the left stick pushed, or Create with
 * the right one (core/sense_pad.h, as in a PC game), and Create by itself is the touch pad's click: a DualShock 4
 * gives a game no Share button. With the DualSense off the pair is the controller by itself. */
#define PAD_BTN_TOUCH 0x100000u
static volatile u64 g_pair_used; /* when the pair last pressed or pushed anything */

static u8 further(u8 pad, u8 sense) {
  int a = pad > 128 ? pad - 128 : 128 - pad, b = sense > 128 ? sense - 128 : 128 - sense;
  return b > a ? sense : pad;
}
void sense_into_pad(u8 *d) {
  static spad chord;
  if (!d || !pair_is_pad())
    return;
  struct sense_state l, r;
  sense_read(0, 0, &l);
  sense_read(1, 0, &r);
  int lo = l.connected != 0, ro = r.connected != 0;
  if ((!lo && !ro) || (*(u32 *)d & 0x80000000u)) {
    spad_rest(&chord);
    return;
  }
  if (!d[0x4c]) { /* a controller at rest, held level */
    memset(d, 0, 0x4c);
    d[4] = d[5] = d[6] = d[7] = 128;
    *(float *)(d + 0x18) = 1.0f, *(float *)(d + 0x20) = 1.0f;
    d[0x4c] = 1;
    *(u64 *)(d + 0x50) = now_us();
    d[0x68] = 1;
  }
  float stick[2][2] = {{lo ? l.stick[0] : 0, lo ? l.stick[1] : 0}, {ro ? r.stick[0] : 0, ro ? r.stick[1] : 0}};
  u32 raw = (lo ? l.buttons : 0) | (ro ? r.buttons : 0);
  if (menu_open())
    spad_rest(&chord);
  u32 b = spad_step(&chord, raw, stick, now_us());
  if (b & SPAD_CREATE)
    b = (b & ~SPAD_CREATE) | PAD_BTN_TOUCH;
  *(u32 *)d |= b & 0x7fffffffu; /* the intercepted bit stays the DualSense's */
  for (int i = 0; i < 2; i++) {
    d[4 + 2 * i] = further(d[4 + 2 * i], stick8(stick[i][0]));
    d[5 + 2 * i] = further(d[5 + 2 * i], stick8(-stick[i][1]));
  }
  u32 l2 = l.l2 > r.l2 ? l.l2 : r.l2, r2 = l.r2 > r.r2 ? l.r2 : r.r2;
  if (l2 > d[8])
    d[8] = (u8)l2;
  if (r2 > d[9])
    d[9] = (u8)r2;
  int pushed = 0;
  for (int i = 0; i < 4; i++)
    pushed |= stick[i >> 1][i & 1] > 0.3f || stick[i >> 1][i & 1] < -0.3f;
  if (raw || l2 > 25 || r2 > 25 || pushed)
    g_pair_used = now_us();
  static u32 said;
  if (b && !said++)
    LOG("aim: the Sense controllers' presses go to the game's DualShock 4 too (%s)",
        sense_is_pad() ? "the player's setting: it has no Moves" : "it has no Move or Aim controller");
}

/* With the player's setting the pair is also where the game's DualShock 4 is (vr.c) and how it moves: after the agent
 * has read the DualSense's own for itself (vr_pad_read) */
void sense_motion_into_pad(u8 *d) {
  struct sense_state r;
  struct tracked t;
  if (!d || !sense_is_pad() || !sense_pad_pose(0, &t) || !sense_read(1, 0, &r) || !r.connected)
    return;
  memcpy(d + 0x0c, t.pose.rot, 16);
  memcpy(d + 0x1c, r.imu_acc, 12);
  memcpy(d + 0x28, r.imu_gyro, 12);
}

/* the game's DualShock 4 rumble is felt in the pair: it is the gamepad, and in the player's hands (feel.c) */
int sense_pad_held(u64 now) { return pair_is_pad() && g_pair_used && now - g_pair_used < 30000000; }

/* ScePadData (0x78): buttons, sticks L R {x,y}, analog L2 R2, orientation quat, acceleration,
 * angular velocity, touch data, connected (+0x4c), timestamp (+0x50), ..., connected count (+0x68) */
static void aim_fill(u8 *d) {
  struct sense_state l, r;
  sense_read(0, 0, &l);
  sense_read(1, 0, &r);
  memset(d, 0, 0x78);
  int on = aim_connected();
  *(u64 *)(d + 0x50) = now_us();
  if (!on)
    return;
  const int beside = aim_beside_moves();
  d[4] = d[5] = d[6] = d[7] = 128;
  if (!beside) {
    *(u32 *)d = (l.connected ? l.buttons : 0) | (r.connected ? r.buttons : 0);
    d[8] = (u8)(l.l2 > r.l2 ? l.l2 : r.l2), d[9] = (u8)(l.r2 > r.r2 ? l.r2 : r.r2);
  }
  if (!beside || setting(VRSET_MOVESTICK) != 0) {
    d[4] = stick8(l.stick[0]), d[5] = stick8(-l.stick[1]);
    d[6] = stick8(r.stick[0]), d[7] = stick8(-r.stick[1]);
  }
  static int said = -1;
  static u32 nsaid;
  if (beside != said)
    LOG_FIRST(nsaid, 6, "aim: %s", beside ? "the game has the Moves tracked and not the Aim: the Sense buttons are the Moves' alone"
                                         : "the Sense buttons are the Aim's");
  said = beside;
  struct tracked t;
  vr_device_pose(VRT_DEVICE_GUN, AIM_HANDLE, 0, &t);
  memcpy(d + 0x0c, t.pose.rot, 16);
  memcpy(d + 0x1c, r.imu_acc, 12);
  memcpy(d + 0x28, r.imu_gyro, 12);
  d[0x4c] = 1;
  d[0x68] = 1;
  g_aim_count++;
  /* every 10 s while the game reads the Aim: how often, every button seen, how far each stick went
   * (x, y as the game gets them: 0 left / up, 255 right / down). Borderlands 2 VR 219 reads Moves and
   * the Aim alike, and no line said which one the player's "backwards" left hand came through. */
  static struct { u64 since; u32 reads, seen; u8 lo[4], hi[4]; } a;
  u64 now = now_us();
  if (!a.since || !a.reads) {
    a.since = a.since ? a.since : now;
    memset(a.lo, 255, 4), memset(a.hi, 0, 4);
  }
  a.reads++, a.seen |= *(u32 *)d;
  for (int k = 0; k < 4; k++)
    a.lo[k] = d[4 + k] < a.lo[k] ? d[4 + k] : a.lo[k], a.hi[k] = d[4 + k] > a.hi[k] ? d[4 + k] : a.hi[k];
  if (now - a.since >= 10000000) {
    LOG("aim: in 10 s: %u reads, buttons seen 0x%x, left stick x %u-%u y %u-%u, right stick x %u-%u y %u-%u",
        a.reads, a.seen, a.lo[0], a.hi[0], a.lo[1], a.hi[1], a.lo[2], a.hi[2], a.lo[3], a.hi[3]);
    a.since = now, a.reads = a.seen = 0;
  }
}

/* system.c's pad hooks hand the Aim's handle here: 1 = done, *out the call's result (scePadRead:
 * samples; scePadReadState, state 1: its return code) */
int aim_read(s32 h, u8 *data, s32 num, s32 *out, int state) {
  if (!aim_handle(h))
    return 0;
  if (real_on()) {
    *out = state ? CALL_REAL(s32(*)(s32, u8 *), scePadReadState, g_real, data)
                 : CALL_REAL(s32(*)(s32, u8 *, s32), scePadRead, g_real, data, num);
    return 1;
  }
  if (data && num > 0)
    aim_fill(data);
  *out = state ? 0 : data && num > 0 ? 1 : 0;
  return 1;
}

/* a wheel's or flight stick's values (libScePad parses the pad data's device bytes) */
s32 h_scePadDeviceClassParseData(s32 h, const u8 *data, u8 *out) {
  if (aim_handle(h) && real_on())
    h = g_real;
  return CALL_ORIG(s32(*)(s32, const u8 *, u8 *), scePadDeviceClassParseData, h, data, out);
}

s32 h_scePadDeviceClassGetExtendedInformation(s32 h, u8 *info) {
  if (aim_handle(h) && real_on())
    h = g_real;
  return CALL_ORIG(s32(*)(s32, u8 *), scePadDeviceClassGetExtendedInformation, h, info);
}

s32 h_scePadSetLightBar(s32 h, const void *colour) {
  if (aim_handle(h) && real_on())
    h = g_real;
  else if (aim_handle(h))
    return 0; /* the sphere colour: nothing on PS VR2 to show it */
  return CALL_ORIG(s32(*)(s32, const void *), scePadSetLightBar, h, colour);
}

/* The game's own pad rumble, said when it changes: Iron Man VR's player (report 413) felt rumble "all the time"
 * while TGOVR never got a Move rumble (no sceMoveSetVibration, no sense: vibration line), and a rumble on the
 * DualSense's handle went to the console unseen. */
s32 h_scePadSetVibration(s32 h, const u8 *v) {
  astro_pad_vibration(h, v); /* Astro Bot 1.00's extras: the right trigger shakes with it (astro_pads.c) */
  if (aim_handle(h) && real_on())
    h = g_real;
  else if (aim_handle(h)) {
    if (v) {
      float a = (float)(v[0] > v[1] ? v[0] : v[1]) / 255.0f;
      feel_hand(buttons_side(1), a);
      sense_vibrate(buttons_side(1), a, 0);
    }
    return 0;
  }
  u8 mine[2];
  if (v)
    feel_pad_rumble(h, v, mine); /* the headset and the triggers shake with it, at this game's strength (feel.c) */
  s32 rc = CALL_ORIG(s32(*)(s32, const u8 *), scePadSetVibration, h, v ? mine : v);
  static u32 n;
  static s32 last_h;
  static u8 last[2];
  if (v && (h != last_h || v[0] != last[0] || v[1] != last[1])) {
    last_h = h, last[0] = v[0], last[1] = v[1];
    LOG_FIRST(n, 16, "pad: the game's rumble on pad 0x%x: large %u small %u -> 0x%x", h, v[0], v[1], rc);
  }
  return rc;
}

s32 h_scePadResetOrientation(s32 h) {
  if (aim_handle(h) && real_on())
    h = g_real;
  else if (aim_handle(h))
    return 0;
  return CALL_ORIG(s32(*)(s32), scePadResetOrientation, h);
}
