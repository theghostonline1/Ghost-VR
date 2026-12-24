/* PS VR2 Sense controllers inside the PS4 game, for the games' PS Move and aim controllers: the
 * pads come from libScePad (types 3 left and 4 right, read with scePadVrControllerReadState, as
 * PS5XR and Horizon Call of the Mountain do), the poses from VrTracker2 (devices 2 left, 1 right).
 * libScePad serves PS4 and PS5 processes alike and only opens these types for a PS5 one: its
 * sceKernelIsPs4Process import answers "PS5" on the VR threads (ps5compat.c).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "rumble.h"
#include "sense_seen.h"

static struct {
  volatile s32 pad[2];
  volatile u32 registered[2], connected[2];
  u64 next_try;
  float amp[2];
  u64 amp_until[2];
  u32 vib_mode[2];
  volatile u32 lock, poll_lock;
  volatile u32 vr_polls; /* the VR thread polls (vr2.c game loop): the early poller can stop */
} g_s = {.pad = {-1, -1}};

static void lock(void) {
  while (__atomic_exchange_n(&g_s.lock, 1, __ATOMIC_ACQUIRE))
    sceKernelUsleep(50);
}
static void unlock(void) { __atomic_store_n(&g_s.lock, 0, __ATOMIC_RELEASE); }

/* Opens what is switched on (again every 2 s for controllers switched on later). A thread that
 * libScePad takes for a PS5 one: the VR thread, or the early poller below. */
void sense_poll(void) {
  u64 now = now_us();
  if (now < g_s.next_try || !scePadOpen || g_vr.user_id < 0)
    return;
  if (__atomic_exchange_n(&g_s.poll_lock, 1, __ATOMIC_ACQUIRE))
    return; /* the other poller is at it */
  g_s.next_try = now + 2000000;
  for (int side = 0; side < 2; side++) {
    if (g_s.pad[side] >= 0) {
      /* opened before the game asked for a Move or aim controller: tracked from now on */
      if (!g_s.registered[side] && (g_vr.wants_sense || sense_is_pad()) && sceVrTracker2RegisterDevice) {
        s32 rc = sceVrTracker2RegisterDevice(side ? 1 : 2, g_s.pad[side]);
        g_s.registered[side] = rc == 0;
        LOG("sense: %s controller tracker register 0x%x", side ? "right" : "left", rc);
      }
      continue;
    }
    s32 h = scePadOpen(g_vr.user_id, side ? 4 : 3, 0, 0);
    if (h < 0 && scePadGetHandle)
      h = scePadGetHandle(g_vr.user_id, side ? 4 : 3, 0);
    static u32 n;
    if (h < 0) {
      LOG_FIRST(n, 4, "sense: %s controller not available (0x%x)", side ? "right" : "left", h);
      continue;
    }
    /* tracked (camera LED tracking) only for a game with Move or aim controllers, or whose pad they are */
    s32 rc = !g_vr.wants_sense && !sense_is_pad() ? 1 : sceVrTracker2RegisterDevice ? sceVrTracker2RegisterDevice(side ? 1 : 2, h) : -1;
    g_s.registered[side] = rc == 0;
    g_s.pad[side] = h;
    if (rc == 1)
      LOG("sense: %s controller pad 0x%x, not tracked (the game has no Move or aim controller)",
          side ? "right" : "left", h);
    else
      LOG("sense: %s controller pad 0x%x, tracker register 0x%x", side ? "right" : "left", h, rc);
  }
  /* vibration that ran its time */
  for (int side = 0; side < 2; side++)
    if (g_s.amp_until[side] && now >= g_s.amp_until[side]) {
      g_s.amp_until[side] = 0;
      sense_vibrate(side, 0, 0);
    }
  __atomic_store_n(&g_s.poll_lock, 0, __ATOMIC_RELEASE);
}

void sense_vr_thread_polls(void) { __atomic_store_n(&g_s.vr_polls, 1, __ATOMIC_RELEASE); }

/* Before PS VR2 starts (it waits for the game's VR frames, vr2.c) a Move game has its menus and
 * controller screens with nothing to press: Dreams with only the Sense controllers on sat on its
 * camera screen for good (11-07). The pads need no PS VR2 library, so they open now on a thread of
 * our own that libScePad takes for a PS5 one; poses come once VrTracker2 is in (sense_poll
 * registers them then). */
