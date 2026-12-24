/* The VR-relevant parts of the shared system libraries: sysmodule loads, the main video output's VR
 * mode and its 120 / 90 Hz pacing, the social screen's TV picture, audio routing, the DualShock 4's
 * motion and buttons, system events (view reset) and status.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"

#define VBL_USER_ID 0x7a5b
#define END_AFTER_START_US 1500 /* the reprojection's end event after its start (vblank_thread) */
#define VBL_START_USER_ID 0x7a5c
#define FLIP_USER_ID 0x7a5d
/* The flip events the game was handed, newest last: when it stalls in WaitEqueue [flip] after
 * leaving the headset (Squadrons 86-103: the blank flip's event delivered, then Job1 waited again),
 * the stall report says which flip_args it got and when, against the frames it handed over. */
static struct { u64 at; s64 arg; u8 owed; } g_fliplog[8];
static volatile u32 g_fliplog_n, g_flips_raised;
/* the social screen's flip udata (h_sceVideoOutAddFlipEvent), and flip events handed to the game by whose */
static int social_port(s32 vo);
static volatile u64 g_social_flip_udata;
static volatile u32 g_fl_ours, g_fl_main, g_fl_social;
static volatile u32 g_mirror_flips_dropped; /* the console's flip events for the mirror's flips (WaitEqueue) */
/* The TV mirror (mirror.c) flips the game's main port with each frame the game hands over, so it holds that port
 * only while the game is in VR: once the game has ended its reprojection (ReprojectionStop / Finalize clear
 * vr_active, and no frame comes for the mirror to flip) the port is the game's again, its flips go there and their
 * events and status are the console's. Squadrons 436 (CUSA15089 01.00): Stop, Finalize and a blank flip 20 ms after
 * the mirror's last flip; that blank kept off the TV, with the event and status TGOVR made up for it, left Job1 in
 * WaitEqueue [flip] for good, where the same blank sent to the port after Finalize (twice in that log, before the
 * mirror ran) let it go on within 23 ms. */
static int mirror_holds_main_port(void) { return g_vr.vr_active && now_us() - g_vr.mirror_flip_us < 300000; }

#define EVFILT_USER_ (-11)
#define EVFILT_VIDEO_OUT_ (-13)

/* The queues with a vblank event of the main port. A game can have several (Tetris Effect has two)
 * and each needs the VR refresh: a queue left out waits for ever. */
#define VBL_N 8
#define VBL_IN_VR 2 /* moved: 0 on the TV, 1 moved to the VR refresh, VBL_IN_VR added in VR mode */
static struct {
  void *eq, *udata;
  s32 vo;
  volatile s32 moved;
  u64 last; /* vbl_count of the last event handed over on this queue */
  u32 handed, refreshes, multi; /* events handed in the last 10 s, the refreshes they stood for, those for 2+ */
} g_vbl[VBL_N];
static u32 g_vbl_status_reads; /* sceVideoOutGetVblankStatus answered from the VR refresh, last 10 s */

static void *vblank_thread(void *arg);
static int vbl_slot(void *eq, s32 vo);
static s32 g_main_port = -1; /* the game's main video port (bus 0) */
static int once(volatile u32 *flag) { return __atomic_exchange_n(flag, 1, __ATOMIC_ACQ_REL) == 0; }

/* Starts the agent's threads once there is something for them to do (also after a hot swap,
 * where the game set its events up with the previous agent). Called from frequent hooks. */
void agent_tick(void) {
  static volatile u32 vblank_started;
  if ((g_vr.end_eq || g_vr.start_eq || g_vr.vbl_eq || g_vr.flip_eq) && !vblank_started &&
      once(&vblank_started)) {
    u8 attr[64], thr[16];
    scePthreadAttrInit(attr);
    scePthreadAttrSetstacksize(attr, 256 * 1024);
    int rc = scePthreadCreate(thr, attr, vblank_thread, 0, "TGOVR vblank");
    scePthreadAttrDestroy(attr);
    LOG("agent: vblank thread -> 0x%x", rc);
  }
  /* PS VR2 once the game has been handing over VR frames for a while (about 2 s; loading the PS5
   * libraries while a game is still starting up took the console down once) */
  static volatile u32 vr2_once;
  if (g_vr.vr2_started != VR2_BUILD && g_vr.frames_in > 120 && once(&vr2_once)) {
    g_vr.vr2_started = VR2_BUILD;
    vr2_start();
  }
}

/* ---------------------------------------------------------------- refresh events */
static void nap_until(u64 at) {
  for (u64 t; (t = now_us()) < at;)
    sceKernelUsleep(at - t > 1500 ? (u32)(at - t - 1200) : 50);
}

/* The game's events once: the reprojection's start, the flip, the callbacks, the vblank, the reprojection's end. */
static void vr_events(void) {
  u64 started_at = now_us();
  if (g_vr.start_eq)
    sceKernelTriggerUserEvent(g_vr.start_eq, g_vr.start_id, 0);
  {
    /* At half rate a frame is shown for two refreshes, then the newest one the game handed over
     * (reporting each frame as shown at once lets a 60 fps game run a frame per refresh). */
    static u32 shown_for, shown_w;
    u32 w = g_vr.frame_w, hold = vr2_half_rate() && !rate_every_second() ? 2 : 1;
    if (++shown_for >= hold && w != shown_w) {
      shown_w = w;
      g_vr.vbl_flip_arg = g_vr.frame[w & 3].flip_arg;
      shown_for = 0;
    }
    /* Sony's reprojection pass flips the game's display buffer on every refresh that has a frame,
     * a frame shown again included, so games count flips as refreshes: WipEout waits for two per
     * frame. flip_arg says nothing about a new frame: WipEout's is the buffer index, 0 first. */
    if (shown_w && g_vr.flip_eq && g_vr.vr_active) {
      g_vr.flip_count++;
      __atomic_fetch_add(&g_flips_raised, 1, __ATOMIC_RELAXED);
      sceKernelTriggerUserEvent(g_vr.flip_eq, FLIP_USER_ID, 0);
    }
  }
  /* the game's callbacks around each reprojection pass (hmd.c) */
  if (g_vr.reproj_cb[0] && g_vr.vr_active) {
    u64 rec[2][9];
    memset(rec, 0, sizeof rec);
    void (*before)(void *) = g_vr.reproj_cb[0], (*after)(void *) = g_vr.reproj_cb[1];
    rec[0][0] = rec[1][0] = now_us();
    rec[0][3] = (u64)g_vr.reproj_cb_user[0], rec[1][3] = (u64)g_vr.reproj_cb_user[1];
    if (before && after) {
      before(rec[0]);
      after(rec[1]);
    }
  }
  if (g_vr.vbl_eq) {
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    g_vr.vbl_tsc = ((u64)hi << 32) | lo;
    g_vr.vbl_time = now_us();
    g_vr.vbl_count++;
    for (int i = 0; i < VBL_N; i++)
      if (g_vbl[i].moved)
        sceKernelTriggerUserEvent(g_vbl[i].eq, VBL_USER_ID, 0);
  }
  if (g_vr.end_eq) {
    /* Sony's reprojection raises the end event once its pass is built and the pass's flip submitted
     * (libSceHmd sub_fff0: start 0x101af, SubmitFlip 0x106e4, end 0x1091d), not with the start. Blood & Truth
     * clears each event and adds it again before it waits (eboot 0x18a4149-0x18a4207: DeleteUserEvent,
     * AddUserEvent, WaitEqueue, for start 0x80 and end 0x81): raised together, the end was cleared before it
     * waited, so every wait took a full refresh and its 60 fps came out at 30 (reports 171, 193, 212, 287:
     * 600 start and 600 end waits a 10 s, 8.3 ms each, Frame 33.33ms). */
    while (g_vr.start_eq && now_us() - started_at < END_AFTER_START_US)
      sceKernelUsleep(100);
    int rc = sceKernelTriggerUserEvent(g_vr.end_eq, g_vr.end_id, 0);
    if (rc != 0) {
      /* the real library adds the user event to the game's queue itself */
      int a = sceKernelAddUserEvent(g_vr.end_eq, g_vr.end_id);
      int rc2 = sceKernelTriggerUserEvent(g_vr.end_eq, g_vr.end_id, 0);
      static u32 n;
      LOG_FIRST(n, 4, "vblank: trigger -> 0x%x, AddUserEvent -> 0x%x, trigger -> 0x%x", rc, a,
                rc2);
    }
  }
}

/* The PS VR reprojection's start and end-of-refresh events, which games pace on, and the main
 * port's vblank on the same queue. Once PS VR2 shows the game they follow the headset's own
 * refreshes (each flip Hmd2 makes); before that, and if a refresh is late, a clock at the rate of
 * the VR mode the game chose. A clock of its own would drift from the headset's. */
