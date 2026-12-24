/* PS VR side of the head pose: VrTracker2 poses (vr2.c) are moved into the PS VR tracker space
 * the game expects (metres, +X right, +Y up, -Z towards the camera; the player sits 1.5 m in
 * front of it, facing it), the way AstroQuest seats its headset. The controller, which nothing
 * locates, is held in front of the player and turned by its own motion sensors.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "comfort.h"
#include "vr2.h"

void vr_submit_frame(const struct vr_frame *src) {
  u32 seq = g_vr.frame_w + 1;
  struct vr_frame *f = &g_vr.frame[seq & 3];
  memcpy(f, src, sizeof *f);
  f->seq = seq;
  __atomic_store_n(&g_vr.frame_w, seq, __ATOMIC_RELEASE);
}

/* The Move poses' extra turn about the controller's own x the player set for this game (its page in Ghost VR,
 * handangle.txt; Creed 477's gloves 5-8 degrees low), written by the payload as a quaternion. Identity unless set. */
__attribute__((used)) volatile float g_move_tilt[4] = {0.0f, 0.0f, 0.0f, 1.0f};

static float fsqrt(float x) {
  float r;
  __asm__("sqrtss %1, %0" : "=x"(r) : "x"(x));
  return r;
}

static void qmul(const float a[4], const float b[4], float o[4]) {
  float r[4] = {
      a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
      a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
      a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
      a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
  };
  memcpy(o, r, sizeof r);
}

static void qconj(const float q[4], float o[4]) {
  o[0] = -q[0], o[1] = -q[1], o[2] = -q[2], o[3] = q[3];
}

static void qnorm(float q[4]) {
  float m = fsqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
  if (m > 1e-6f)
    for (int i = 0; i < 4; i++)
      q[i] /= m;
}

/* v' = q v q* */
static void qrot(const float q[4], const float v[3], float o[3]) {
  float x = q[0], y = q[1], z = q[2], w = q[3];
  float tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
  o[0] = v[0] + w * tx + (y * tz - z * ty);
  o[1] = v[1] + w * ty + (z * tx - x * tz);
  o[2] = v[2] + w * tz + (x * ty - y * tx);
}

/* yaw-only rotation taking -Z to the forward (fx, fz), and its inverse */
static void yaw_to(float fx, float fz, float yaw[4], float inv[4]) {
  float n = fsqrt(fx * fx + fz * fz), s = 0.0f, c = 1.0f;
  if (n > 1e-4f)
    s = -fx / n, c = -fz / n; /* R_y(a) (0,0,-1) = (-sin a, 0, -cos a) = forward */
  /* quaternion for angle a about +Y: normalize(0, sin a, 0, 1 + cos a) */
  float y = s, w = 1 + c, m = fsqrt(y * y + w * w);
  if (m < 1e-6f)
    y = 1, w = 0, m = 1;
  yaw[0] = 0, yaw[1] = y / m, yaw[2] = 0, yaw[3] = w / m;
  inv[0] = 0, inv[1] = -y / m, inv[2] = 0, inv[3] = w / m;
}

/* ... to q's forward */
static void yaw_of(const float q[4], float yaw[4], float inv[4]) {
  yaw_to(-2 * (q[0] * q[2] + q[1] * q[3]), -(1 - 2 * (q[0] * q[0] + q[1] * q[1])), yaw, inv);
}


/* ---------------------------------------------------------------- the seat */
/* Where the head was and which way it faced (yaw only) at the last reset, in VrTracker2 space,
 * and the one before it: frames drawn just before a change were counted from that one. */
static struct {
  volatile u32 ok, had;
  float pos[3];
  float yaw[4];     /* rotation about +Y taking -Z to the seat's forward */
  float yaw_inv[4]; /* its inverse: tracker -> game */
  float prev_pos[3], prev_yaw[4];
  u64 changed;
  float turn[4];    /* how far the view was turned (TurnView) since the reset */
  volatile u32 gen; /* bumps on every change */
  volatile u32 seq; /* odd while pos, yaw and yaw_inv are written */
  /* the player's own turning (comfort.c): pos and yaw without what "look further" turns on top of them, that in
   * degrees, and where straight ahead was at the reset */
  float own_pos[3], own_yaw[4], neck, ahead;
  /* metres the game sees the head higher (height): 0 until the game took its reset, which counts from the head */
  volatile float lift;
  u64 lift_from, lift_t;
  float high; /* `lift` without what crouching takes off it */
} g_seat = {.turn = {0.0f, 0.0f, 0.0f, 1.0f}};
static const float k_origin[3] = {0.0f, 0.0f, 1.5f};

/* The head: in VrTracker2 space as last read, and in game space as last given to the game. */
static struct {
  float pos[3], rot[4];
  float game_rot[4];
  u32 valid, game_valid;
} g_head;

/* Where the game had the head and the hands when it set its origin. SUPERHOT VR 710 711 ("first lvl ok but then the
 * view in the hub is too far. i cant reach the hemlet", Options didn't help): the hub came after a 4 s load, the game
 * took ResetVrPosition four times in it, two of them from the console itself, which no line named. No line said
 * where the game had the head at any of them, so where it put its origin was not known. A game counts its origin
 * from the head it reads at such a moment: the first read after one and the read a second later are logged, with
 * the seat and the Moves as the game last had them. Up to 48 lines a run. */
static struct {
  const char *volatile why;
  volatile u32 armed;
  u64 at, again; /* when it was armed; when the second line is due (0 = none due) */
  u32 lines;
} g_watch;
static struct {
  float pos[3];
  volatile u32 ok;
} g_move_game[2]; /* each hand as the game last read it: 0 left, 1 right */

void vr_watch_head(const char *why) {
  g_watch.why = why;
  g_watch.at = now_us();
  g_watch.again = 0;
  __atomic_store_n(&g_watch.armed, 1, __ATOMIC_RELEASE);
}

static void watch_line(const char *when, const struct pose *g, u64 now) {
  if (g_watch.lines >= 48)
    return;
  g_watch.lines++;
  const float *q = g->rot, *l = g_move_game[0].pos, *r = g_move_game[1].pos;
  char hands[128] = "no Move read yet";
  if (g_move_game[0].ok || g_move_game[1].ok)
    agent_snprintf(hands, sizeof hands, "left Move %f %f %f, right %f %f %f", l[0], l[1], l[2], r[0], r[1], r[2]);
  LOG("vr: the game's head %s %s (%lu ms on): game %f %f %f facing %f %f, lift %f; seat %f %f %f (%s); %s", when,
      g_watch.why ? g_watch.why : "?", (unsigned long)((now - g_watch.at) / 1000), g->pos[0], g->pos[1], g->pos[2],
      -2 * (q[0] * q[2] + q[1] * q[3]), -(1 - 2 * (q[0] * q[0] + q[1] * q[1])), g_seat.lift, g_seat.pos[0],
      g_seat.pos[1], g_seat.pos[2], g_seat.ok ? "set" : "not set yet", hands);
}

/* each head read the game makes */
static void head_watch(const struct pose *g, u64 now) {
  if (__atomic_exchange_n(&g_watch.armed, 0, __ATOMIC_ACQ_REL)) {
    watch_line("at the first read after", g, now);
    g_watch.again = now + 1000000;
  } else if (g_watch.again && now >= g_watch.again) {
    g_watch.again = 0;
    watch_line("a second after", g, now);
  }
}

/* What a console sends the game when the player resets the view (ResetVrPosition): the game then
 * counts positions from where the head is (its origin). Every seat reset owes the game one, as in
 * AstroQuest, or the game's origin stays where the head was in the old seat: its calibration then
 * draws the controller's outline away from the controller. It goes out once the game has read
 * the head in the new seat. */
static volatile u32 g_reset_owed, g_reset_after, g_hmd_reads;
static void seat_lift_again(u32 us) {
  g_seat.lift = g_seat.high = 0, g_seat.lift_from = now_us() + us;
}
/* The event waits until the seat has held still this long: the tracker settles in the first seconds
 * (Rick and Morty #128: re-seats at 0.06 m before the tracker had a height, after jumps of 0.06 and
 * 0.55 m, and at its own ResetLocalCoordinate, four in 3 s) and Owlchemy's games take the player's
 * height again on each event. Re-seats less than 2 s apart (1.37, 0.27 and 1.32 s there) owe the game one. */
#define RESET_SETTLE_US 2000000