static void *early_thread(void *arg) {
  (void)arg;
  ps5compat_mark_thread();
  ps5compat_pad();
  LOG("sense: early poller up (Sense controllers for the game before PS VR2)");
  for (u64 until = now_us() + 600000000ull; !g_s.vr_polls && now_us() < until;) {
    sense_poll();
    sceKernelUsleep(200000);
  }
  LOG("sense: early poller done (%s)", g_s.vr_polls ? "the VR thread polls now" : "timed out");
  return 0;
}

void sense_start_early(void) {
  static volatile u32 started;
  if (g_s.vr_polls || __atomic_exchange_n(&started, 1, __ATOMIC_ACQ_REL))
    return;
  u8 attr[64], thr[16];
  scePthreadAttrInit(attr);
  scePthreadAttrSetstacksize(attr, 128 * 1024);
  int rc = scePthreadCreate(thr, attr, early_thread, 0, "TGOVR sense");
  scePthreadAttrDestroy(attr);
  if (rc)
    LOG("sense: early poller -> 0x%x", rc);
}

/* How long PS VR2's cameras lost a controller, when they see it again. The game's threads read here too: one at a time. */
static void sight_log(int side, s32 quality, const float pos[3]) {
  static sense_sight sight[2];
  static volatile u32 busy[2];
  if (__atomic_exchange_n(&busy[side & 1], 1, __ATOMIC_ACQUIRE))
    return;
  sense_sight *s = &sight[side & 1];
  uint64_t gone;
  float off;
  if (sense_sight_read(s, quality, pos, now_us(), &gone, &off) == 2 && s->times <= 40)
    LOG("sense: %s controller was out of the cameras' sight for %d ms, held at %d %d %d cm; seen again %d cm from there",
        side ? "right" : "left", (int)(gone / 1000), (int)(s->at[0] * 100), (int)(s->at[1] * 100), (int)(s->at[2] * 100),
        (int)(off * 100));
  __atomic_store_n(&busy[side & 1], 0, __ATOMIC_RELEASE);
}

static int sense_raw(int side, u64 time, struct sense_state *out) {
  memset(out, 0, sizeof *out);
  out->rot[3] = 1.0f;
  s32 h = g_s.pad[side & 1];
  if (h < 0 || !scePadVrControllerReadState)
    return 0;
  u8 raw[0x68] __attribute__((aligned(16)));
  memset(raw, 0, sizeof raw);
  if (scePadVrControllerReadState(h, raw) != 0 || !(raw[0x40] & 1)) {
    if (g_s.connected[side])
      LOG("sense: %s controller gone", side ? "right" : "left");
    g_s.connected[side] = 0;
    return 0;
  }
  if (!g_s.connected[side])
    LOG("sense: %s controller connected", side ? "right" : "left");
  g_s.connected[side] = 1;
  out->connected = 1;
  u32 b = *(u32 *)raw;
  out->intercepted = (b & 0x80000000u) != 0;
  out->buttons = out->intercepted ? 0 : b;
  out->touch = out->intercepted ? 0 : *(u32 *)(raw + 0x0c);
  out->stick[0] = ((float)raw[4] - 128.0f) / 127.0f;
  out->stick[1] = -((float)raw[5] - 128.0f) / 127.0f;
  out->trigger = out->intercepted ? 0 : raw[8] > raw[9] ? raw[8] : raw[9];
  *(side ? &out->r2 : &out->l2) = out->trigger;
  memcpy(out->imu_acc, raw + 0x14, 12);
  memcpy(out->imu_gyro, raw + 0x20, 12);
  if (!g_s.registered[side] || !sceVrTracker2GetResult)
    return 1;
  u8 gp[0x20], res[0xa0] __attribute__((aligned(16)));
  memset(gp, 0, sizeof gp);
  *(u32 *)(gp + 0x00) = 0x20;
  *(s32 *)(gp + 0x04) = h;
  u64 limit = now_us() + 24000; /* as CotM: no further ahead than now + 24 ms */
  *(u64 *)(gp + 0x10) = time > limit ? limit : time;
  /* on the agent's stack: the game's Move reads come on its own threads (vr2_tracker_result) */
  /* +4 is "connected", not "tracked" (sense_seen.h): a controller not seen yet has no pose, and the game's Move says so */
  if (vr2_tracker_result(gp, res, sizeof res) == 0 && *(u32 *)(res + 4)) {
    const s32 quality = *(const s32 *)(res + 0x1c);
    sight_log(side, quality, (const float *)(res + 0x60));
    if (sense_has_place(quality, vr2_tracker_says(), (const float *)(res + 0x60), (const float *)(res + 0x70))) {
      out->tracked = 1;
      memcpy(out->pos, res + 0x60, 12);
      memcpy(out->rot, res + 0x70, 16);
      memcpy(out->vel, res + 0x80, 12);
      memcpy(out->angvel, res + 0x90, 12);
    }
  }
  return 1;
}