static void *vblank_thread(void *arg) {
  (void)arg;
  u64 next_ns = now_us() * 1000, last_sync = 0, last_report = now_us();
  u32 seen = gen1_refreshes(), locked = 0, switches = 0;
  u64 clock_since = 0;
  int said_again = 0;
  while (g_shared.cmd != CMD_QUIT) {
    u32 hz = rate_hz();
    u64 period_ns = hz == 90 ? 1001000000ull / 90 : 1001000000ull / 120;
    u32 period_us = (u32)(period_ns / 1000);
    if (locked && last_sync + period_us - 1300 > now_us())
      sceKernelUsleep((u32)(last_sync + period_us - 1300 - now_us()));
    u64 t0 = now_us();
    int synced = 0;
    for (u64 t = t0; t - t0 < (locked ? 6000 : 1000); t = now_us()) {
      u32 r = gen1_refreshes();
      if (r != seen) {
        seen = r, synced = 1;
        break;
      }
      sceKernelUsleep(locked ? 200 : 500);
    }
    if (synced != (int)locked) {
      locked = synced;
      if (switches++ < 16)
        LOG("vblank: %s", locked ? "on the headset's refreshes" : "on the clock");
      /* the headset stopped refreshing while in VR: say where the VR thread is, now and 3 s on */
      if (!locked && g_vr.vr_active && switches < 16) {
        vr2_say_where("the headset's refreshes stopped");
        clock_since = now_us(), said_again = 0;
      }
    }
    if (!locked && clock_since && !said_again && now_us() - clock_since > 3000000) {
      said_again = 1;
      if (g_vr.vr_active)
        vr2_say_where("still no refresh from the headset after 3 s");
    }
    if (locked)
      clock_since = 0;
    if (synced) {
      last_sync = now_us();
      next_ns = last_sync * 1000;
    } else {
      next_ns += period_ns;
      u64 t = now_us(), next = next_ns / 1000;
      if (next > t)
        sceKernelUsleep((u32)(next - t));
      else if (t - next > 100000)
        next_ns = t * 1000;
    }
    u32 k = __atomic_fetch_add(&g_vr.vblanks, 1, __ATOMIC_RELAXED);
    /* A game whose frames stop before PS VR2 starts never reaches vr2.c's stall report: No Heroes
     * Allowed (report 144) handed over 3 frames, stopped its reprojection 65 ms later and hung, with
     * nothing in the log to say where. Once, the same list of where its threads wait. */
    {
      static u32 said;
      u64 lf = g_vr.last_frame_us, t = now_us();
      if (!said && g_vr.frames_in && g_vr.vr2_started != VR2_BUILD && lf && t > lf && t - lf > 10000000u) {
        said = 1;
        waitprof_stalls(1000000, "no frame from the game for 10 s (PS VR2 not started yet)");
      }
      /* ...and one that opened the headset and never handed a frame: Skyrim VR (535) set up its reprojection, loaded
       * a module and sat 70 s on a black screen with nothing more in the log */
      const u64 opened = g_vr.hmd_open_us;
      if (!said && !g_vr.frames_in && opened && t > opened && t - opened > 30000000u) {
        said = 1;
        waitprof_stalls(1000000, "no frame from the game 30 s after it opened the headset");
      }
    }
    if (now_us() - last_report > 60000000) {
      last_report = now_us();
      LOG("status: %u refreshes, %u frames from the game, %u tracker reads", k + 1,
          g_vr.frames_in, g_vr.tracker_reads);
      if (g_mirror_flips_dropped)
        LOG("status: %u flip events of the TV mirror's kept from the game", g_mirror_flips_dropped);
      defaults_report();
    }
    calib_tick(); /* Blood & Truth's calibration, for the log */
    /* once a refresh, as on PS VR; twice, or every second refresh, for a game at 90 or 120 frames (engine.c) */
    const u64 t0_events = now_us();
    const int rounds = rate_events(k, synced && g_vr.vr_active);
    for (int e = 0; e < rounds; e++) {
      nap_until(t0_events + rate_later_us() + (u64)e * period_us / 2);
      vr_events();
    }
  }
  return 0;
}

/* ---------------------------------------------------------------- main port */
/* The game paces its renderer on vblank events of its main port (on the queue it gave the PS VR
 * reprojection) and on that port's flip status: with PS VR the reprojection flipped it every
 * refresh with each frame's flip_arg. Here it is the 60 Hz TV and nothing flips it, which would
 * hold the game to 30 fps. Its vblank event there is replaced by a user event raised every VR
 * refresh, handed to the game as a VideoOut event, and the port's flip status counts them. */
s32 h_sceVideoOutAddVblankEvent(void *eq, s32 vo, void *udata) {
  if (eq && (eq == g_vr.end_eq || eq == g_vr.start_eq || vo == g_vr.vr_mode_vo)) {
    s32 rc = sceKernelAddUserEventEdge(eq, VBL_USER_ID);
    int k = vbl_slot(eq, vo);
    if (k >= 0) {
      g_vbl[k].udata = udata;
      if (!g_vbl[k].moved)
        g_vbl[k].moved = VBL_IN_VR;
    }
    g_vr.vbl_eq = eq;
    g_vr.main_vo = vo;
    LOG("videoout: AddVblankEvent(eq %p, port 0x%x) in VR -> VR refresh user event (0x%x)", eq, vo,
        rc);
    agent_tick();
    return 0;
  }
  s32 rc = CALL_ORIG(s32(*)(void *, s32, void *), sceVideoOutAddVblankEvent, eq, vo, udata);
  if (rc == 0 && eq && vo == g_main_port) {
    int k = vbl_slot(eq, vo);
    if (k >= 0) {
      g_vbl[k].udata = udata;
      LOG("videoout: AddVblankEvent(eq %p, port 0x%x) before VR: follows the VR refresh in VR mode",
          eq, vo);
    }
  }
  return rc;
}

/* A vblank event added on the main port before it went to VR mode (Unreal titles add theirs right
 * after sceVideoOutOpen and pace on it: Farpoint, Batman, Moss, Tetris Effect wait for a vblank and
 * once more if sceVideoOutGetEventCount is odd, one frame per two vblanks). On PS VR the port's
 * vblanks followed its 119.88 Hz VR mode, so that was 60 fps; left on the 60 Hz TV it is 30. When
 * the port goes to VR mode the TV's vblank event leaves the queue and the VR refresh event takes its
 * place, and the other way round when it goes back to 2D. */
static int vbl_slot(void *eq, s32 vo) {
  for (int i = 0; i < VBL_N; i++)
    if (!g_vbl[i].eq || (g_vbl[i].eq == eq && g_vbl[i].vo == vo)) {
      g_vbl[i].vo = vo;
      g_vbl[i].eq = eq;
      return i;
    }
  LOG("videoout: more than %d vblank queues, eq %p gets no VR refresh", VBL_N, eq);
  return -1;
}

/* The queue's entry if the VR refresh goes to it, or -1 */
static int vbl_queue(void *eq) {
  for (int i = 0; g_vr.vbl_eq && i < VBL_N; i++)
    if (g_vbl[i].eq == eq && g_vbl[i].moved)
      return i;
  return -1;
}

/* The calls vbl_follow_vr makes are the agent's own imports. One the game doesn't import itself is filled in late
 * (CMD_RESOLVE, sent as PS VR2's libraries load), and a game that sets VR mode before that reached it empty:
 * EVEREST VR (report 266) jumped to 0 from inside its sceVideoOutConfigureOutputMode (rdi its vblank queue, rsi
 * the port: sceVideoOutDeleteVblankEvent's arguments; "51 resolved later", no "resolved" line before the crash).
 * They are resolved there and then; still empty, the vblank event stays the TV's. */
static int vbl_calls_ready(void) {
  if (sceVideoOutDeleteVblankEvent && sceKernelAddUserEventEdge && sceKernelDeleteUserEvent)
    return 1;
  agent_request(CMD_RESOLVE);
  if (sceVideoOutDeleteVblankEvent && sceKernelAddUserEventEdge && sceKernelDeleteUserEvent)
    return 1;
  static u32 n;
  LOG_FIRST(n, 2, "videoout: the vblank calls aren't resolved (%p %p %p): the game's vblank event stays the TV's",
            (void *)sceVideoOutDeleteVblankEvent, (void *)sceKernelAddUserEventEdge, (void *)sceKernelDeleteUserEvent);
  return 0;
}

static void vbl_follow_vr(s32 vo, int vr) {
  int ready = -1;
  for (int i = 0; i < VBL_N; i++) {
    if (!g_vbl[i].eq || g_vbl[i].vo != vo || g_vbl[i].moved == vr || g_vbl[i].moved == VBL_IN_VR)
      continue;
    if (ready < 0)
      ready = vbl_calls_ready();
    if (!ready)
      break;
    s32 a, b;
    if (vr) {
      a = sceVideoOutDeleteVblankEvent(g_vbl[i].eq, vo);
      b = sceKernelAddUserEventEdge(g_vbl[i].eq, VBL_USER_ID);
      g_vr.vbl_eq = g_vbl[i].eq;
      g_vr.main_vo = vo;
    } else {
      a = sceKernelDeleteUserEvent(g_vbl[i].eq, VBL_USER_ID);
      b = CALL_ORIG(s32(*)(void *, s32, void *), sceVideoOutAddVblankEvent, g_vbl[i].eq, vo,
                    g_vbl[i].udata);
    }
    g_vbl[i].last = 0;
    g_vbl[i].moved = vr;
    LOG("videoout: vblank event on eq %p, port 0x%x -> %s (0x%x 0x%x)", g_vbl[i].eq, vo,
        vr ? "VR refresh" : "TV again", a, b);
  }
  if (vr) {
    agent_tick();
    return;
  }
  g_vr.vbl_eq = 0;
  for (int i = 0; i < VBL_N; i++)
    if (g_vbl[i].moved)
      g_vr.vbl_eq = g_vbl[i].eq;
}

/* Where the game waits: per queue, calls, time inside and timeouts, logged every 10 s while it
 * runs in VR (a game held on a wait that never ends shows here, as Farpoint's did). */
#define WQ_N 8
static struct {
  void *eq;
  u32 calls, timeouts, timo_us;
  u64 waited_us;
} g_wq[WQ_N];

static void wait_report(u64 now) {
  static u64 last;
  if (!last)
    last = now;
  if (now - last < 10000000)
    return;
  last = now;
  for (int i = 0; i < WQ_N; i++)
    if (g_wq[i].eq && g_wq[i].calls) {
      LOG("wait: queue %p: %u waits, %lu ms inside, %u timeouts (timeout %u us)%s", g_wq[i].eq,
          g_wq[i].calls, (unsigned long)(g_wq[i].waited_us / 1000), g_wq[i].timeouts, g_wq[i].timo_us,
          g_wq[i].eq == g_vr.flip_eq ? " [flip]" : vbl_queue(g_wq[i].eq) >= 0 ? " [vblank]" : "");
      if (g_wq[i].eq == g_vr.flip_eq) {
        LOG("wait: flip events handed: %u for the headset's frames, %u the console's on the main port, %u the "
            "social screen's", g_fl_ours, g_fl_main, g_fl_social);
        g_fl_ours = g_fl_main = g_fl_social = 0;
      }
      /* GT Sport 392 ("races like a video at 2x speed", 120 Hz VR mode, 60 frames a second handed): which
       * vblanks its clock was fed, beside the flip events above (its queue took both, 300 waits a second) */
      int v = vbl_queue(g_wq[i].eq);
      if (v >= 0) {
        LOG("wait: vblank events handed: %u for %u refreshes (%u for 2 or more), %lu refreshes counted; %u "
            "vblank status reads", g_vbl[v].handed, g_vbl[v].refreshes, g_vbl[v].multi,
            (unsigned long)g_vr.vbl_count, g_vbl_status_reads);
        g_vbl[v].handed = g_vbl[v].refreshes = g_vbl[v].multi = 0;
        g_vbl_status_reads = 0;
      }
      g_wq[i].calls = g_wq[i].timeouts = 0;
      g_wq[i].waited_us = 0;
    }
}