int vr_reset_event(int take) {
  if (!g_reset_owed || (s32)(g_hmd_reads - g_reset_after) < 0 || now_us() - g_seat.changed < RESET_SETTLE_US)
    return 0;
  if (!take)
    return 1;
  u32 had = __atomic_exchange_n(&g_reset_owed, 0, __ATOMIC_ACQ_REL);
  if (had)
    seat_lift_again(500000);
  return had;
}

/* ---- the controller ---- */
static struct {
  volatile u32 ok, realign;
  float q[4];      /* libScePad orientation, latest sample */
  float w[3];      /* its angular velocity, in the controller's frame */
  float align[4];  /* libScePad's frame -> game space (heading) */
  float anchor[3]; /* smoothed head position (game space) */
  float shown[3];  /* where it is reported, gliding to where it is held */
  u64 anchor_t, shown_t;
  u32 anchor_ok, shown_ok;
  u32 own; /* at the player's own place */
  float own_offset[3];
} g_pad = {.realign = 1, .own_offset = {0.0f, -0.30f, -0.45f}};
/* AstroQuest's place for a controller nothing sees: 17 cm below and 50 cm in front of the head.
 * It is also where the game's calibration draws the controller's outline (calibration.xml
 * Position), counted from its origin, which a recentre puts at the head. */
static const float k_pad_offset[3] = {0.0f, -0.17f, -0.50f};

/* The seat as one piece: written by the thread that reads the head, read by any. */
static void seat_put(const float pos[3], const float yaw[4]) {
  __atomic_fetch_add(&g_seat.seq, 1, __ATOMIC_ACQ_REL);
  memcpy(g_seat.pos, pos, 12);
  memcpy(g_seat.yaw, yaw, 16);
  qconj(yaw, g_seat.yaw_inv);
  __atomic_fetch_add(&g_seat.seq, 1, __ATOMIC_ACQ_REL);
}
static void seat_get(float pos[3], float yaw[4], float inv[4]) {
  for (int i = 0; i < 64; i++) {
    u32 a = __atomic_load_n(&g_seat.seq, __ATOMIC_ACQUIRE);
    memcpy(pos, g_seat.pos, 12);
    memcpy(yaw, g_seat.yaw, 16);
    memcpy(inv, g_seat.yaw_inv, 16);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (!(a & 1) && a == g_seat.seq)
      return;
    __builtin_ia32_pause();
  }
}

static void seat_reset(const float p[3], const float q[4]) {
  float yaw[4], inv[4];
  yaw_of(q, yaw, inv);
  if (g_seat.had) {
    memcpy(g_seat.prev_pos, g_seat.pos, 12);
    memcpy(g_seat.prev_yaw, g_seat.yaw, 16);
    /* The controller keeps pointing where it points: its heading counts from the new straight
     * ahead, which is the way the head faced in the old seat. */
    if (g_head.game_valid && !g_pad.realign) {
      float d[4], dinv[4];
      yaw_of(g_head.game_rot, d, dinv);
      qmul(dinv, g_pad.align, g_pad.align);
      qnorm(g_pad.align);
    }
  } else {
    memcpy(g_seat.prev_pos, p, 12);
    memcpy(g_seat.prev_yaw, yaw, 16);
  }
  seat_put(p, yaw);
  memcpy(g_seat.own_pos, p, 12);
  memcpy(g_seat.own_yaw, yaw, 16);
  g_seat.neck = 0, g_seat.ahead = cmf_yaw(q);
  seat_lift_again(10000000); /* a game that never takes its reset: after a while all the same */
  g_seat.turn[0] = g_seat.turn[1] = g_seat.turn[2] = 0.0f, g_seat.turn[3] = 1.0f;
  g_seat.changed = now_us();
  g_seat.had = 1;
  __atomic_fetch_add(&g_seat.gen, 1, __ATOMIC_RELEASE);
  __atomic_store_n(&g_seat.ok, 1, __ATOMIC_RELEASE);
  /* the controller is held in front of the new seat at once */
  g_pad.anchor_ok = g_pad.shown_ok = 0;
  g_reset_after = g_hmd_reads + 2;
  __atomic_store_n(&g_reset_owed, 1, __ATOMIC_RELEASE);
  LOG("vr: seat reset at %f %f %f, facing %f %f", p[0], p[1], p[2], -2 * (q[0] * q[2] + q[1] * q[3]),
      -(1 - 2 * (q[0] * q[0] + q[1] * q[1])));
}

static void to_game(const float seat_pos[3], const float seat_inv[4], const float p[3],
                    const float q[4], struct pose *out) {
  float d[3] = {p[0] - seat_pos[0], p[1] - seat_pos[1], p[2] - seat_pos[2]}, r[3];
  qrot(seat_inv, d, r);
  for (int i = 0; i < 3; i++)
    out->pos[i] = r[i] + k_origin[i];
  out->pos[1] += g_seat.lift;
  qmul(seat_inv, q, out->rot);
}

static void from_game(const float seat_pos[3], const float seat_yaw[4], float lift, const struct pose *g,
                      float p[3], float q[4]) {
  float d[3] = {g->pos[0] - k_origin[0], g->pos[1] - k_origin[1] - lift, g->pos[2] - k_origin[2]}, r[3];
  qrot(seat_yaw, d, r);
  for (int i = 0; i < 3; i++)
    p[i] = r[i] + seat_pos[i];
  qmul(seat_yaw, g->rot, q);
}

/* The head poses the game was given lately, each with the seat it was counted from. Looked at while the player turns
 * or crouches (comfort.c): a smooth turn moves the seat with every read, and the game hands back a pose of a frame or three ago. */
#define GIVEN 64
static struct {
  struct { float pos[3], rot[4], seat[3], yaw[4], lift; volatile u64 t; } e[GIVEN];
  volatile u32 n;
  volatile u64 until; /* looked at until then: a moment past the last turn */
} g_given;

static void given_note(const struct pose *g) {
  u64 now = now_us();
  u32 i = __atomic_fetch_add(&g_given.n, 1, __ATOMIC_ACQ_REL) % GIVEN;
  __atomic_store_n(&g_given.e[i].t, 0, __ATOMIC_RELEASE);
  memcpy(g_given.e[i].pos, g->pos, 12);
  memcpy(g_given.e[i].rot, g->rot, 16);
  memcpy(g_given.e[i].seat, g_seat.pos, 12);
  memcpy(g_given.e[i].yaw, g_seat.yaw, 16);
  g_given.e[i].lift = g_seat.lift;
  __atomic_store_n(&g_given.e[i].t, now, __ATOMIC_RELEASE);
}

/* 1 = the seat of the pose nearest to g the game was given lately (its own prediction or an eye's pose may be a little
 * off the one it read). */
static int given_by(const struct pose *g, float seat[3], float yaw[4], float *lift) {
  u64 now = now_us();
  if (now >= g_given.until)
    return 0;
  float best = 0.0046f; /* 6 cm, or 4 degrees */
  int at = -1;
  for (int i = 0; i < GIVEN; i++) {
    u64 t = __atomic_load_n(&g_given.e[i].t, __ATOMIC_ACQUIRE);
    if (!t || now - t > 250000)
      continue;
    const float *p = g_given.e[i].pos, *r = g_given.e[i].rot;
    float dx = p[0] - g->pos[0], dy = p[1] - g->pos[1], dz = p[2] - g->pos[2];
    float dot = r[0] * g->rot[0] + r[1] * g->rot[1] + r[2] * g->rot[2] + r[3] * g->rot[3];
    float off = dx * dx + dy * dy + dz * dz + 3.7f * (1.0f - dot * dot);
    if (off < best)
      best = off, at = i;
  }
  if (at < 0)
    return 0;
  memcpy(seat, g_given.e[at].seat, 12);
  memcpy(yaw, g_given.e[at].yaw, 16);
  *lift = g_given.e[at].lift;
  return 1;
}

/* A render pose back to VrTracker2 space, for Hmd2. A pose the game drew a frame from just
 * before the seat changed was counted from the old seat; the head turns little in a frame, so of
 * the two seats the one that puts the pose nearer to the head now is the one it came from
 * (AstroQuest's ToHostSpace). */