/* what the game's `side` gets: the controller in that hand, or the other one with the hands swapped (buttons.c). The menu
 * in the headset sees it first (menu.c), then the player's button map, then their own turning the sticks (comfort.c) */
int sense_read(int side, u64 time, struct sense_state *out) {
  int phys = buttons_side(side);
  int on = standin_hand(phys, sense_raw(phys, time, out), out);
  feel_sense(phys, out);
  if (on)
    perf_sense(phys, out), menu_sense(phys, out);
  buttons_sense(phys, out);
  if (on)
    comfort_sense(side & 1, out);
  return on;
}

int sense_connected(int side) { return g_s.connected[side & 1]; }
int sense_on_cameras(void) {
  return (g_s.registered[0] && g_s.connected[0]) || (g_s.registered[1] && g_s.connected[1]);
}

/* amp 0..1 for ms (0: until changed) */
void sense_vibrate(int side, float amp, u32 ms) {
  s32 h = g_s.pad[side & 1];
  side &= 1;
  if (h < 0 || !scePadVrControllerSetVibration)
    return;
  lock();
  /* A Sense controller is pad type 3/4, and libScePad's DualSense setters refuse those
   * (scePadSetVibrationMode/scePadSetVibration -> 0x80920003 in its handle check, sub_13e0 on 13.60:
   * reports 235/244 and every Beat Saber run before). Its own setters take them:
   * scePadVrControllerSetVibrationMode (Wf6-PNCyY20) and scePadVrControllerSetVibration
   * (DGCwN1Lmmys, one intensity byte, an ioctl to the controller). Still from a PS5 thread. */
  ps5compat_borrow(1);
  if (!g_s.vib_mode[side] && scePadVrControllerSetVibrationMode) {
    s32 rc = scePadVrControllerSetVibrationMode(h, 2);
    static u32 nm;
    LOG_FIRST(nm, 4, "sense: vibration mode (Sense pad 0x%x, VR setter) -> 0x%x", h, rc);
    g_s.vib_mode[side] = 1; /* once: the intensity call answers for itself */
  }
  amp = amp < 0 ? 0 : amp > 1 ? 1 : amp;
  /* the strength the player chose (Settings > In the headset > Rumble in games, core/rumble.h), and this game's */
  float a = amp * rumble_factor(tgovr_hdr.rumble) * setting(VRSET_RUMBLE);
  u8 m = (u8)((a > 1 ? 1 : a) * 255.0f + 0.5f);
  s32 vrc = scePadVrControllerSetVibration(h, m);
  ps5compat_borrow(0);
  static u32 nv, nok;
  if (vrc != 0)
    LOG_FIRST(nv, 4, "sense: vibration (Sense pad 0x%x, %u) -> 0x%x", h, m, vrc);
  else if (m)
    LOG_FIRST(nok, 2, "sense: vibration (Sense pad 0x%x, %u, %u ms) -> 0x0", h, m, ms);
  g_s.amp[side] = amp;
  g_s.amp_until[side] = amp > 0 && ms ? now_us() + (u64)ms * 1000 : 0;
  unlock();
}

int sense_triggers(const void *effects) {
  if (!g_s.connected[0] || !g_s.connected[1] || !scePadVrControllerSetTriggerEffects)
    return -1;
  return scePadVrControllerSetTriggerEffects(g_s.pad[0], g_s.pad[1], effects);
}