void flip_trace_report(void) {
  u64 now = now_us();
  u32 n = g_fliplog_n;
  char line[200];
  u32 used = 0;
  for (u32 i = n > 8 ? n - 8 : 0; i < n && used < sizeof line - 40; i++) {
    const typeof(g_fliplog[0]) *f = &g_fliplog[i & 7];
    used += (u32)agent_snprintf(line + used, sizeof line - used, "%s%ld%s %lu ms ago", used ? ", " : "", (long)f->arg,
                          f->owed ? " (blank)" : "", (unsigned long)((now - f->at) / 1000));
  }
  line[used] = 0;
  LOG("stall: flip events: %u raised, %u handed to the game; last: %s", g_flips_raised, n, used ? line : "none");
  LOG("stall: frames' flip_args: %ld %ld %ld %ld (newest %u), shown %ld", (long)g_vr.frame[0].flip_arg,
      (long)g_vr.frame[1].flip_arg, (long)g_vr.frame[2].flip_arg, (long)g_vr.frame[3].flip_arg, g_vr.frame_w & 3,
      (long)g_vr.vbl_flip_arg);
}

s32 h_sceKernelWaitEqueue(void *eq, u8 *ev, s32 num, s32 *out, u32 *timo) {
  u64 t0 = now_us();
  u32 tv = timo ? *timo : 0;
  u64 *fp = (u64 *)__builtin_frame_address(0), *cf = (u64 *)fp[0];
  u64 up = cf && !((u64)cf & 7) && (u64)cf - (u64)fp < 0x100000 ? cf[1] : 0;
  int slot = waitprof_enter(WAIT_EQUEUE, (u64)__builtin_return_address(0), up, (u64)eq);
  /* The TV mirror flips the game's main port (mirror.c), and the console raises a flip event on the
   * game's queue for each of those flips, beside the one TGOVR raises per refresh shown (vblank_thread).
   * PS VR's reprojection made only the latter, so a game that counts flips counted both: WipEout, two
   * flips a frame, ran at 80 fps on 160 events a second once the mirror ran (report 141: 1200 flip
   * waits answered in 10 s before, 1600 after), and half rate showed its frames unevenly ("less
   * fluid"). While the mirror owns the port those are dropped; a wait left with none waits again. */
  s32 rc;
  u32 left = tv;
  for (int round = 0;; round++) {
    rc = CALL_ORIG(s32(*)(void *, u8 *, s32, s32 *, u32 *), sceKernelWaitEqueue, eq, ev, num, out,
                   timo ? &left : 0);
    if (rc != 0 || !ev || !out || eq != g_vr.flip_eq || g_vr.flip_vo != g_main_port || !mirror_holds_main_port())
      break;
    s32 kept = 0;
    for (s32 i = 0; i < *out; i++) {
      u8 *e = ev + (u64)i * 32;
      if (*(s16 *)(e + 8) == EVFILT_VIDEO_OUT_ && (*(u64 *)e >> 48) == 6) {
        __atomic_fetch_add(&g_mirror_flips_dropped, 1, __ATOMIC_RELAXED);
        continue;
      }
      if (kept != i)
        memcpy(ev + (u64)kept * 32, e, 32);
      kept++;
    }
    *out = kept;
    if (kept || round >= 64)
      break;
    if (timo) {
      u64 spent = now_us() - t0;
      left = spent >= tv ? 0 : (u32)(tv - spent);
    }
  }
  waitprof_leave(slot);
  if (g_vr.vr_active) {
    u64 t1 = now_us();
    int k = -1;
    for (int i = 0; i < WQ_N && k < 0; i++)
      if (g_wq[i].eq == eq || !g_wq[i].eq)
        k = i;
    if (k >= 0) {
      g_wq[k].eq = eq;
      g_wq[k].calls++;
      g_wq[k].waited_us += t1 - t0;
      g_wq[k].timo_us = tv;
      if (rc != 0)
        g_wq[k].timeouts++;
    }
    wait_report(t1);
  }
  int v = rc == 0 && eq ? vbl_queue(eq) : -1;
  if (rc == 0 && eq && (v >= 0 || eq == g_vr.flip_eq) && ev && out)
    for (s32 i = 0; i < *out; i++) {
      u8 *e = ev + (u64)i * 32; /* struct kevent: ident, filter, flags, fflags, data, udata */
      if (*(s16 *)(e + 8) == EVFILT_VIDEO_OUT_ && (*(u64 *)e >> 48) == 6 && eq == g_vr.flip_eq) {
        if (g_social_flip_udata && *(u64 *)(e + 24) == g_social_flip_udata)
          g_fl_social++;
        else
          g_fl_main++;
      }
      if (*(s16 *)(e + 8) != EVFILT_USER_)
        continue;
      /* As the console's own events reach a PS4 process (13.60 libSceVideoOut): the event in
       * ident bits 48-63 (6 flip, 7 vblank; sceVideoOutGetEventId), data bits 12-15 the number of
       * refreshes the event stands for (sceVideoOutGetEventCount), data >> 16 its value. */
      if (*(u64 *)e == VBL_USER_ID && v >= 0) {
        u64 c = g_vr.vbl_count, last = g_vbl[v].last, n = last && c > last ? c - last : 1;
        g_vbl[v].last = c;
        g_vbl[v].handed++, g_vbl[v].refreshes += (u32)(n > 15 ? 15 : n), g_vbl[v].multi += n > 1;
        *(u64 *)e = 7ull << 48; /* SCE_VIDEO_OUT_EVENT_VBLANK */
        *(s16 *)(e + 8) = EVFILT_VIDEO_OUT_;
        *(u64 *)(e + 16) = (c << 16) | ((n > 15 ? 15 : n) << 12);
        *(u64 *)(e + 24) = (u64)g_vbl[v].udata;
      } else if (*(u64 *)e == FLIP_USER_ID && eq == g_vr.flip_eq) {
        /* SCE_VIDEO_OUT_EVENT_FLIP; data: time 12 bits, count 4, the frame's flip_arg above. A
         * blank flip kept off the TV is owed first: the game waits for its own flip_arg. */
        s64 arg = g_vr.vbl_flip_arg;
        u8 owed = 0;
        if (__atomic_exchange_n(&g_vr.owed_flip, 0, __ATOMIC_ACQ_REL)) {
          arg = g_vr.owed_flip_arg;
          owed = 1;
          static u32 n;
          LOG_FIRST(n, 8, "videoout: flip event for the game's blank flip (arg %ld)", (long)arg);
        }
        *(u64 *)e = 6ull << 48;
        *(s16 *)(e + 8) = EVFILT_VIDEO_OUT_;
        *(u64 *)(e + 16) = ((u64)arg << 16) | (1u << 12);
        *(u64 *)(e + 24) = g_vr.flip_udata;
        g_fl_ours++;
        u32 k = __atomic_fetch_add(&g_fliplog_n, 1, __ATOMIC_RELAXED);
        g_fliplog[k & 7].at = now_us(), g_fliplog[k & 7].arg = arg;
        g_fliplog[k & 7].owed = owed;
      }
    }
  return rc;
}

/* The game's flip event: with PS VR the reprojection flipped the game's display buffers on this
 * port with each frame's flip_arg, and games pace on that event (Farpoint: 5 fps on its timeouts
 * without it). Here nothing flips that port, so a user event on the same queue stands in, raised
 * as each frame is shown on the headset (vblank_thread) and reported as the flip (WaitEqueue). */
/* The social screen's port (bus 5) flips for real on the console, which raises its flip events itself. Touhou
 * Kobuto V (report 327) adds flip events for its main port and then its social port on one queue: the stand-in
 * went to the social port (its udata on every event raised for the headset's frames, and the mirror's own flip
 * events no longer kept from the game, as that check wants the main port), and the game ran at 30 fps. */

s32 h_sceVideoOutAddFlipEvent(void *eq, s32 vo, void *udata) {
  s32 rc = CALL_ORIG(s32(*)(void *, s32, void *), sceVideoOutAddFlipEvent, eq, vo, udata);
  if (rc == 0 && eq && social_port(vo)) {
    g_social_flip_udata = (u64)udata;
    LOG("videoout: AddFlipEvent(eq %p, port 0x%x) -> 0x%x: the social screen's, its flips the console's", eq, vo, rc);
    return rc;
  }
  if (rc == 0 && eq) {
    s32 u = sceKernelAddUserEventEdge(eq, FLIP_USER_ID);
    g_vr.flip_vo = vo;
    g_vr.flip_udata = (u64)udata;
    g_vr.flip_eq = eq;
    LOG("videoout: AddFlipEvent(eq %p, port 0x%x) -> 0x%x; raised as frames are shown (0x%x)", eq, vo,
        rc, u);
    agent_tick();
  }
  return rc;
}

/* SceVideoOutFlipStatus: count, processTime, tsc, flipArg, submitTsc, reserved, gcQueueNum,
 * flipPendingNum, currentBuffer */
s32 h_sceVideoOutGetFlipStatus(s32 vo, u64 *st) {
  if (st && g_vr.vr_active && g_vr.flip_eq && vo == g_vr.flip_vo && !(g_vr.vbl_eq && vo == g_vr.main_vo)) {
    memset(st, 0, 0x40);
    st[0] = g_vr.flip_count;
    st[1] = now_us();
    st[3] = (u64)g_vr.vbl_flip_arg;
    return 0;
  }
  if (g_vr.vbl_eq && vo == g_vr.main_vo && st && g_vr.vr_active) {
    memset(st, 0, 0x40);
    st[0] = g_vr.vbl_count;
    st[1] = g_vr.vbl_time;
    st[2] = g_vr.vbl_tsc;
    st[3] = (u64)g_vr.vbl_flip_arg;
    st[4] = g_vr.vbl_tsc;
    return 0;
  }
  s32 rc = CALL_ORIG(s32(*)(s32, u64 *), sceVideoOutGetFlipStatus, vo, st);
  /* The mirror's flips are on the port now; the game's latest was the blank one kept off it, so none of its
   * own is pending. Squadrons (eboot 0x2e21aed) submits that blank as it leaves the headset, then waits on its
   * flip queue until gcQueueNum and flipPendingNum are both 0: with the mirror's queued flips counted it woke on
   * the blank's event, saw them pending and waited again for an event that never came (reports 163, 209, 210,
   * 274: Job1 in WaitEqueue [flip] from eboot.bin+0x2e21b36, then its Heartbeat watchdog). */
  if (rc == 0 && st && vo == g_main_port && g_vr.last_flip_dropped) {
    st[3] = (u64)g_vr.owed_flip_arg;
    st[6] = 0;                         /* gcQueueNum, flipPendingNum */
    st[7] = (st[7] & ~0xffffffffull) | 0xffffffffull; /* currentBuffer: -1, the blank */
  }
  return rc;
}