void vr_game_to_tracker(const struct pose *g, float p[3], float q[4]) {
  if (!g_seat.ok) {
    memcpy(p, g->pos, 12);
    memcpy(q, g->rot, 16);
    return;
  }
  float seat[3], yaw[4], inv[4], lift = g_seat.lift;
  if (given_by(g, seat, yaw, &lift)) { /* the player is turning: the seat it was counted from, whichever that was */
    from_game(seat, yaw, lift, g, p, q);
    return;
  }
  seat_get(seat, yaw, inv);
  from_game(seat, yaw, lift, g, p, q);
  if (!g_head.valid || now_us() - g_seat.changed >= 250000)
    return;
  float pp[3], pq[4];
  from_game(g_seat.prev_pos, g_seat.prev_yaw, lift, g, pp, pq);
  const float *h = g_head.rot;
  float a = q[0] * h[0] + q[1] * h[1] + q[2] * h[2] + q[3] * h[3];
  float b = pq[0] * h[0] + pq[1] * h[1] + pq[2] * h[2] + pq[3] * h[3];
  if ((b < 0 ? -b : b) > (a < 0 ? -a : a)) {
    memcpy(p, pp, 12);
    memcpy(q, pq, 16);
  }
}

/* ---- turning the view by steps (AstroQuest's TurnView), for players who can't turn round ----
 * The seat turns about the head: to the game the player has turned where they stand. Steps of
 * 30 degrees, applied on the tracker thread. */
#define TURN_SIN 0.25881905f /* sin 15 degrees: half of a 30 degree step */
#define TURN_COS 0.96592583f
static volatile s32 g_turn_req;

static void turn_view(int right) {
  /* about +Y; to the right is negative */
  float turn[4] = {0.0f, right ? -TURN_SIN : TURN_SIN, 0.0f, TURN_COS}, seat_turn[4];
  qconj(turn, seat_turn);
  const float *at = g_head.pos;
  float d[3] = {at[0] - g_seat.pos[0], at[1] - g_seat.pos[1], at[2] - g_seat.pos[2]}, r[3];
  qrot(seat_turn, d, r);
  memcpy(g_seat.prev_pos, g_seat.pos, 12);
  memcpy(g_seat.prev_yaw, g_seat.yaw, 16);
  float pos[3] = {at[0] - r[0], at[1] - r[1], at[2] - r[2]}, yaw[4];
  qmul(seat_turn, g_seat.yaw, yaw);
  qnorm(yaw);
  seat_put(pos, yaw);
  cmf_turn_about(g_seat.own_pos, g_seat.own_yaw, at, right ? -30.0f : 30.0f);
  g_seat.changed = now_us();
  qmul(turn, g_seat.turn, g_seat.turn); /* the view's turn since the reset */
  qnorm(g_seat.turn);
  __atomic_fetch_add(&g_seat.gen, 1, __ATOMIC_RELEASE);
  /* the controller is in the player's hands and turns with them */
  qmul(turn, g_pad.align, g_pad.align);
  qnorm(g_pad.align);
  g_pad.shown_ok = 0;
  LOG("vr: view turned a step to the %s", right ? "right" : "left");
}

/* ---- the player's own turning (comfort.c: steps, smooth, round, looking further) ----
 * With each read of the head, before the game gets it: the seat turns about the head as in turn_view, a step or the
 * little way since the last read. `kept` is where the hands last had the controller (g_kept.at). */
static void seat_comfort(const float p[3], const float q[4], u64 now, float kept[3]) {
  static volatile u32 busy;
  if (__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE))
    return; /* another thread reads the head this moment */
  float deg = comfort_turn(now);
  float neck = comfort_neck(cmf_wrap(cmf_yaw(q) - g_seat.ahead)), more = neck - g_seat.neck;
  if (deg != 0 || more > 0.005f || more < -0.005f) {
    g_given.until = now + 300000;
    int step = deg > 4.0f || deg < -4.0f;
    if (step) {
      memcpy(g_seat.prev_pos, g_seat.pos, 12);
      memcpy(g_seat.prev_yaw, g_seat.yaw, 16);
      LOG("vr: turned %f degrees to the %s (comfort)", deg < 0 ? -deg : deg, deg > 0 ? "left" : "right");
    }
    if (deg != 0)
      cmf_turn_about(g_seat.own_pos, g_seat.own_yaw, p, deg);
    float pos[3], yaw[4];
    memcpy(pos, g_seat.own_pos, 12);
    memcpy(yaw, g_seat.own_yaw, 16);
    if (neck != 0)
      cmf_turn_about(pos, yaw, p, neck);
    seat_put(pos, yaw);
    g_seat.neck = neck;
    /* the controller is in the player's hands and turns with them, about the head */
    float s, c, hs, hc;
    cmf_sincos(deg + more, &s, &c);
    cmf_sincos((deg + more) * 0.5f, &hs, &hc);
    float turn[4] = {0, hs, 0, hc}, head[3];
    qmul(turn, g_seat.turn, g_seat.turn);
    qnorm(g_seat.turn);
    qmul(turn, g_pad.align, g_pad.align);
    qnorm(g_pad.align);
    struct pose at;
    to_game(pos, g_seat.yaw_inv, p, q, &at);
    memcpy(head, at.pos, 12);
    float *places[2] = {g_pad.shown, kept};
    for (int i = 0; i < 2; i++) {
      float x = places[i][0] - head[0], z = places[i][2] - head[2];
      places[i][0] = head[0] + x * c + z * s, places[i][2] = head[2] - x * s + z * c;
    }
    if (step) {
      g_seat.changed = now;
      __atomic_fetch_add(&g_seat.gen, 1, __ATOMIC_RELEASE);
      g_pad.shown_ok = 0;
    }
  }
  /* the height the player picked, eased: half a metre a second; crouching with a button takes off from it */
  float want = setting(VRSET_HEIGHT) * 0.01f, dt = (float)(now - g_seat.lift_t) * 1e-6f;
  if (now < g_seat.lift_from)
    want = 0;
  if (want != g_seat.high) {
    float by = 0.5f * (dt > 0.1f || dt < 0 ? 0.1f : dt), d = want - g_seat.high;
    g_seat.high = d > by ? g_seat.high + by : d < -by ? g_seat.high - by : want;
  }
  g_seat.lift_t = now;
  float lift = g_seat.high - comfort_low(now < g_seat.lift_from, now);
  if (lift != g_seat.lift)
    g_seat.lift = lift, g_given.until = now + 300000;
  __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
}

/* ---- the controller in the player's hands (PS VR2 hand tracking, hand.c) ----
 * AstroQuest's rule (UpdatePad): both palms seen 5 to 32 cm apart hold it at their midpoint, 1.5 cm
 * up. When the palm line (left to right) is near level (its level part over 0.6 of it), it is the
 * controller's sideways axis: the heading is pulled towards facing straight out of it at 1.5/s,
 * and the middle sits 3.5 cm ahead along it (the palms close round the grips, behind it). One
 * hand alone is not used: libSceVrHand seldom keeps track of a single hand round a controller.
 * goal: where it is held, in game space. */
static int pad_in_hands(const float q[4], float dt, float goal[3]) {
  static const float id[4] = {0.0f, 0.0f, 0.0f, 1.0f};
  static int held = -1;
  float l[3], r[3];
  int ok = g_seat.ok && hand_palm(0, l) && hand_palm(1, r);
  struct pose gl, gr;
  float apart = 0.0f;
  if (ok) {
    float d[3] = {r[0] - l[0], r[1] - l[1], r[2] - l[2]};
    apart = fsqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    ok = apart > 0.05f && apart < 0.32f;
  }
  if (ok != held) {
    static u32 logged;
    if (held >= 0 && logged++ < 20)
      LOG("vr: controller %s", ok ? "in your hands" : "back at its place (hands not seen)");
    held = ok;
  }
  if (!ok)
    return 0;
  to_game(g_seat.pos, g_seat.yaw_inv, l, id, &gl);
  to_game(g_seat.pos, g_seat.yaw_inv, r, id, &gr);
  float dx = gr.pos[0] - gl.pos[0], dz = gr.pos[2] - gl.pos[2];
  for (int i = 0; i < 3; i++)
    goal[i] = (gl.pos[i] + gr.pos[i]) * 0.5f;
  goal[1] += 0.015f;
  if (fsqrt(dx * dx + dz * dz) <= 0.6f * apart)
    return 1; /* hands one above the other: no heading from them */
  /* the heading: forward is the palm line turned 90 degrees, (dx, dz) -> (dz, -dx) */
  float want[4], want_inv[4], have[4], have_inv[4], rot[4];
  yaw_to(dz, -dx, want, want_inv);
  qmul(g_pad.align, q, rot);
  yaw_of(rot, have, have_inv);
  float delta[4], k = dt * 1.5f;
  qmul(want, have_inv, delta);
  if (delta[3] < 0)
    for (int i = 0; i < 4; i++)
      delta[i] = -delta[i];
  if (k > 1.0f)
    k = 1.0f;
  float step[4] = {delta[0] * k, delta[1] * k, delta[2] * k, 1.0f - k + delta[3] * k};
  qnorm(step);
  qmul(step, g_pad.align, g_pad.align);
  qnorm(g_pad.align);
  /* 3.5 cm ahead along the palm line's own heading (forward is -z) */
  static const float ahead[3] = {0.0f, 0.0f, -0.035f};
  float o[3];
  qrot(want, ahead, o);
  for (int i = 0; i < 3; i++)
    goal[i] += o[i];
  return 1;
}