/* SceVideoOutVblankStatus: count, processTime, tsc, flags */
s32 h_sceVideoOutGetVblankStatus(s32 vo, u64 *st) {
  s32 rc = CALL_ORIG(s32(*)(s32, u64 *), sceVideoOutGetVblankStatus, vo, st);
  if (rc == 0 && st && g_vr.vbl_eq && vo == g_vr.main_vo && g_vr.vr_active) {
    g_vbl_status_reads++;
    st[0] = g_vr.vbl_count;
    st[1] = g_vr.vbl_time;
    st[2] = g_vr.vbl_tsc;
  }
  return rc;
}

#define BUS_MAIN 0
#define BUS_SOCIAL 5
static struct {
  s32 port;
  u32 attr[10];
  void *buf[16];
  volatile s32 last_index;
  volatile u64 last_flip_us;
} g_social = {.port = -1, .last_index = -1};
static int social_port(s32 vo) { return g_social.port >= 0 && vo == g_social.port; }

s32 h_sceVideoOutOpen(s32 user, s32 bus, s32 index, const void *param) {
  s32 rc = CALL_ORIG(s32(*)(s32, s32, s32, const void *), sceVideoOutOpen, user, bus, index, param);
  LOG("videoout: Open(user %d, bus %d, index %d, %p) -> 0x%x", user, bus, index, param, rc);
  if (bus == BUS_MAIN && rc > 0)
    g_main_port = rc; /* the latest: a game may open and close it more than once (Squadrons) */
  if (bus == BUS_SOCIAL && rc > 0)
    g_social.port = rc;
  return rc;
}

s32 hooks_register_buffers(s32 port, s32 start, void *const *addrs, s32 n, const void *attr) {
  return CALL_ORIG(s32(*)(s32, s32, void *const *, s32, const void *), sceVideoOutRegisterBuffers,
                   port, start, addrs, n, attr);
}

s32 h_sceVideoOutRegisterBuffers(s32 h, s32 start, void *const *addrs, s32 n, const u32 *attr) {
  s32 rc = CALL_ORIG(s32(*)(s32, s32, void *const *, s32, const u32 *), sceVideoOutRegisterBuffers,
                     h, start, addrs, n, attr);
  LOG("videoout: RegisterBuffers(0x%x, start %d, n %d, %p) -> 0x%x", h, start, n,
      n > 0 ? addrs[0] : 0, rc);
  if (attr)
    LOG("  attr %08x %08x %08x %08x %08x %08x %08x %08x", attr[0], attr[1], attr[2], attr[3],
        attr[4], attr[5], attr[6], attr[7]);
  if (rc >= 0 && h == g_main_port) {
    for (s32 i = 0; i < n && i < 8; i++)
      if (start + i >= 0 && start + i < 16)
        g_vr.vo_buffers[start + i] = addrs[i];
    if (start + n - 1 > g_vr.main_last_index)
      g_vr.main_last_index = start + n - 1;
    mirror_note_port(h, attr);
  }
  if (rc >= 0 && h == g_social.port && attr) {
    memcpy(g_social.attr, attr, sizeof g_social.attr);
    for (s32 i = 0; i < n; i++)
      if (start + i >= 0 && start + i < 16)
        g_social.buf[start + i] = addrs[i];
  }
  return rc;
}

/* the social screen's latest picture (TV-only, from a game in separate mode): 0 = none recent */
int social_frame(void **addr, const u32 **attr) {
  s32 i = g_social.last_index;
  if (i < 0 || i >= 16 || !g_social.buf[i] || now_us() - g_social.last_flip_us > 300000)
    return 0;
  *addr = g_social.buf[i];
  *attr = g_social.attr;
  return 1;
}

s32 h_sceVideoOutSubmitFlip(s32 vo, s32 index, u32 mode, s64 arg) {
  if (vo == g_social.port && g_social.port >= 0) {
    g_social.last_index = index;
    g_social.last_flip_us = now_us();
  }
  /* A game in separate mode flips its own TV picture on its main port (Squadrons): the mirror then
   * stays off the TV. Its blank flips there would blank the mirror's picture, so they are dropped
   * while the mirror runs. */
  if (vo == g_main_port && index >= 0)
    g_vr.game_tv_flip_us = now_us();
  /* A flip the game submits is a flip it may wait for: Squadrons blanks its TV port as it leaves
   * the headset (Finalize) and waits for that flip's event before anything else, so a flip that
   * never happens stopped it there (reports 33, 35, 36, 45, 48, 56, 68: Job1 in WaitEqueue [flip]
   * from the Finalize on, then its Heartbeat watchdog). The event is owed as the flip would have
   * raised it. Only while the game is in VR: out of it the blank goes to the port (mirror_holds_main_port). */
  if (vo == g_main_port && index < 0 && mirror_holds_main_port()) {
    g_vr.owed_flip_arg = arg;
    g_vr.last_flip_dropped = 1;
    __atomic_store_n(&g_vr.owed_flip, 1, __ATOMIC_RELEASE);
    __atomic_fetch_add(&g_flips_raised, 1, __ATOMIC_RELAXED);
    s32 t = g_vr.flip_eq ? sceKernelTriggerUserEvent(g_vr.flip_eq, FLIP_USER_ID, 0) : -1;
    static u32 n;
    LOG_FIRST(n, 8, "videoout: game flip(port 0x%x, blank, mode %u, arg %ld) kept off the TV while "
              "the mirror runs; its flip event raised (0x%x)", vo, mode, (long)arg, t);
    return 0;
  }
  u64 since_mirror = now_us() - g_vr.mirror_flip_us;
  int left_vr = vo == g_main_port && index < 0 && since_mirror < 300000; /* VR just ended: the mirror let go */
  if (vo == g_main_port)
    g_vr.last_flip_dropped = 0;
  s32 rc = CALL_ORIG(s32(*)(s32, s32, u32, s64), sceVideoOutSubmitFlip, vo, index, mode, arg);
  if (left_vr) {
    static u32 ln;
    LOG_FIRST(ln, 8, "videoout: game flip(port 0x%x, blank, mode %u, arg %ld) out of VR: to the port, the mirror's "
              "last flip %lu ms before -> 0x%x", vo, mode, (long)arg, (unsigned long)(since_mirror / 1000), rc);
  }
  if (vo == g_main_port && g_vr.refresh_code)
    hmd_distortion_flipped(arg);
  static u32 n;
  LOG_FIRST(n, 12, "videoout: game flip(port 0x%x, buffer %d, mode %u, arg %ld) -> 0x%x", vo, index,
            mode, arg, rc);
  return rc;
}

s32 h_sceVideoOutSetBufferAttribute(u32 *attr, u32 fmt, u32 tiling, u32 aspect, u32 w, u32 h,
                                    u32 pitch) {
  LOG("videoout: SetBufferAttribute(fmt 0x%x, tiling %u, aspect %u, %ux%u pitch %u)", fmt, tiling,
      aspect, w, h, pitch);
  return CALL_ORIG(s32(*)(u32 *, u32, u32, u32, u32, u32, u32), sceVideoOutSetBufferAttribute, attr,
                   fmt, tiling, aspect, w, h, pitch);
}

/* A PS4 with a PS VR says both of its rates here: 0x20 = 119.88 Hz, 0x40 = 89.91 Hz. With 0x20 alone a game that
 * picks 90 Hz finds no mode for it: Blood & Truth 1.11 and 1.12 take 90 Hz on a PS5 (sceKernelIsProspero, eboot
 * 0x17cfe46), look for 0x40 (0x13b9d50), and without it ask for "any" refresh at the PS VR size, which the system
 * turns away (0x80290016, reports 90 and 596): the game then stays a flat picture on the TV. */
#define VO_CAP_VR_120HZ 0x20
#define VO_CAP_VR_90HZ 0x40
s32 h_sceVideoOutGetDeviceCapabilityInfo_(s32 h, u64 *info) {
  s32 rc = CALL_ORIG(s32(*)(s32, u64 *), sceVideoOutGetDeviceCapabilityInfo_, h, info);
  static u32 n;
  if (info) {
    LOG_FIRST(n, 4, "videoout: GetDeviceCapabilityInfo(0x%x) -> 0x%x cap 0x%lx, adding VR 120 and 90 Hz", h, rc,
              info[0]);
    info[0] |= VO_CAP_VR_120HZ | VO_CAP_VR_90HZ;
  }
  return 0;
}

/* The game asks for a PS VR output mode (119.88 Hz, refresh code 0x0d, or 89.91 Hz, 0x23) on its
 * main port. Passed through, the system sees a PS VR mode with no PS VR attached and suspends the
 * game, so it is only pretended; the headset runs at that rate instead (vr2.c). */
static int is_vr_refresh(u8 code) { return code == 0x0d || code == 0x23; }

s32 h_sceVideoOutConfigureOutputMode_(s32 h, u32 a1, const void *mode, const void *opt) {
  const u8 *m = mode;
  if (m && is_vr_refresh(m[8])) {
    LOG("videoout: ConfigureOutputMode(0x%x, %u) %s VR mode: pretended", h, a1,
        m[8] == 0x23 ? "89.91 Hz" : "119.88 Hz");
    g_vr.vr_mode_vo = h;
    g_vr.refresh_code = m[8];
    vbl_follow_vr(h, 1);
    return 0;
  }
  /* An HDR output mode (colorimetry byte 6, 0xff = any) on the TV makes the switch to VR mode
   * fail (Squadrons: 0x80290019, output mode unavailable): the TV stays SDR, as on PS VR. */
  if (m && m[6] != 0xff && m[6] != 0) {
    LOG("videoout: ConfigureOutputMode(0x%x, %u) colorimetry 0x%x (HDR): kept SDR for VR", h, a1,
        m[6]);
    /* Leaving VR mode for its HDR TV mode is back to 2D all the same. GT Sport (427) does that after its VR session
     * (hmd Close, then this): its vblank event stayed on the 119.88 Hz VR refresh and its 2D game, paced on 60 Hz
     * vblanks, ran at twice its speed (11083 vblank events handed in the 92 s out of VR). */
    if (h == g_vr.vr_mode_vo && !is_vr_refresh(m[8])) {
      g_vr.vr_mode_vo = 0;
      vbl_follow_vr(h, 0);
      LOG("videoout: port 0x%x back to 2D (its vblank event the TV's again)", h);
    }
    return 0;
  }
  s32 rc = CALL_ORIG(s32(*)(s32, u32, const void *, const void *), sceVideoOutConfigureOutputMode_,
                     h, a1, mode, opt);
  if (m) {
    LOG("videoout: ConfigureOutputMode(0x%x, %u) mode %02x %02x %02x %02x %02x %02x %02x %02x "
        "%02x %02x %02x %02x size %02x%02x%02x%02x -> 0x%x",
        h, a1, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[19], m[18], m[17], m[16], rc);
    if (h == g_vr.vr_mode_vo && !is_vr_refresh(m[8])) {
      g_vr.vr_mode_vo = 0; /* back to 2D */
      vbl_follow_vr(h, 0);
    }
  }
  return rc;
}

s32 h_sceVideoOutModeSetAny_(void *mode, u32 size) {
  s32 rc = CALL_ORIG(s32(*)(void *, u32), sceVideoOutModeSetAny_, mode, size);
  LOG("videoout: ModeSetAny(%p, %u) -> 0x%x", mode, size, rc);
  return rc;
}

/* In VR mode the main port is what PS VR's processor unit takes: 1920x1080 at the VR rate, whatever the TV is.
 * The TV's own size went through before: Space Junkies (report 177) asks after setting VR mode, doubles its
 * output size when the height is over 1080 (eboot 0x602625: cmp $0x439; shl), so on a 4K TV its GPU set-up got
 * 3840x2160, failed with 0x8eee00ff and it stopped on its own assert (a write to 0). Squadrons and Battlefront
 * ask at the same point (their reports: 3840x2160 refresh 0xd). SceVideoOutResolutionStatus: full width and
 * height, pane width and height, then the refresh rate (u64). */
s32 h_sceVideoOutGetResolutionStatus(s32 h, u32 *st) {
  s32 rc = CALL_ORIG(s32(*)(s32, u32 *), sceVideoOutGetResolutionStatus, h, st);
  static u32 n;
  if (st && rc == 0 && h == g_vr.vr_mode_vo && g_vr.vr_mode_vo) {
    st[0] = st[2] = 1920, st[1] = st[3] = 1080;
    *(u64 *)(st + 4) = g_vr.refresh_code; /* refreshRate: what the VR mode would give */
  }
  if (st)
    LOG_FIRST(n, 6, "videoout: GetResolutionStatus(0x%x) -> 0x%x %ux%u refresh 0x%x", h, rc, st[0],
              st[1], st[4]);
  return rc;
}

/* ---------------------------------------------------------------- compute queues */
/* A PS4 game maps its own GPU compute queues (pipe 0-6, queue 0-7) and on PS VR left free the one
 * it named for the reprojection (sceHmdReprojectionInitialize's pipe and queue). PS VR2 needs fixed
 * ones: Hmd2 submits on pipe 1 queue 0 (Agc queue 0x28 = 0x20 + 8 * pipe + queue) and TGOVR's
 * decoder queues sit on pipe 2 queues 0 and 1 (video.c). A game queue mapped on one of those holds
 * it, and every Hmd2 submission there is refused: DOOM VFR, kernel status 0x5c (0x8a6d0103), a
 * black headset. Such a queue is mapped on a free one instead; the game only sees the handle. */
#define CQ_PIPES 7
#define CQ_QUEUES 8
/* the vqid each game queue got (0 none), so its unmap frees the place (cq_unmapped) */
static s32 g_cq_vqid[CQ_PIPES][CQ_QUEUES];
static void cq_unmapped(u32 vqid);
/* set at VR start when the hand memory goes back to the game (vr2.c): VrHand never runs, its queue is free */
volatile int g_cq_hands_off;
static u8 g_cq_used[CQ_PIPES][CQ_QUEUES]; /* mapped by the game, where it asked or where it was moved */

/* PS VR2's hardware queues: Hmd2's (pipe 1 queue 0), Videodec2's (pipe 2 queues 0-1) and, with hand
 * tracking on, VrHand's (pipe 5 queue 0, hand.c HAND_PIPE/HAND_QUEUE). Moss maps its own compute
 * queue on pipe 5 queue 0, so every VrHand submit came back 0x8a6d0103 and the orb never followed
 * the hands (report 205: `gnm: MapComputeQueue(pipe 5, queue 0, ...)`, then `hand: submit on queue
 * 0x48 -> 0x8a6d0103`). The game gets another queue of the same pipe instead (cq_map). */
static int cq_psvr2(u32 p, u32 q) {
  return (p == 1 && q == 0) || (p == 2 && q < 2) || (p == 5 && q == 0 && tgovr_hdr.hands && !g_cq_hands_off);
}

/* Once PS VR2's libraries are in the game the kernel refuses every new gen1 compute queue
 * (0x80d170ff on all pipes; queues mapped before keep working). Videodec2 has its own fix (video.c);
 * a game that maps a queue of its own late was left with one that runs nothing: Dreams maps its
 * camera tracker's queue when the Moves come into use, and its camera thread then waited for ever
 * on GPU work that went nowhere (11-07, `0x80d170ff` then 909 timed-out waits every 10 s). So two
 * queues are mapped before the libraries load (vr2.c), on rings of our own, and lent to a game whose
 * map is refused: at each DingDong the commands it added to its ring are copied onto ours, and its
 * read pointer moves up to what was copied, so its ring always looks drained. */
#define CQ_SPARES CQ_PIPES /* one per pipe: a lent queue raises its pipe's events (see cq_lend) */
#define CQ_SPARE_DW 16384
static struct {
  s32 vqid;
  u32 pipe, queue;
  u32 *ring;
  volatile u32 *rptr; /* ours, written by the GPU */
  u32 wp;
  volatile u32 lent;
  u32 *g_ring, g_dw, g_wp; /* the game's */
  volatile u32 *g_rptr;
  u64 copied, dings;
} g_cqs[CQ_SPARES];

void cq_spares_make(void) {
  static volatile u32 made;
  if (__atomic_exchange_n(&made, 1, __ATOMIC_ACQ_REL))
    return;
  /* A game that doesn't import MapComputeQueue maps no queue later and needs no spare; mapping one
   * through its original would call address 0 (the original is the game's import slot's). */
  if (!orig_sceGnmMapComputeQueue) {
    LOG("gnm: the game maps no compute queues: no spares");
    return;
  }
  for (int k = 0; k < CQ_SPARES; k++) {
    u32 p = (u32)k, q = 0;
    int found = 0;
    for (int i = CQ_QUEUES - 1; i >= 0 && !found; i--) {
      q = (u32)i;
      found = !cq_psvr2(p, q) && !g_cq_used[p][q];
    }
    u8 *m = found ? vr2_dalloc(CQ_SPARE_DW * 4 + 0x10000, 0x10000) : 0;
    if (!m) {
      LOG("gnm: spare compute queue %d: %s", k, found ? "no memory" : "no free queue");
      if (found)
        return;
      continue;
    }
    u32 *ring = (u32 *)m;
    volatile u32 *rptr = (volatile u32 *)(m + CQ_SPARE_DW * 4);
    *rptr = 0;
    s32 rc = CALL_ORIG(s32(*)(u32, u32, void *, u32, void *), sceGnmMapComputeQueue, p, q, ring,
                       CQ_SPARE_DW, (void *)rptr);
    LOG("gnm: spare compute queue %d on pipe %u queue %u (%u dwords) -> 0x%x", k, p, q, CQ_SPARE_DW,
        rc);
    g_cq_used[p][q] = 1;
    if (rc < 0)
      continue;
    g_cqs[k].vqid = rc, g_cqs[k].pipe = p, g_cqs[k].queue = q;
    g_cqs[k].ring = ring, g_cqs[k].rptr = rptr, g_cqs[k].wp = 0;
  }
}

/* A spare on the pipe the game asked for first: a compute queue's end-of-work interrupt is its pipe's
 * (sceGnmAddEqEvent compute 0-6), and Dreams waits for its pipe's event after each job. Lent the
 * spare on pipe 6 for its pipe-5 camera tracker, the event it waited for never came and its main
 * thread waited in 10 ms rounds for ever (console 11-16: queue 909 timeouts / 10 s, Main in
 * WaitEqueue, 0 frames). Any free spare after that. */
static int cq_lend(u32 pipe, void *ring, u32 dw, void *rptr, int any) {
  if (!ring || !dw)
    return -1;
  for (int pass = 0; pass < (any ? 2 : 1); pass++)
  for (int k = 0; k < CQ_SPARES; k++)
    if (g_cqs[k].vqid > 0 && (pass || g_cqs[k].pipe == pipe) &&
        !__atomic_exchange_n(&g_cqs[k].lent, 1, __ATOMIC_ACQ_REL)) {
      g_cqs[k].g_ring = ring, g_cqs[k].g_dw = dw, g_cqs[k].g_wp = 0;
      g_cqs[k].g_rptr = rptr;
      if (rptr)
        *(volatile u32 *)rptr = 0;
      return k;
    }
  return -1;
}

static int cq_lent(u32 vqid) {
  for (int k = 0; k < CQ_SPARES; k++)
    if (g_cqs[k].lent && (u32)g_cqs[k].vqid == vqid)
      return k;
  return -1;
}

/* the game's ring from where we were up to `next` onto ours; 1 when there was something */
static int cq_forward(int k, u32 next) {
  u32 gdw = g_cqs[k].g_dw, n = (next % gdw + gdw - g_cqs[k].g_wp) % gdw;
  if (!n)
    return 0;
  if (n >= CQ_SPARE_DW) {
    static u32 nbig;
    LOG_FIRST(nbig, 4, "gnm: lent queue %d: %u dwords at once, more than its ring", k, n);
    n = CQ_SPARE_DW - 1;
  }
  for (u32 i = 0;; i++) {
    u32 rp = *g_cqs[k].rptr % CQ_SPARE_DW;
    if ((rp + CQ_SPARE_DW - g_cqs[k].wp - 1) % CQ_SPARE_DW >= n)
      break;
    if (i == 20000) {
      LOG("gnm: lent queue %d: the GPU took nothing for 1 s (read %u, write %u)", k, rp, g_cqs[k].wp);
      break;
    }
    sceKernelUsleep(50);
  }
  for (u32 i = 0; i < n; i++)
    g_cqs[k].ring[(g_cqs[k].wp + i) % CQ_SPARE_DW] = g_cqs[k].g_ring[(g_cqs[k].g_wp + i) % gdw];
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  g_cqs[k].wp = (g_cqs[k].wp + n) % CQ_SPARE_DW;
  g_cqs[k].g_wp = (g_cqs[k].g_wp + n) % gdw;
  if (g_cqs[k].g_rptr)
    *g_cqs[k].g_rptr = g_cqs[k].g_wp;
  g_cqs[k].copied += n;
  if (g_cqs[k].dings++ % 3600 == 0)
    LOG("gnm: lent queue %d: %lu submissions, %lu dwords copied", k, g_cqs[k].dings, g_cqs[k].copied);
  return 1;
}