/* Hands lost (out of the cameras' view, or one of them unseen a moment), the controller stays where
 * they last had it, for PAD_KEEP or as long as it is held still (barely turning), before it glides
 * to its place; seen again, it glides back into them over PAD_REGAIN rather than snapping. At the
 * edge of the cameras' view, where the palms come and go, it stays in the hands. */
#define PAD_KEEP 2000000  /* us */
#define PAD_STILL_W 0.35f /* rad/s */
#define PAD_REGAIN 150000 /* us */
static struct {
  float at[3]; /* where the hands last had it */
  u64 lost, back; /* when they were lost (0: they have it) and seen again */
  u32 had, gen;
} g_kept;

/* ---- the controller: orientation from libScePad, place in front of the player ---- */
static void pad_pose(struct tracked *out) {
  float q[4];
  memcpy(q, g_pad.q, 16);
  if (g_pad.realign) {
    /* straight ahead is where it points now (ahead of the way TurnView has the player face) */
    float yaw[4], inv[4];
    yaw_of(q, yaw, inv);
    qmul(g_seat.turn, inv, g_pad.align);
    g_pad.realign = 0;
    LOG("vr: controller heading aligned");
  }
  u64 t = now_us();
  float dt = g_pad.shown_ok ? (float)(t - g_pad.shown_t) * 1e-6f : 0.0f, goal[3];
  int hands = pad_in_hands(q, dt, goal), kept = 0;
  if (g_kept.gen != g_seat.gen) /* a place counted from the seat before */
    g_kept.had = 0, g_kept.gen = g_seat.gen;
  if (hands) {
    if (g_kept.lost)
      g_kept.back = t;
    memcpy(g_kept.at, goal, 12);
    g_kept.had = 1, g_kept.lost = 0;
  } else if (g_kept.had) {
    float w2 = g_pad.w[0] * g_pad.w[0] + g_pad.w[1] * g_pad.w[1] + g_pad.w[2] * g_pad.w[2];
    if (!g_kept.lost || w2 < PAD_STILL_W * PAD_STILL_W)
      g_kept.lost = t; /* held still: kept there */
    if ((t > g_kept.lost ? t - g_kept.lost : 0) < PAD_KEEP) {
      memcpy(goal, g_kept.at, 12);
      kept = 1;
    } else {
      g_kept.had = 0;
      static u32 logged;
      if (logged++ < 20)
        LOG("vr: controller unseen %u s: to its place", PAD_KEEP / 1000000);
    }
  }
  qmul(g_pad.align, q, out->pose.rot);
  qrot(out->pose.rot, g_pad.w, out->ang_vel);
  /* Unseen, it hangs off the head's position, not its turn (hands do not swing round when the
   * player looks about), at the standard place or the player's own, before them whichever way
   * the view is turned; and glides there rather than jumping (AstroQuest's GetPad). */
  if (!hands && !kept) {
    float o[3];
    qrot(g_seat.turn, g_pad.own ? g_pad.own_offset : k_pad_offset, o);
    for (int i = 0; i < 3; i++)
      goal[i] = g_pad.anchor[i] + o[i];
  }
  if (!g_pad.shown_ok) {
    memcpy(g_pad.shown, goal, 12);
    g_pad.shown_ok = 1;
  } else {
    /* just back in the hands 80 ms, kept 35 ms (it doesn't move), to its place 0.3 s; in the
     * hands as a One Euro filter (Casiez, Roussel, Vogel 2012): 35 ms while it is still or slow,
     * less as it moves faster (to 8 ms), so a move trails it less and a still one doesn't jitter;
     * its speed taken over about 80 ms (2 Hz), the palms' jitter barely counting */
    static float e_dx[3];
    int euro = hands && (t > g_kept.back ? t - g_kept.back : 0) >= PAD_REGAIN;
    float tc = !hands && !kept ? 0.30f : hands ? 0.08f : 0.035f;
    for (int i = 0; i < 3; i++) {
      if (euro && dt > 0) {
        float raw = (goal[i] - g_pad.shown[i]) / dt;
        e_dx[i] += (raw - e_dx[i]) * (dt / (dt + 1.0f / (6.2831853f * 2.0f)));
        float f = 4.55f + 25.0f * (e_dx[i] < 0 ? -e_dx[i] : e_dx[i]); /* Hz: 35 ms still */
        tc = 1.0f / (6.2831853f * (f > 20.0f ? 20.0f : f));
      } else {
        e_dx[i] = 0;
      }
      g_pad.shown[i] += (goal[i] - g_pad.shown[i]) * (dt / (tc + dt));
    }
  }
  g_pad.shown_t = t;
  memcpy(out->pose.pos, g_pad.shown, 12);
}

static void pad_follow_head(const struct pose *head) {
  u64 now = now_us();
  if (!g_pad.anchor_ok) {
    memcpy(g_pad.anchor, head->pos, 12);
    g_pad.anchor_ok = 1;
  } else {
    float dt = (float)(now - g_pad.anchor_t) * 1e-6f;
    float a = dt / (0.25f + dt);
    for (int i = 0; i < 3; i++)
      g_pad.anchor[i] += (head->pos[i] - g_pad.anchor[i]) * a;
  }
  g_pad.anchor_t = now;
}

/* The player's own place for the controller: 2 cm a step, within reach. */
static void move_own_place(float dx, float dy, float dz) {
  static const float lo[3] = {-0.45f, -0.70f, -0.80f}, hi[3] = {0.45f, 0.25f, -0.15f};
  float d[3] = {dx, dy, dz};
  for (int i = 0; i < 3; i++) {
    float v = g_pad.own_offset[i] + d[i];
    g_pad.own_offset[i] = v < lo[i] ? lo[i] : v > hi[i] ? hi[i] : v;
  }
  g_pad.own = 1;
  LOG("vr: controller at your own place: %f m right, %f m below the eyes, %f m ahead",
      g_pad.own_offset[0], -g_pad.own_offset[1], -g_pad.own_offset[2]);
}

/* ---------------------------------------------------------------- the controller's buttons */
/* What the player does with the controller about the view itself (AstroQuest's view gestures),
 * which a console's system would see to:
 *  - the first press of X takes the seat where the player is (they have settled by then);
 *  - holding OPTIONS for a second resets the view, and the controller's heading with it;
 * and, with L1 held (the game has no use for L1 in play), what AstroQuest does with the PS button
 * held (which a PS5 keeps to itself):
 *  - a flick of the right stick to a side turns the view 30 degrees that way;
 *  - the d-pad moves the controller's place 2 cm (up, down, left, right), circle brings it nearer
 *    and square takes it further away; triangle switches between that place and the standard
 *    one. These combinations don't reach the game. */
#define PAD_OPTIONS 0x0008
#define PAD_UP 0x0010
#define PAD_RIGHT 0x0020
#define PAD_DOWN 0x0040
#define PAD_LEFT 0x0080
#define PAD_L1 0x0400
#define PAD_TRIANGLE 0x1000
#define PAD_CIRCLE 0x2000
#define PAD_CROSS 0x4000
#define PAD_SQUARE 0x8000
#define PAD_TOUCHPAD 0x100000
#define PAD_TAKEN (PAD_UP | PAD_RIGHT | PAD_DOWN | PAD_LEFT | PAD_TRIANGLE | PAD_CIRCLE | PAD_SQUARE)

static struct {
  u32 prev, cross_seen, turn_ready, held_back;
} g_btn;