s32 h_sceGnmDingDong(u32 vqid, u32 next) {
  int k = cq_lent(vqid);
  if (k < 0)
    return CALL_ORIG(s32(*)(u32, u32), sceGnmDingDong, vqid, next);
  if (!cq_forward(k, next))
    return 0;
  return CALL_ORIG(s32(*)(u32, u32), sceGnmDingDong, (u32)g_cqs[k].vqid, g_cqs[k].wp);
}

s32 h_sceGnmDingDongForWorkload(u32 vqid, u32 next, u64 workload) {
  int k = cq_lent(vqid);
  if (k < 0)
    return CALL_ORIG(s32(*)(u32, u32, u64), sceGnmDingDongForWorkload, vqid, next, workload);
  if (!cq_forward(k, next))
    return 0;
  return CALL_ORIG(s32(*)(u32, u32, u64), sceGnmDingDongForWorkload, (u32)g_cqs[k].vqid,
                   g_cqs[k].wp, workload);
}

s32 h_sceGnmUnmapComputeQueue(u32 vqid) {
  int k = cq_lent(vqid);
  if (k < 0) {
    s32 rc = CALL_ORIG(s32(*)(u32), sceGnmUnmapComputeQueue, vqid);
    if (rc >= 0)
      cq_unmapped(vqid);
    return rc;
  }
  LOG("gnm: the game gave back lent queue %d (vqid 0x%x)", k, vqid);
  __atomic_store_n(&g_cqs[k].lent, 0, __ATOMIC_RELEASE); /* ours stays mapped for the next one */
  return 0;
}

static s32 cq_map_at(u32 p, u32 q, void *ring, u32 dw, void *rptr, u32 prio, int with_prio) {
  return with_prio ? CALL_ORIG(s32(*)(u32, u32, void *, u32, void *, u32), sceGnmMapComputeQueueWithPriority, p, q,
                               ring, dw, rptr, prio)
                   : CALL_ORIG(s32(*)(u32, u32, void *, u32, void *), sceGnmMapComputeQueue, p, q, ring, dw, rptr);
}

/* A game's compute queue raises its own pipe's end-of-work event (sceGnmAddEqEvent compute 0-6), which the
 * game waits on after each job, so a queue never leaves its pipe while the pipe has room: the request
 * itself, else a free queue of the same pipe, else the spare of that pipe (cq_lend). Dreams 480 waited for
 * ever on its third camera tracker (`MapComputeQueueWithPriority(pipe 5, ...): PS VR2 needs that queue,
 * mapped on pipe 3 queue 1`, then `910 waits ... 910 timeouts`): the old order tried every other pipe
 * before the pipe-5 spare that had just been given back. Only when the pipe has nothing left does a queue
 * go to another pipe, and the log says its events won't come. */
static s32 cq_map(const char *what, u32 pipe, u32 queue, void *ring, u32 dw, void *rptr, u32 prio,
                  int with_prio) {
  s32 rc = -1;
  u32 p = pipe, q = queue;
  int on_pipe = pipe < CQ_PIPES && queue < CQ_QUEUES;
  if (!on_pipe || (!cq_psvr2(pipe, queue) && !g_cq_used[pipe][queue]))
    rc = cq_map_at(pipe, queue, ring, dw, rptr, prio, with_prio);
  for (int i = CQ_QUEUES - 1; rc < 0 && on_pipe && i >= 0; i--) {
    q = (u32)i;
    if (q == queue || cq_psvr2(p, q) || g_cq_used[p][q])
      continue;
    rc = cq_map_at(p, q, ring, dw, rptr, prio, with_prio);
  }
  if (rc < 0 && on_pipe) {
    int k = cq_lend(pipe, ring, dw, rptr, 0);
    if (k >= 0) {
      LOG("gnm: %s(pipe %u, queue %u, %u dwords): its pipe has no free queue: lent spare %d (pipe %u queue %u, "
          "vqid 0x%x)", what, pipe, queue, dw, k, g_cqs[k].pipe, g_cqs[k].queue, g_cqs[k].vqid);
      return g_cqs[k].vqid;
    }
  }
  for (int i = CQ_PIPES * CQ_QUEUES - 1; rc < 0 && i >= 0; i--) {
    p = (u32)i / CQ_QUEUES, q = (u32)i % CQ_QUEUES;
    if (p == pipe || cq_psvr2(p, q) || g_cq_used[p][q])
      continue;
    rc = cq_map_at(p, q, ring, dw, rptr, prio, with_prio);
    if (rc >= 0)
      LOG("gnm: %s(pipe %u, queue %u): nothing left on pipe %u, mapped on pipe %u: the game's pipe-%u events "
          "won't come from it", what, pipe, queue, pipe, p, pipe);
  }
  if (rc >= 0 && p < CQ_PIPES && q < CQ_QUEUES) {
    g_cq_used[p][q] = 1;
    g_cq_vqid[p][q] = rc;
  }
  if (rc < 0) {
    int k = cq_lend(pipe, ring, dw, rptr, 1);
    if (k >= 0) {
      LOG("gnm: %s(pipe %u, queue %u, %u dwords) -> 0x%x, refused (PS VR2's libraries are in): "
          "lent spare %d (pipe %u queue %u, vqid 0x%x)", what, pipe, queue, dw, rc, k, g_cqs[k].pipe,
          g_cqs[k].queue, g_cqs[k].vqid);
      return g_cqs[k].vqid;
    }
  }
  if (p == pipe && q == queue)
    LOG("gnm: %s(pipe %u, queue %u, %u dwords) -> 0x%x", what, pipe, queue, dw, rc);
  else
    LOG("gnm: %s(pipe %u, queue %u, %u dwords): PS VR2 needs that queue, mapped on pipe %u queue %u "
        "-> 0x%x", what, pipe, queue, dw, p, q, rc);
  return rc;
}

/* The game unmapped one of its own queues: its place is free for the next map (Dreams maps and unmaps its
 * camera tracker's queue each time the Moves come into use). */
static void cq_unmapped(u32 vqid) {
  for (u32 p = 0; p < CQ_PIPES; p++)
    for (u32 q = 0; q < CQ_QUEUES; q++)
      if (g_cq_vqid[p][q] == (s32)vqid && g_cq_used[p][q]) {
        g_cq_used[p][q] = 0, g_cq_vqid[p][q] = 0;
        return;
      }
}

/* The GPU events a game waits on (compute pipes 0-6 end of work, graphics end of pipe): logged, so a
 * game that waits for one that never comes shows which. */
s32 h_sceGnmAddEqEvent(void *eq, u64 id, void *udata) {
  s32 rc = CALL_ORIG(s32(*)(void *, u64, void *), sceGnmAddEqEvent, eq, id, udata);
  static u32 n;
  LOG_FIRST(n, 16, "gnm: AddEqEvent(eq %p, event 0x%lx, udata %p) -> 0x%x", eq, (unsigned long)id, udata, rc);
  return rc;
}

s32 h_sceGnmMapComputeQueue(u32 pipe, u32 queue, void *ring, u32 dw, void *rptr) {
  return cq_map("MapComputeQueue", pipe, queue, ring, dw, rptr, 0, 0);
}

s32 h_sceGnmMapComputeQueueWithPriority(u32 pipe, u32 queue, void *ring, u32 dw, void *rptr,
                                        u32 prio) {
  return cq_map("MapComputeQueueWithPriority", pipe, queue, ring, dw, rptr, prio, 1);
}

/* ---------------------------------------------------------------- sysmodule */
/* Modules this game has in now, as far as its own Load/Unload calls say. */
static u8 g_mod_in[0x10000 / 8];

/* IsLoaded's answer for the hooks below. A game that loads modules but never asks IsLoaded has no
 * original to call (orig_ stays 0: WipEout jumped to address 0 at its first LoadModule, 11-08): then
 * our own table answers, in for a module we saw loaded and not unloaded. */
static s32 sysmodule_is_loaded(u16 id) {
  if (orig_sceSysmoduleIsLoaded)
    return CALL_ORIG(s32(*)(u16), sceSysmoduleIsLoaded, id);
  return (g_mod_in[id >> 3] & (1u << (id & 7))) ? 0 : (s32)0x805a1001;
}

s32 h_sceSysmoduleLoadModule(u16 id) {
  /* Some games load the same module again and again (Rush of Blood, 0x1e, all the time): while it
   * is in, a repeat binds nothing new, and waiting for a re-patch each time stalled the game. But a
   * module the game unloaded comes back with fresh bindings: Unity unloads the setup dialog (0xeb)
   * after it and libSceHmd/VrTracker (0xd4, 0xed) when its VR device goes, and their next load
   * bound the game to the console's own PS4 libraries (SUPERHOT 1.08, Job Simulator, VR Karts: the
   * real setup dialog said the headset wasn't connected). So: re-patch unless it was in already. */
  s32 before = sysmodule_is_loaded(id);
  s32 rc = CALL_ORIG(s32(*)(u16), sceSysmoduleLoadModule, id);
  int was_in = before == 0 && (g_mod_in[id >> 3] & (1u << (id & 7)));
  if (rc == 0)
    g_mod_in[id >> 3] |= (u8)(1u << (id & 7));
  if (rc == 0 && was_in)
    return rc;
  LOG("sysmodule: LoadModule(0x%x) -> 0x%x%s", id, rc, before == 0 ? "" : " (loaded now)");
  /* Loading a module binds the game's imports from it, over our hooks: have the injector re-point
   * them before the game can call the real functions. */
  __atomic_store_n(&g_shared.repatch, 1, __ATOMIC_RELEASE);
  for (int i = 0; i < 400 && __atomic_load_n(&g_shared.repatch, __ATOMIC_ACQUIRE); i++)
    sceKernelUsleep(5000);
  LOG("sysmodule: re-patch %s", g_shared.repatch ? "timed out" : "done");
  return rc;
}

s32 h_sceSysmoduleUnloadModule(u16 id) {
  s32 rc = CALL_ORIG(s32(*)(u16), sceSysmoduleUnloadModule, id);
  /* without IsLoaded to ask, an unload that worked counts as gone */
  s32 still = orig_sceSysmoduleIsLoaded ? CALL_ORIG(s32(*)(u16), sceSysmoduleIsLoaded, id) : rc == 0 ? 1 : 0;
  if (still != 0) /* really gone (a module loaded twice stays until its last unload) */
    g_mod_in[id >> 3] &= (u8)~(1u << (id & 7));
  static u32 n;
  LOG_FIRST(n, 40, "sysmodule: UnloadModule(0x%x) -> 0x%x, %s", id, rc, still ? "gone" : "still in");
  return rc;
}

s32 h_sceSysmoduleIsLoaded(u16 id) {
  s32 rc = CALL_ORIG(s32(*)(u16), sceSysmoduleIsLoaded, id);
  /* every change of answer per module, not only the first 20 calls (a game polling one module
   * hid the rest: SUPERHOT's 10 polls of 0xeb were the last lines) */
  static struct { u16 id; s32 rc; } seen[32];
  static u32 n;
  for (u32 i = 0; i < 32; i++) {
    if (i == n || seen[i].id == id) {
      if (i < n && seen[i].rc == rc)
        return rc;
      if (i == n)
        n++;
      seen[i].id = id, seen[i].rc = rc;
      LOG("sysmodule: IsLoaded(0x%x) -> 0x%x", id, rc);
      return rc;
    }
  }
  return rc;
}

/* A game PRX loaded later (an engine plugin) gets its imports hooked like the eboot's. */
s32 h_sceKernelLoadStartModule(const char *path, u64 argc, const void *argv, u32 flags,
                               void *opt, s32 *res) {
  s32 h = CALL_ORIG(s32(*)(const char *, u64, const void *, u32, void *, s32 *),
                    sceKernelLoadStartModule, path, argc, argv, flags, opt, res);
  LOG("kernel: LoadStartModule(%s) -> 0x%x", path ? path : "?", h);
  if (h >= 0) {
    __atomic_store_n(&g_shared.repatch, 2, __ATOMIC_RELEASE); /* 2: rescan the modules too */
    for (int i = 0; i < 400 && __atomic_load_n(&g_shared.repatch, __ATOMIC_ACQUIRE); i++)
      sceKernelUsleep(5000);
  }
  return h;
}

/* A memory question that fails, said with what was asked: Brain Beats (report 414) printed
 * "sceKernelVirtualQuery failed, 0x8002000d" eight times as its Mono heap grew, then died reading 0x30 on its main
 * thread through mono-ps4.prx; Racket Fury (145) printed it once before the same kind of read. Every such failure
 * in the reports came after the PS VR2 libraries were loaded into the game, and none said which address. Passed
 * on unchanged. */
s32 h_sceKernelVirtualQuery(const void *addr, s32 flags, void *info, u64 size) {
  s32 rc = CALL_ORIG(s32(*)(const void *, s32, void *, u64), sceKernelVirtualQuery, addr, flags, info, size);
  static u32 n;
  if (rc != 0)
    LOG_FIRST(n, 16, "kernel: VirtualQuery(%p, flags %d) -> 0x%x", addr, flags, rc);
  return rc;
}

/* A game that starts another of its own programs (a hub launching each part) ends this process: PS VR
 * Worlds' runs (reports 108, 116) ended 3 s into VR with no exit, abort or crash line. Said here, with
 * the program and its first argument. */
s32 h_sceSystemServiceLoadExec(const char *path, char *const argv[]) {
  LOG("system: LoadExec(%s, %s) -> this process ends, the game goes on in that program", path ? path : "?",
      argv && argv[0] ? argv[0] : "-");
  return CALL_ORIG(s32(*)(const char *, char *const *), sceSystemServiceLoadExec, path, argv);
}

/* Add-ons the game looks for: DiRT Rally's VR mode was an add-on on PS4, and its runs (reports 84,
 * 85) ended at "enter VR" with no PS VR call and no crash line. Passed through, said once each. */
s32 h_sceAppContentGetAddcontInfoList(u32 label, void *list, u32 count, u32 *hits) {
  s32 rc = CALL_ORIG(s32(*)(u32, void *, u32, u32 *), sceAppContentGetAddcontInfoList, label, list, count, hits);
  static u32 n;
  LOG_FIRST(n, 6, "appcontent: add-ons asked (room for %u) -> 0x%x, %u found", count, rc, hits ? *hits : 0);
  if (rc == 0 && list && hits)
    for (u32 i = 0; i < *hits && i < count && i < 8 && n <= 6; i++) {
      const char *e = (const char *)list + (u64)i * 0x18; /* SceAppContentAddcontInfo: label[17], status */
      LOG("appcontent:   %.16s status %u", e, *(const u32 *)(e + 0x14));
    }
  return rc;
}

s32 h_sceAppContentAddcontMount(u32 label, const void *entitlement, void *mount) {
  s32 rc = CALL_ORIG(s32(*)(u32, const void *, void *), sceAppContentAddcontMount, label, entitlement, mount);
  static u32 n;
  LOG_FIRST(n, 8, "appcontent: mount add-on %.16s -> 0x%x%s%.16s", entitlement ? (const char *)entitlement : "?", rc,
            rc == 0 && mount ? " at " : "", rc == 0 && mount ? (const char *)mount : "");
  return rc;
}

/* ---------------------------------------------------------------- pad */
/* The tracked DualShock 4: the first controller the game reads. Its samples feed the controller's
 * orientation and the view gestures (vr.c). */
static s32 g_player = -1;
int player_pad_handle(s32 h) { return h >= 0 && h == g_player; }

/* What the game gets from each pad it reads (the Aim included): its first read, errors, and the
 * first button changes with the connected flag and count, so "no input" can be told apart from
 * input the game ignores. */
static void pad_trace(s32 handle, const char *what, s32 rc, const u8 *d) {
  static struct {
    s32 h;
    u32 reads, buttons, changes;
  } t[4];
  static u32 errors;
  int k = -1;
  for (int i = 0; i < 4 && k < 0; i++)
    if (t[i].h == handle || !t[i].reads)
      k = i;
  if (rc < 0) {
    if (errors++ < 8)
      LOG("pad: %s(0x%x) -> 0x%x", what, handle, rc);
    return;
  }
  if (k < 0 || !d)
    return;
  u32 b = *(const u32 *)d;
  if (!t[k].reads++) {
    t[k].h = handle;
    LOG("pad: %s(0x%x) first read: buttons 0x%x connected %u count %u%s", what, handle, b, d[0x4c],
        d[0x68], aim_handle(handle) ? " (the Aim)" : handle == g_player ? " (tracked pad)" : "");
  } else if (b != t[k].buttons && t[k].changes++ < 40) {
    /* with the sticks: VR Karts (report 114) saw its left stick press the face buttons, and the log
     * couldn't say whether the presses came with stick movement */
    LOG("pad: 0x%x buttons 0x%x connected %u count %u sticks %u,%u %u,%u", handle, b, d[0x4c], d[0x68], d[4], d[5],
        d[6], d[7]);
  }
  t[k].buttons = b;
}

/* one sample of the player's controller: the settings menu in the headset sees it first (menu.c), then the player's button
 * map (buttons.c), then the turning stick (comfort.c) */
static void player_pad(u8 *d) {
  buttons_held_first(d);
  menu_pad(d);
  buttons_pad(d);
  comfort_pad(d);
}

s32 h_scePadRead(s32 handle, u8 *data, s32 num) {
  s32 got;
  if (aim_read(handle, data, num, &got, 0)) {
    pad_trace(handle, "Read", got, got > 0 ? data + (u64)(got - 1) * 0x78 : 0);
    return got;
  }
  s32 n = CALL_ORIG(s32(*)(s32, u8 *, s32), scePadRead, handle, data, num);
  if (g_player < 0 && n > 0)
    g_player = handle;
  if (data && handle == g_player && n > 0)
    feel_pad(handle, data + (u64)(n - 1) * 0x78); /* how far its triggers are pulled, and their effects (feel.c) */
  for (s32 i = 0; data && handle == g_player && i < n; i++)
    player_pad(data + (u64)i * 0x78);
  if (handle == g_player)
    n = astro_pad_read(handle, data, num, n); /* Astro Bot 1.00's extras: its triggers (astro_pads.c) */
  for (s32 i = 0; data && handle == g_player && i < n; i++) {
    sense_into_pad(data + (u64)i * 0x78);
    vr_pad_read(data + (u64)i * 0x78);
    sense_motion_into_pad(data + (u64)i * 0x78);
  }
  pad_trace(handle, "Read", n, n > 0 && data ? data + (u64)(n - 1) * 0x78 : 0);
  graphics_tick(0);
  return n;
}

s32 h_scePadReadState(s32 handle, u8 *data) {
  s32 got;
  if (aim_read(handle, data, 1, &got, 1)) {
    pad_trace(handle, "ReadState", got, got == 0 ? data : 0);
    return got;
  }
  s32 rc = CALL_ORIG(s32(*)(s32, u8 *), scePadReadState, handle, data);
  if (g_player < 0 && rc == 0)
    g_player = handle;
  if (rc == 0 && data && handle == g_player) {
    feel_pad(handle, data);
    player_pad(data);
    astro_pad_read(handle, data, 1, 1);
    sense_into_pad(data);
    vr_pad_read(data);
    sense_motion_into_pad(data);
  }
  pad_trace(handle, "ReadState", rc, rc == 0 ? data : 0);
  graphics_tick(0);
  return rc;
}

/* A Move is there when a Sense controller is (a game then offers its Move controls). */
s32 h_scePadIsMoveConnected(s32 user, s32 index) {
  return !sense_is_pad() && sense_connected(buttons_side(index ? 0 : 1));
}

/* ---------------------------------------------------------------- system service */
/* With PS VR2 in VR mode the system reports this PS4 title as running in the background (status
 * byte 5), and games pause on that. The system-UI-overlay flag (byte 4) still pauses them, so the
 * PS menu works; with the headset off the player's head it is set, as a console's own screen over
 * the game would. */
s32 h_sceSystemServiceGetStatus(u8 *st) {
  s32 rc = CALL_ORIG(s32(*)(u8 *), sceSystemServiceGetStatus, st);
  if (rc == 0 && st && g_vr.vr2_started)
    st[5] = 0;
  if (rc == 0 && st && g_vr.hmd_off && g_vr.vr_active)
    st[4] = 1;
  /* games only ask for events while the status counts some (eventNum, +0) */
  if (rc == 0 && st && vr_reset_event(0))
    *(s32 *)st += 1;
  static u32 last = 0xffffffff, changes;
  if (rc == 0 && st && (u32)(st[4] | st[5] << 8) != last && changes++ < 20) {
    last = st[4] | st[5] << 8;
    LOG("system: status as the game sees it: UI overlay %u, background %u", st[4], st[5]);
  }
  graphics_tick(1);
  return rc;
}