/* Holding OPTIONS for a second resets the view, as a PS4's system did for PS VR: OPTIONS on a
 * DualShock 4 and START on a Move (both "hold to reset your VR position"), and the system then
 * sent the game ResetVrPosition (above). A PS5 keeps the Sense controller's own Options hold to
 * itself, so this is the PS4's: the Sense controller's Options is the Move's START (move.c).
 * Games wait for that event: Blood & Truth's calibration screen goes on only at it (the
 * system-event poll at 1.10 0x100e9d0 sends 0x1ec53f42, its GameInterface fires "Calibrate was
 * pressed"); report 702 held START 1.8 s on the Moves and before this nothing reset. One hold,
 * one reset, whichever controller the game reads it from (a game reading the pad and the Moves
 * sees the same press twice). who: 0 the pad, 1 the left Move, 2 the right. */
#define OPTIONS_HOLD_US 1000000
static struct {
  u64 since[3], last;
  u32 fired[3];
} g_hold;

int vr_options_held(int who, int down, const char *what) {
  if (who < 0 || who > 2)
    return 0;
  u64 now = now_us();
  if (!down) {
    g_hold.since[who] = 0;
    return 0;
  }
  if (!g_hold.since[who]) {
    g_hold.since[who] = now, g_hold.fired[who] = 0;
    return 0;
  }
  if (g_hold.fired[who] || now - g_hold.since[who] < OPTIONS_HOLD_US ||
      __atomic_exchange_n(&g_hold.fired[who], 1, __ATOMIC_ACQ_REL))
    return 0;
  /* the same press seen through another controller the game reads */
  if (g_hold.last && now - g_hold.last < 2 * OPTIONS_HOLD_US)
    return 0;
  g_hold.last = now;
  vr_request_recenter(what);
  return 1;
}

void vr_pad_read(u8 *d) {
  u32 b = *(u32 *)d;
  if (d[0x4c]) {
    memcpy(g_pad.q, d + 0x0c, 16);
    memcpy(g_pad.w, d + 0x28, 12);
    g_pad.ok = 1;
  }
  u32 pressed = b & ~g_btn.prev;
  if ((pressed & PAD_CROSS) && !g_btn.cross_seen && !(b & PAD_L1) &&
      (vr_profile() & PROFILE_FIRST_X_SEAT)) {
    g_btn.cross_seen = 1;
    vr_request_recenter("first press of X");
  }
  if (vr_options_held(0, (b & PAD_OPTIONS) != 0, "OPTIONS held")) {
    g_btn.cross_seen = 1;
    g_pad.realign = 1;
  }
  if ((b & PAD_L1) && (vr_profile() & PROFILE_L1_COMBOS)) {
    float x = ((float)d[6] - 128.0f) / 127.0f;
    if (x < 0.35f && x > -0.35f)
      g_btn.turn_ready = 1;
    else if (g_btn.turn_ready && (x > 0.7f || x < -0.7f)) {
      g_btn.turn_ready = 0;
      __atomic_fetch_add(&g_turn_req, x > 0 ? 1 : -1, __ATOMIC_RELAXED);
    }
    d[6] = d[7] = 128; /* the stick turns the view, nothing else */
    if (pressed & PAD_UP)
      move_own_place(0.0f, 0.02f, 0.0f);
    if (pressed & PAD_DOWN)
      move_own_place(0.0f, -0.02f, 0.0f);
    if (pressed & PAD_LEFT)
      move_own_place(-0.02f, 0.0f, 0.0f);
    if (pressed & PAD_RIGHT)
      move_own_place(0.02f, 0.0f, 0.0f);
    if (pressed & PAD_CIRCLE)
      move_own_place(0.0f, 0.0f, 0.02f);
    if (pressed & PAD_SQUARE)
      move_own_place(0.0f, 0.0f, -0.02f);
    if (pressed & PAD_TRIANGLE) {
      g_pad.own = !g_pad.own;
      LOG("vr: controller at the %s place", g_pad.own ? "player's own" : "standard");
    }
    g_btn.held_back |= b & PAD_TAKEN;
  } else {
    g_btn.turn_ready = 0;
  }
  g_btn.prev = b;
  /* a combination's buttons stay away from the game until they are let go */
  g_btn.held_back &= b;
  *(u32 *)d = b & ~g_btn.held_back;
}

static void set_pose(struct pose *p, float x, float y, float z) {
  p->pos[0] = x;
  p->pos[1] = y;
  p->pos[2] = z;
  p->rot[0] = p->rot[1] = p->rot[2] = 0.0f;
  p->rot[3] = 1.0f;
}

/* Eye = device pose moved half the IPD along its own x axis. */
static void eye_pose(const struct pose *dev, float dx, struct pose *eye) {
  float v[3] = {dx, 0, 0}, r[3];
  qrot(dev->rot, v, r);
  for (int i = 0; i < 3; i++)
    eye->pos[i] = dev->pos[i] + r[i];
  memcpy(eye->rot, dev->rot, 16);
}

/* How fast the head moves and turns, from one pose to the next (AstroQuest's UpdateHead): the
 * game takes a head that pushes into something for a push (a headbutt) only when it comes at
 * some speed. Game space; starts again whenever the seat changes. */
static struct {
  float pos[3], rot[4], v[3], w[3];
  u64 t;
  u32 gen, ok;
} g_vel;

static void head_velocity(const struct pose *p, u64 t, float v[3], float w[3]) {
  u32 gen = g_seat.gen;
  if (!g_vel.ok || g_vel.gen != gen) {
    memset(&g_vel, 0, sizeof g_vel);
    g_vel.ok = 1, g_vel.gen = gen;
  } else {
    float dt = (float)(s64)(t - g_vel.t) * 1e-6f;
    if (dt < 0.002f && dt > -0.002f)
      goto out; /* the same moment again */
    if (dt > 0.1f || dt < 0) {
      memset(g_vel.v, 0, 12);
      memset(g_vel.w, 0, 12);
    } else {
      /* the turn over dt, in game space: q_now q_prev* = (sin(a/2) n, cos(a/2)); small angles */
      float c[4], dq[4];
      qconj(g_vel.rot, c);
      qmul(p->rot, c, dq);
      float sgn = dq[3] < 0 ? -1.0f : 1.0f;
      for (int i = 0; i < 3; i++) {
        g_vel.v[i] += ((p->pos[i] - g_vel.pos[i]) / dt - g_vel.v[i]) * 0.5f;
        g_vel.w[i] += (2.0f * sgn * dq[i] / dt - g_vel.w[i]) * 0.5f;
      }
    }
  }
  memcpy(g_vel.pos, p->pos, 12);
  memcpy(g_vel.rot, p->rot, 16);
  g_vel.t = t;
out:
  memcpy(v, g_vel.v, 12);
  memcpy(w, g_vel.w, 12);
}

void vr_get_pose(int hmd, u64 prediction_time, struct tracked *out) {
  memset(out, 0, sizeof *out);
  if (!hmd) {
    if (g_pad.ok && g_seat.ok && g_pad.anchor_ok)
      pad_pose(out);
    else
      set_pose(&out->pose, k_origin[0] + k_pad_offset[0], k_origin[1] + k_pad_offset[1],
               k_origin[2] + k_pad_offset[2]);
    return;
  }
  if (prediction_time)
    prediction_time += vr2_made_delay(); /* a made picture goes first: the head as the frame itself is shown */
  float p[3], q[4], rel[4];
  int got = vr2_head_pose(prediction_time, p, q);
  /* a console run's stand-in head (core/standin.h): its turn from the seat's forward, the place kept */
  const int stand = standin_head(got, p, rel);
  if (stand) {
    if (g_seat.ok)
      qmul(g_seat.yaw, rel, q);
    else
      memcpy(q, rel, 16);
    qnorm(q);
    got = 1;
  }
  if (got) {
    standin_head_seen(p, q);
    /* The tracker starts in a provisional frame (IMU only) and moves to its map frame when it
     * relocalises: a jump no head makes within 100 ms re-seats the player (not the run's head: it turns at once). */
    static u64 lt;
    u64 now = now_us();
    if (g_seat.ok && lt && now - lt < 100000 && !stand) {
      const float *lp = g_head.pos, *lq = g_head.rot;
      float dx = p[0] - lp[0], dy = p[1] - lp[1], dz = p[2] - lp[2];
      float dot = q[0] * lq[0] + q[1] * lq[1] + q[2] * lq[2] + q[3] * lq[3];
      if (dot < 0)
        dot = -dot;
      if (dx * dx + dy * dy + dz * dz > 0.25f * 0.25f || dot < 0.966f) {
        LOG("vr: tracker jumped (%f m, cos %f): re-seat", fsqrt(dx * dx + dy * dy + dz * dz), dot);
        vr_recenter();
      }
    }
    memcpy(g_head.pos, p, 12);
    memcpy(g_head.rot, q, 16);
    g_head.valid = 1;
    lt = now;
    if (!g_seat.ok)
      seat_reset(p, q);
    for (s32 steps = __atomic_exchange_n(&g_turn_req, 0, __ATOMIC_RELAXED); steps;
         steps += steps > 0 ? -1 : 1)
      turn_view(steps > 0);
    seat_comfort(p, q, now, g_kept.at);
    to_game(g_seat.pos, g_seat.yaw_inv, p, q, &out->pose);
    given_note(&out->pose);
    head_velocity(&out->pose, prediction_time ? prediction_time : now, out->vel, out->ang_vel);
    memcpy(g_head.game_rot, out->pose.rot, 16);
    g_head.game_valid = 1;
    static u32 n;
    if (n++ % 600 == 0)
      LOG("vr: head tracker %f %f %f q %f %f %f %f -> game %f %f %f q %f %f %f %f, %f m/s",
          p[0], p[1], p[2], q[0], q[1], q[2], q[3], out->pose.pos[0], out->pose.pos[1],
          out->pose.pos[2], out->pose.rot[0], out->pose.rot[1], out->pose.rot[2],
          out->pose.rot[3],
          fsqrt(out->vel[0] * out->vel[0] + out->vel[1] * out->vel[1] + out->vel[2] * out->vel[2]));
  } else {
    /* Seated 1.5 m in front of the camera, facing it (-z). */
    set_pose(&out->pose, 0.0f, 0.0f, 1.5f);
  }
  out->head = out->pose;
  head_watch(&out->pose, now_us());
  __atomic_fetch_add(&g_hmd_reads, 1, __ATOMIC_RELAXED);
  pad_follow_head(&out->pose);
  eye_pose(&out->pose, -g_vr.ipd * 0.5f, &out->eye[0]);
  eye_pose(&out->pose, g_vr.ipd * 0.5f, &out->eye[1]);
}

/* The seat follows the head again at the next live pose; the game's origin follows it there
 * (ResetVrPosition, above). */
void vr_recenter(void) { __atomic_store_n(&g_seat.ok, 0, __ATOMIC_RELEASE); }

void vr_request_recenter(const char *why) {
  LOG("vr: recentre (%s)", why);
  vr_recenter();
}

int vr_seat_ok(void) { return g_seat.ok; }
u64 vr_seat_age_ms(void) { return g_seat.changed ? (now_us() - g_seat.changed) / 1000 : 0; }

/* VrTracker2 space -> game space through the seat (as the head) */
void vr_tracker_to_game(const float pos[3], const float rot[4], struct pose *out) {
  if (!g_seat.ok) {
    memcpy(out->pos, pos, 12);
    memcpy(out->rot, rot, 16);
    return;
  }
  float seat[3], yaw[4], inv[4];
  seat_get(seat, yaw, inv);
  to_game(seat, inv, pos, rot, out);
}

/* v in world (game) space -> the frame of a body turned by q */
void vr_world_to_local(const float q[4], const float v[3], float out[3]) {
  float c[4];
  qconj(q, c);
  qrot(c, v, out);
}

/* ---------------------------------------------------------------- Move and aim controllers */
/* A Move from a Sense controller: the tracked point moves from the Sense controller's origin to
 * where the Move's sphere would be. PS VR's tracker gives every device's pose with -Z forward (the
 * headset's and the Move's alike; AstroQuest passes OpenXR's aim pose through unturned), and the
 * Sense pose points -Z forward too (measured 10-31: its IMU reads +Y up when held pointing ahead),
 * so the Move pose is the Sense pose's axes. Turning the Move's +Y onto the Sense's -Z (as before
 * 10-31) put the Move's -Z, the way games aim it, straight down (Rush of Blood's guns).
 * The Move's motion sensors have +Y along the shaft towards the sphere: that frame is the pose's
 * turned by k_move_imu (vr_move_imu_frame, move.c). */
static const float k_move_imu[4] = {-0.70710678f, 0.0f, 0.0f, 0.70710678f};

void vr_move_imu_frame(const float pose_rot[4], float out[4]) {
  qmul(pose_rot, k_move_imu, out);
  qnorm(out);
}
static const float k_move_sphere[3] = {0.0f, 0.0f, -0.10f};

/* Every 10 s per hand while it is tracked: the fastest speed VrTracker2 gave for it and the fastest
 * its own positions show. Iron Man VR's strikes and Sairento's shake to reload went unseen (Discord
 * 11-04) and no log said whether PS VR2's tracker reports a Sense controller's linear velocity
 * (its angular velocity reads zero, LESSONS). */