#define SYSTEM_EVENT_RESET_VR_POSITION 0x1000000a
/* The events the console itself hands the game are logged too: SUPERHOT VR 710 711 took ResetVrPosition 86 and
 * 103 ms after each Options hold ("out: PS4SystemEventManager::HandleEvent: PS4OnResetVrPosition" at 13:24:48.147
 * and 52.196), 2 s before ours, and no line said it came from the console. Every reset, the first 24 others. */
s32 h_sceSystemServiceReceiveEvent(u8 *ev) {
  if (ev && vr_reset_event(1)) {
    memset(ev, 0, 4 + 8192); /* SceSystemServiceEvent: type, 8 KiB of parameters */
    *(u32 *)ev = SYSTEM_EVENT_RESET_VR_POSITION;
    LOG("system: ResetVrPosition -> game");
    vr_watch_head("our ResetVrPosition");
    return 0;
  }
  s32 rc = CALL_ORIG(s32(*)(u8 *), sceSystemServiceReceiveEvent, ev);
  if (rc == 0 && ev) {
    static u32 said, resets;
    u32 type = *(u32 *)ev;
    if (type == SYSTEM_EVENT_RESET_VR_POSITION) {
      if (resets++ < 64)
        LOG("system: the console's own ResetVrPosition -> game, %lu ms after our last seat change",
            (unsigned long)vr_seat_age_ms());
      vr_watch_head("the console's ResetVrPosition");
    } else if (said++ < 24) {
      LOG("system: the console's event 0x%x -> game", type);
    }
  }
  return rc;
}

/* Neptunia VIIR #142 said "out of play area" while every tracker answer said tracking, inside the play
 * area (GetPlayAreaWarningInfo: 0) with the camera straight: the game's own rule. Where the head was in
 * its space each time it changes its mind says which rule. */
static void say_play_area(const char *call, s32 f, s32 *last, u32 *said) {
  if (f != *last && *said < 16) {
    struct tracked dev;
    vr_device_pose(VRT_DEVICE_HMD, g_vr.hmd_tracker_handle ? g_vr.hmd_tracker_handle : 0x0f000000, 0, &dev);
    LOG("system: %s(%d): the game says the player is %s its play area, head at %f %f %f in its space", call, f,
        f ? "out of" : "in", dev.pose.pos[0], dev.pose.pos[1], dev.pose.pos[2]);
    (*said)++;
  }
  *last = f;
}

s32 h_sceSystemServiceSetOutOfVrPlayAreaFlag(s32 f) {
  static s32 last = -1;
  static u32 said;
  say_play_area("SetOutOfVrPlayAreaFlag", f, &last, &said);
  return 0;
}
s32 h_sceSystemServiceSetOutOfVrPlayZoneWarning(s32 f) {
  static s32 last = -1;
  static u32 said;
  say_play_area("SetOutOfVrPlayZoneWarning", f, &last, &said);
  return 0;
}

s32 h_sceUserServiceGetParentalMorpheus(s32 user, u8 *restricted) {
  if (restricted)
    *restricted = 0;
  return 0;
}

/* ---------------------------------------------------------------- audio */
/* With PS VR the wearer heard the main port, the TV the AUX port (type 127, a mix for whoever
 * watches), and the BGM port (type 1) went to both. PS VR2 games keep the TV quiet, so the AUX
 * port plays silence and the BGM port opens as a main port, which the system sends to the
 * headset's earphones only. A port's type is in bits 16-23 of its handle. */
#define AUDIO_MAIN 0
#define AUDIO_BGM 1
#define AUDIO_AUX 127
static struct {
  s32 handle, type;
} g_audio[16];
static volatile u32 g_naudio, g_aux_silenced;
static const u8 g_silence[2048 * 8 * 4]; /* the longest buffer: 2048 samples of 8 floats */

/* The TV mix plays when the game shows the TV its own picture (separate mode, a social screen port
 * open: The Playroom VR's TV players heard nothing, user 11-08), silence otherwise. */
static int is_aux(s32 h) { return h >= 0 && ((h >> 16) & 0xff) == AUDIO_AUX && g_social.port < 0; }

s32 h_sceAudioOutOpen(s32 user, s32 type, s32 index, u32 len, u32 freq, u32 param) {
  s32 h = -1;
  if (type == AUDIO_BGM)
    h = CALL_ORIG(s32(*)(s32, s32, s32, u32, u32, u32), sceAudioOutOpen, user, AUDIO_MAIN, index,
                  len, freq, param);
  int moved = h >= 0;
  if (h < 0)
    h = CALL_ORIG(s32(*)(s32, s32, s32, u32, u32, u32), sceAudioOutOpen, user, type, index, len,
                  freq, param);
  LOG("audio: Open(user 0x%x, type %d, len %u, %u Hz, format 0x%x) -> 0x%x%s", user, type, len,
      freq, param, h,
      moved ? " (as a main port: earphones only)"
            : type == AUDIO_AUX && h >= 0 ? " (TV mix: silent unless the game shows the TV its own picture)" : "");
  u32 n = g_naudio;
  if (h >= 0 && n < 16) {
    g_audio[n].handle = h, g_audio[n].type = type;
    g_naudio = n + 1;
  }
  return h;
}

s32 h_sceAudioOutOutput(s32 h, const void *buf) {
  if (buf && is_aux(h)) {
    buf = g_silence;
    __atomic_fetch_add(&g_aux_silenced, 1, __ATOMIC_RELAXED);
  }
  return CALL_ORIG(s32(*)(s32, const void *), sceAudioOutOutput, h, buf);
}

struct audio_out_param {
  s32 handle;
  const void *ptr;
};

s32 h_sceAudioOutOutputs(const struct audio_out_param *p, u32 num) {
  struct audio_out_param q[25];
  if (p && num <= 25) {
    for (u32 i = 0; i < num; i++) {
      q[i] = p[i];
      if (q[i].ptr && is_aux(q[i].handle)) {
        q[i].ptr = g_silence;
        __atomic_fetch_add(&g_aux_silenced, 1, __ATOMIC_RELAXED);
      }
    }
    p = q;
  }
  return CALL_ORIG(s32(*)(const struct audio_out_param *, u32), sceAudioOutOutputs, p, num);
}

s32 h_sceAudioOutSetMorpheusParam(s32 h, const void *p) { return 0; }
s32 h_sceAudioOutSetMorpheusWorkingMode(s32 h, s32 mode) { return 0; }

void hooks_log_audio(void) {
  for (u32 i = 0; i < g_naudio; i++) {
    u8 st[32];
    memset(st, 0, sizeof st);
    s32 rc = sceAudioOutGetPortState ? sceAudioOutGetPortState(g_audio[i].handle, st) : -1;
    LOG("audio: port type %d (0x%x): state 0x%x output 0x%x channels %u volume %d reroutes %u",
        g_audio[i].type, g_audio[i].handle, rc, *(u16 *)st, st[2], *(s16 *)(st + 4),
        *(u16 *)(st + 6));
  }
  LOG("audio: %u TV mix buffers played as silence", g_aux_silenced);
}

/* ---------------------------------------------------------------- social screen */
/* A game in separate mode sends the TV a picture of its own (bus 5); it reaches the TV through the
 * main port (mirror.c). The mode calls themselves succeed. */
s32 h_sceSocialScreenInitialize(void) { return 0; }
s32 h_sceSocialScreenTerminate(void) { return 0; }
s32 h_sceSocialScreenSetMode(s32 mode) {
  LOG("social: SetMode(%d)", mode);
  return 0;
}
s32 h_sceSocialScreenInitializeSeparateModeParameter(void *p) {
  if (p)
    memset(p, 0, 0x20);
  return 0;
}
s32 h_sceSocialScreenConfigureSeparateMode(const void *p) { return 0; }
s32 h_sceSocialScreenOpenSeparateMode(const void *p) {
  LOG("social: OpenSeparateMode: the game's TV picture goes to the TV");
  return 0;
}
s32 h_sceSocialScreenCloseSeparateMode(void) { return 0; }
s32 h_sceSocialScreenGetIgnoreSeparateMode(u8 *v) {
  if (v)
    *v = 0;
  return 0;
}
s32 h_sceSocialScreenSetIgnoreSeparateMode(u8 v) { return 0; }
s32 h_sceSocialScreenReserveHighFrameRateVideoCaptureRequest(void) { return 0; }

static volatile u32 g_ssd_status;
s32 h_sceSocialScreenDialogInitialize(void) {
  g_ssd_status = CDLG_STATUS_INITIALIZED;
  return 0;
}
s32 h_sceSocialScreenDialogOpen(const void *p) {
  g_ssd_status = CDLG_STATUS_FINISHED;
  return 0;
}
s32 h_sceSocialScreenDialogUpdateStatus(void) { return CDLG_STATUS_FINISHED; }
s32 h_sceSocialScreenDialogGetStatus(void) { return g_ssd_status ? CDLG_STATUS_FINISHED : 0; }
s32 h_sceSocialScreenDialogGetResult(s32 *r) {
  if (r)
    memset(r, 0, 8);
  return 0;
}
s32 h_sceSocialScreenDialogClose(void) { return 0; }
s32 h_sceSocialScreenDialogTerminate(void) {
  g_ssd_status = 0;
  return 0;
}

/* ---------------------------------------------------------------- pass-throughs with a log */
#define PASS(name)                                                                               \
  s64 h_##name(s64 a, s64 b, s64 c, s64 d, s64 e, s64 f) {                                       \
    s64 rc = ((s64(*)(s64, s64, s64, s64, s64, s64))orig_##name)(a, b, c, d, e, f);              \
    static u32 n;                                                                                \
    LOG_FIRST(n, 8, #name "(0x%lx, 0x%lx, 0x%lx, 0x%lx) -> 0x%x", a, b, c, d, (u32)rc);         \
    return rc;                                                                                   \
  }
PASS(sceAudioInOpen)
PASS(sceAudioInHqOpen)
PASS(scePadSetTiltCorrectionState)
PASS(scePadSetAngularVelocityDeadbandState)
PASS(scePadSetVrTrackingMode)