static float len3(const float v[3]) { return fsqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
static void motion_report(int side, const float vel[3], const float given[3], const float pos[3],
                          const struct sense_state *s, const struct tracked *to, u64 now) {
  static struct { u64 since, last_t; float last[3], vmax, pmax, gmax, wgame, wtracker, wgyro; u32 n; } m[2];
  const struct pose *game = &to->pose;
  float v = len3(vel), g = len3(given);
  /* and how fast it turned: as the game was told (VrTracker's angular velocity, +0x58), as PS VR2's tracker said, and
   * as the controller's own gyro felt it. Blood & Truth's lock picks are turned by both wrists and its scripts read
   * the turn (706 708 715 717: the lock never opened); no line said what the game got. */
  float wg = len3(to->ang_vel), wt = len3(s->angvel), wi = len3(s->imu_gyro);
  if (v > m[side].vmax)
    m[side].vmax = v;
  if (g > m[side].gmax)
    m[side].gmax = g;
  if (wg > m[side].wgame)
    m[side].wgame = wg;
  if (wt > m[side].wtracker)
    m[side].wtracker = wt;
  if (wi > m[side].wgyro)
    m[side].wgyro = wi;
  if (m[side].last_t && now - m[side].last_t >= 8000 && now - m[side].last_t < 200000) {
    float d[3] = {pos[0] - m[side].last[0], pos[1] - m[side].last[1], pos[2] - m[side].last[2]};
    float p = fsqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / ((float)(now - m[side].last_t) * 1e-6f);
    if (p > m[side].pmax)
      m[side].pmax = p;
  }
  if (!m[side].last_t || now - m[side].last_t >= 8000) {
    memcpy(m[side].last, pos, sizeof m[side].last);
    m[side].last_t = now;
  }
  m[side].n++;
  memcpy(g_move_game[side].pos, game->pos, 12);
  g_move_game[side].ok = 1;
  if (!m[side].since)
    m[side].since = now;
  if (now - m[side].since >= 10000000) {
    /* and where the game has that hand now, which way its -Z (the Move's aim) points in the game's
     * space: Borderlands 2 VR 219 "left Sense is backwards" had no line to tell a turned pose from a
     * game setting (the head's comes every few seconds in "vr: head tracker") */
    static const float nz[3] = {0.0f, 0.0f, -1.0f};
    float f[3];
    qrot(game->rot, nz, f);
    LOG("move: %s Sense fastest in 10 s: %f m/s from the tracker, %f m/s from its positions, %f m/s to "
        "the game (%u reads); game pose %f %f %f aiming %f %f %f; turned up to %.0f deg/s to the game, %.0f from the "
        "tracker, %.0f by its own gyro", side ? "right" : "left", m[side].vmax,
        m[side].pmax, m[side].gmax, m[side].n, game->pos[0], game->pos[1], game->pos[2], f[0], f[1], f[2],
        m[side].wgame * 57.29578f, m[side].wtracker * 57.29578f, m[side].wgyro * 57.29578f);
    m[side].since = now, m[side].vmax = m[side].pmax = m[side].gmax = 0, m[side].n = 0;
    m[side].wgame = m[side].wtracker = m[side].wgyro = 0;
  }
}

/* PS VR2's tracker gives a Sense controller no linear velocity (console 11-06, SUPERHOT: "0.0000 m/s
 * from the tracker" every 10 s while its positions moved at up to 1.2 m/s), and PS VR's camera
 * tracker gave a Move both velocity and acceleration: Iron Man VR's strikes and Sairento's shake to
 * reload went unseen. When the tracker has none, both come from the tracked sphere's own positions:
 * over at least 8 ms, half-smoothed, started again after a gap or a jump (reconnects). Slot 0/1 the
 * hands, 2 the aim controller. */
static void derive_motion(int slot, const float p[3], u64 now, float vel[3], float acc[3]) {
  static struct { u64 t; float p[3], v[3], a[3]; } d[3];
  u64 dt_us = d[slot].t ? now - d[slot].t : 0;
  if (!d[slot].t || dt_us > 200000) {
    memcpy(d[slot].p, p, sizeof d[slot].p);
    memset(d[slot].v, 0, sizeof d[slot].v);
    memset(d[slot].a, 0, sizeof d[slot].a);
    d[slot].t = now;
  } else if (dt_us >= 8000) {
    float dt = (float)dt_us * 1e-6f, raw[3], speed = 0;
    for (int i = 0; i < 3; i++) {
      raw[i] = (p[i] - d[slot].p[i]) / dt;
      speed += raw[i] * raw[i];
    }
    if (speed > 20.0f * 20.0f) { /* a jump, not a hand: start again from here */
      memset(d[slot].v, 0, sizeof d[slot].v);
      memset(d[slot].a, 0, sizeof d[slot].a);
    } else {
      for (int i = 0; i < 3; i++) {
        float v = d[slot].v[i] + 0.5f * (raw[i] - d[slot].v[i]);
        d[slot].a[i] += 0.5f * ((v - d[slot].v[i]) / dt - d[slot].a[i]);
        d[slot].v[i] = v;
      }
    }
    memcpy(d[slot].p, p, sizeof d[slot].p);
    d[slot].t = now;
  }
  memcpy(vel, d[slot].v, sizeof d[slot].v);
  memcpy(acc, d[slot].a, sizeof d[slot].a);
}

/* The tracker's velocity when it has one, else the derived one; acceleration derived either way */
static void hand_motion(int slot, const float tracker_vel[3], const float p[3], float vel[3], float acc[3]) {
  derive_motion(slot, p, now_us(), vel, acc);
  if (tracker_vel[0] != 0 || tracker_vel[1] != 0 || tracker_vel[2] != 0)
    memcpy(vel, tracker_vel, 3 * sizeof(float));
}

/* PS VR's camera tracker gave a Move, the aim controller and a DualShock 4 an angular velocity and an angular
 * acceleration (VrTracker result +0x58, +0x64). PS VR2's tracker reads zero for a Sense controller's turn (LESSONS,
 * measured 10-31) and TGOVR passed that on, and never gave the acceleration: every game was told its controllers
 * never turned however the wrists did. Blood & Truth copies both into its record of each Move (1.11 0x100bc24 ..
 * 0x100bc46, 1.10 in 0x100bee0) beside the velocity and acceleration, for its scripts; its lock picks are turned with
 * both wrists and didn't open (706 708 715 717). When the tracker has none, both come from the turn of the orientation
 * the game is given (already in game space), as the headset's does (head_velocity): over at least 8 ms, half-smoothed,
 * started again after a gap, a new seat, or a turn faster than any wrist (a tracking jump). Slots as derive_motion. */
#define TURN_JUMP 50.0f /* rad/s, about 2900 deg/s */
static void derive_turn(int slot, const float q[4], u64 now, float w[3], float aa[3]) {
  static struct { u64 t; u32 gen; float q[4], w[3], a[3]; } d[3];
  u32 gen = g_seat.gen;
  u64 dt_us = d[slot].t ? now - d[slot].t : 0;
  if (!d[slot].t || dt_us > 200000 || d[slot].gen != gen) {
    memcpy(d[slot].q, q, sizeof d[slot].q);
    memset(d[slot].w, 0, sizeof d[slot].w);
    memset(d[slot].a, 0, sizeof d[slot].a);
    d[slot].t = now, d[slot].gen = gen;
  } else if (dt_us >= 8000) {
    /* the turn since the last one: q_now q_prev* = (sin(a/2) n, cos(a/2)); small angles, as head_velocity */
    float c[4], dq[4], dt = (float)dt_us * 1e-6f, raw[3];
    qconj(d[slot].q, c);
    qmul(q, c, dq);
    float sgn = dq[3] < 0 ? -1.0f : 1.0f;
    for (int i = 0; i < 3; i++)
      raw[i] = 2.0f * sgn * dq[i] / dt;
    if (len3(raw) > TURN_JUMP) {
      memset(d[slot].w, 0, sizeof d[slot].w);
      memset(d[slot].a, 0, sizeof d[slot].a);
    } else {
      for (int i = 0; i < 3; i++) {
        float v = d[slot].w[i] + 0.5f * (raw[i] - d[slot].w[i]);
        d[slot].a[i] += 0.5f * ((v - d[slot].w[i]) / dt - d[slot].a[i]);
        d[slot].w[i] = v;
      }
    }
    memcpy(d[slot].q, q, sizeof d[slot].q);
    d[slot].t = now;
  }
  memcpy(w, d[slot].w, sizeof d[slot].w);
  memcpy(aa, d[slot].a, sizeof d[slot].a);
}

/* The tracker's turn (VrTracker2 space) when it has one, else the turn of the pose the game gets; the angular
 * acceleration derived either way. Once the seat is set, as the linear motion. */
static void hand_turn(int slot, const float tracker_w[3], struct tracked *out) {
  if (!g_seat.ok)
    return;
  derive_turn(slot, out->pose.rot, now_us(), out->ang_vel, out->ang_acc);
  if (tracker_w[0] != 0 || tracker_w[1] != 0 || tracker_w[2] != 0)
    qrot(g_seat.yaw_inv, tracker_w, out->ang_vel);
}

/* The Sense pair as the game's DualShock 4 (aim.c): where the right hand is and the way it points, or the left one's
 * when PS VR2 doesn't see the right. A DualShock 4's pose has its -Z ahead as a Sense controller's does. */
int sense_pad_pose(u64 time, struct tracked *out) {
  struct sense_state s;
  if ((!sense_read(1, time, &s) || !s.tracked) && (!sense_read(0, time, &s) || !s.tracked))
    return 0;
  memset(out, 0, sizeof *out);
  float q[4], mv[3], ma[3];
  memcpy(q, s.rot, sizeof q);
  qnorm(q);
  vr_tracker_to_game(s.pos, q, &out->pose);
  hand_motion(2, s.vel, s.pos, mv, ma);
  if (g_seat.ok) {
    qrot(g_seat.yaw_inv, mv, out->vel);
    qrot(g_seat.yaw_inv, ma, out->acc);
  }
  hand_turn(2, s.angvel, out);
  out->head = out->pose;
  out->status = VRT_STATUS_TRACKING;
  out->quality = 9;
  return 1;
}

void vr_move_pose(int side, u64 time, struct tracked *out) {
  memset(out, 0, sizeof *out);
  out->pose.rot[3] = 1.0f;
  struct sense_state s;
  const int pad = sense_is_pad(); /* the game has no Moves: not tracked, as with the Sense pair off */
  if (pad || !sense_read(side, time, &s) || !s.tracked) {
    /* not seen: held at the player's side, the status says so */
    struct tracked head;
    vr_get_pose(1, time, &head);
    out->pose = head.pose;
    out->pose.pos[0] += side ? 0.25f : -0.25f;
    out->pose.pos[1] -= 0.45f;
    out->pose.pos[2] -= 0.25f;
    out->status = VRT_STATUS_NOT_TRACKING;
    out->quality = 0;
    /* Before PS VR2 tracks anything (no VR frame yet), a connected controller is reported as the
     * headset is, at its place: Blood & Truth calibrates its Moves before VR and waited for them
     * for good (report 90: Recalibrate of headset, DualShock 4 and Moves, then back to the
     * DualShock 4 28 s later; Discord: can't get past the calibration). */
    if (!pad && s.connected && !vr2_tracking_live()) {
      static u32 said;
      if (!said++)
        LOG("move: no PS VR2 tracking yet: the Moves are reported tracked at the player's sides until it starts");
      out->status = VRT_STATUS_TRACKING;
      out->quality = 1;
    }
    return;
  }
  float off[3], p[3], q[4];
  memcpy(q, s.rot, sizeof q);
  if (vr_profile() & PROFILE_MOVE_HAND_ANGLE) {
    /* half of 32 degrees about the controller's own x: its -z comes up to where the hand points */
    static const float up[4] = {0.27563736f, 0.0f, 0.0f, 0.96126170f};
    float turned[4];
    qmul(q, up, turned);
    memcpy(q, turned, sizeof q);
  }
  if (g_move_tilt[3] < 0.999999f) {
    /* the player's angle for this game (its page: handangle.txt; the payload's move_settings) */
    float turned[4];
    qmul(q, (const float *)g_move_tilt, turned);
    memcpy(q, turned, sizeof q);
  }
  qnorm(q);
  qrot(q, k_move_sphere, off);
  for (int i = 0; i < 3; i++)
    p[i] = s.pos[i] + off[i];
  vr_tracker_to_game(p, q, &out->pose);
  float mv[3], ma[3];
  hand_motion(side ? 1 : 0, s.vel, p, mv, ma);
  if (g_seat.ok) {
    qrot(g_seat.yaw_inv, mv, out->vel);
    qrot(g_seat.yaw_inv, ma, out->acc);
  }
  hand_turn(side ? 1 : 0, s.angvel, out);
  motion_report(side ? 1 : 0, s.vel, mv, s.pos, &s, out, now_us());
  out->head = out->pose;
  out->status = VRT_STATUS_TRACKING;
  out->quality = 9;
}

/* The rotation that takes -Z to fwd (unit) with +Y as near to up as fwd allows */
static void look_rot(const float fwd[3], const float up[3], float q[4]) {
  float z[3] = {-fwd[0], -fwd[1], -fwd[2]};
  float x[3] = {up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]};
  float n = fsqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
  if (n < 1e-4f) { /* up along the barrel: any roll */
    float alt[3] = {1, 0, 0};
    x[0] = alt[1] * z[2] - alt[2] * z[1], x[1] = alt[2] * z[0] - alt[0] * z[2],
    x[2] = alt[0] * z[1] - alt[1] * z[0];
    n = fsqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
  }
  for (int i = 0; i < 3; i++)
    x[i] /= n;
  float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
  float t = x[0] + y[1] + z[2];
  if (t > 0) {
    float s = fsqrt(t + 1.0f) * 2.0f;
    q[3] = 0.25f * s, q[0] = (y[2] - z[1]) / s, q[1] = (z[0] - x[2]) / s, q[2] = (x[1] - y[0]) / s;
  } else if (x[0] > y[1] && x[0] > z[2]) {
    float s = fsqrt(1.0f + x[0] - y[1] - z[2]) * 2.0f;
    q[3] = (y[2] - z[1]) / s, q[0] = 0.25f * s, q[1] = (y[0] + x[1]) / s, q[2] = (z[0] + x[2]) / s;
  } else if (y[1] > z[2]) {
    float s = fsqrt(1.0f + y[1] - x[0] - z[2]) * 2.0f;
    q[3] = (z[0] - x[2]) / s, q[0] = (y[0] + x[1]) / s, q[1] = 0.25f * s, q[2] = (z[1] + y[2]) / s;
  } else {
    float s = fsqrt(1.0f + z[2] - x[0] - y[1]) * 2.0f;
    q[3] = (x[1] - y[0]) / s, q[0] = (z[0] + x[2]) / s, q[1] = (z[1] + y[2]) / s, q[2] = 0.25f * s;
  }
  qnorm(q);
}

/* The Aim held with both hands (PLAN A5, research/03 sec. 4). Horizon Call of the Mountain aims its
 * bow by the two hands' positions (EPlayerBowAimingMethod::TwoHandTranslation; one hand's
 * orientation is its other way): the Aim's barrel likewise runs from the right Sense (rear grip,
 * trigger) to the left (front grip) while the left is on the gun, turned about it by the right
 * hand's roll; otherwise it is the right Sense's own aim. "On the gun" (assumptions, no Sony value
 * found): the left is ahead of the right, within 45 degrees of the right hand's aim, 5 to 70 cm away.
 * HITMAN 3's VR guns (PPSA16387) make the two-hand grip a state the left hand enters at each gun's
 * left-hand attach point (ZVRHitmanIsTwoHandedGripCondition, m_PosLeftHandAttach,
 * m_PosLeftPrimingHandAttach): here too it is held until the left is clearly off (60 degrees, 80 cm),
 * so a hand at the edge doesn't flip it every frame. The change eases over 0.1 s, as Call of the
 * Mountain eases its bow hand (BowHandSeekTimeOnRelease). */
#define AIM_CONE_COS 0.7071f
#define AIM_KEEP_COS 0.5f
#define AIM_MIN 0.05f
#define AIM_MAX 0.70f
#define AIM_KEEP_MAX 0.80f
#define AIM_EASE_US 100000.0f
static void vr_gun_pose(u64 time, struct tracked *out) {
  struct sense_state r, l;
  if (sense_is_pad() || !sense_read(1, time, &r) || !r.tracked) {
    vr_move_pose(1, time, out);
    return;
  }
  static const float k_fwd[3] = {0, 0, -1}, k_up[3] = {0, 1, 0};
  float q[4], f[3], up[3], d[3];
  memcpy(q, r.rot, sizeof q);
  qnorm(q);
  qrot(q, k_fwd, f);
  qrot(q, k_up, up);
  static int gripped;
  int two = 0;
  float dist = 0;
  if (sense_read(0, time, &l) && l.tracked) {
    for (int i = 0; i < 3; i++)
      d[i] = l.pos[i] - r.pos[i];
    dist = fsqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (dist > AIM_MIN && dist < (gripped ? AIM_KEEP_MAX : AIM_MAX)) {
      for (int i = 0; i < 3; i++)
        d[i] /= dist;
      two = d[0] * f[0] + d[1] * f[1] + d[2] * f[2] > (gripped ? AIM_KEEP_COS : AIM_CONE_COS);
    }
  }
  gripped = two;
  static float w;
  static u64 last;
  u64 now = now_us();
  float k = last && now > last ? (float)(now - last) / AIM_EASE_US : 1.0f;
  last = now;
  w += ((two ? 1.0f : 0.0f) - w) * (k > 1.0f ? 1.0f : k);
  static u32 was = 2, nlog;
  if ((u32)two != was) {
    LOG_FIRST(nlog, 8, "aim: %s (hands %d cm apart)", two ? "two hands, barrel right -> left" : "one hand",
              (int)(dist * 100.0f));
    was = (u32)two;
  }
  static float held[4]; /* the last two-hand aim, eased out of when the left hand lets go */
  if (two)
    look_rot(d, up, held);
  if (w > 0.001f) {
    float dot = q[0] * held[0] + q[1] * held[1] + q[2] * held[2] + q[3] * held[3];
    float s = dot < 0 ? -1.0f : 1.0f;
    for (int i = 0; i < 4; i++)
      q[i] = q[i] * (1.0f - w) + held[i] * s * w;
    qnorm(q);
  }
  /* The Aim's tracked sphere is at the front of the gun, just past the front grip, where the left hand
   * holds it: with both hands on, the point is the left hand's (the player's own grip spacing), not
   * 10 cm ahead of the trigger hand, which put the game's gun a grip length back towards the face
   * (Bravo Team, js4050 11-07: "I have to fully extend my right arm to aim down sights"). */
  static float front[3];
  if (two)
    memcpy(front, l.pos, sizeof front);
  float off[3], p[3];
  qrot(q, k_move_sphere, off);
  for (int i = 0; i < 3; i++)
    p[i] = r.pos[i] + (front[i] - r.pos[i]) * w + off[i];
  memset(out, 0, sizeof *out);
  vr_tracker_to_game(p, q, &out->pose);
  float mv[3], ma[3];
  hand_motion(2, r.vel, p, mv, ma);
  if (g_seat.ok) {
    qrot(g_seat.yaw_inv, mv, out->vel);
    qrot(g_seat.yaw_inv, ma, out->acc);
  }
  hand_turn(2, r.angvel, out);
  out->head = out->pose;
  out->status = VRT_STATUS_TRACKING;
  out->quality = 9;
}

void vr_device_pose(u32 type, s32 handle, u64 time, struct tracked *out) {
  switch (type) {
  case VRT_DEVICE_HMD:
    vr_get_pose(1, time, out);
    out->status = VRT_STATUS_TRACKING;
    out->quality = 9;
    return;
  case VRT_DEVICE_MOVE: {
    int side = move_side_of_handle(handle);
    vr_move_pose(side < 0 ? 1 : side, time, out);
    return;
  }
  case VRT_DEVICE_GUN:
    vr_gun_pose(time, out);
    return;
  default:
    if (sense_is_pad() && sense_pad_pose(time, out))
      return;
    vr_get_pose(0, time, out);
    out->status = VRT_STATUS_TRACKING;
    out->quality = 9;
    return;
  }
}

void vr_reset_controller(u32 type, s32 handle) {
  if (type == VRT_DEVICE_DUALSHOCK4)
    g_pad.realign = 1;
}
