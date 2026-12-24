/* Where the player looks, for the sharp area (the setting `area`: filter.c's sharpening and compose.c's upscaler are
 * whole inside it and gone outside). The maths, the smoothing and the reading are core/gaze.h's, the same as PS5XR's.
 *
 * PS VR2's eye tracking inside a PS4 game is mtp's find (SummerLessonVR2, GPL-3.0, agent/fov.c): the calls, that
 * nothing valid comes before sceHmd2InternalGazeStart, and the rule for its start here: never beside the start of hand
 * tracking (hand.c) nor within 5 s of one, as both set up the headset's cameras, and only with the headset worn for
 * 5 s. Nothing of it runs until the setting is "where you look". Eye tracking has to be on in the PS5's own settings;
 * without it, and when the eyes are lost, the area is the middle of the view.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"

#include "gaze.h"

/* the headset's cameras: one start at a time (hand.c takes it too) */
static volatile u32 g_cam_busy;
static volatile u64 g_cam_at; /* the last start, process time */

int cameras_take(void) { return !__atomic_exchange_n(&g_cam_busy, 1, __ATOMIC_ACQUIRE); }
void cameras_give(int started) {
  if (started)
    __atomic_store_n(&g_cam_at, sceKernelGetProcessTime(), __ATOMIC_RELEASE);
  __atomic_store_n(&g_cam_busy, 0, __ATOMIC_RELEASE);
}
int cameras_calm(u64 now) { /* 5 s past the last start */
  const u64 at = __atomic_load_n(&g_cam_at, __ATOMIC_ACQUIRE);
  return !at || now >= at + GAZE_SETTLE_US;
}

static struct {
  gaze_state s;
  gaze_last last;
  u64 calm, next_line, since;
  u32 started, missing, reads, fresh;
} g_gz;

/* on a thread of its own: the payload takes its time to answer, the VR thread has a frame to show */
static void *tell(void *arg) {
  (void)arg;
  vr2_notify(GAZE_NONE_SAY);
  return 0;
}

/* one sample a frame, on the VR thread */
static void follow(u64 now) {
  float t[2];
  int fresh = 0;
  if (!sceHmd2GazeGetResult || !sceHmd2InternalGazeStart || vr2_hmd_handle() < 0) {
    if (!g_gz.missing++)
      LOG("gaze: Hmd2's eye tracking calls not found: the sharp area stays in the middle");
  } else if (!g_gz.started) {
    if (gaze_may_start(&g_gz.calm, !g_vr.hmd_off_real && gen1_refreshes() >= 240, __atomic_load_n(&g_cam_at, __ATOMIC_ACQUIRE), now) &&
        cameras_take()) {
      const int calm = cameras_calm(now); /* (a start that ended between the two looks) */
      if (calm) {
        const int rc = sceHmd2InternalGazeStart();
        g_gz.started = 1, g_gz.next_line = now + 10000000;
        LOG("gaze: eye tracking started -> 0x%x", rc);
      }
      cameras_give(calm);
    }
  } else {
    u8 param[0x10], r[0x38];
    gaze_ask(param, r, vr2_hmd_handle());
    const int rc = sceHmd2GazeGetResult(param, r);
    fresh = gaze_sample(rc, r, &g_gz.last, t);
    g_gz.reads++, g_gz.fresh += (u32)fresh;
    if (gaze_never(&g_gz.since, !g_vr.hmd_off_real, fresh, now)) {
      u8 attr[64], thr[16];
      LOG("gaze: no sample in 30 s (0x%x, status %d, valid %u): the player is told", rc, *(const s32 *)(r + 4), *(const u32 *)(r + 0x10));
      scePthreadAttrInit(attr);
      scePthreadAttrSetstacksize(attr, 64 * 1024);
      scePthreadCreate(thr, attr, tell, 0, "TGOVR says");
      scePthreadAttrDestroy(attr);
    }
    if (now >= g_gz.next_line) {
      static u32 lines;
      if (lines++ < 12)
        LOG("gaze: %u new samples in %u reads in 10 s (0x%x, status %d, valid %u), at %f %f", g_gz.fresh, g_gz.reads, rc,
            *(const s32 *)(r + 4), *(const u32 *)(r + 0x10), (double)g_gz.s.at[0], (double)g_gz.s.at[1]);
      g_gz.reads = g_gz.fresh = 0, g_gz.next_line = now + 10000000;
    }
  }
  gaze_step(&g_gz.s, fresh ? t : 0, now);
}

/* This frame's sharp area (look.h look_area's n and edge; tangents as the game's uv mapping has them: y down).
 * Asked by the filter and the compositor: the eyes are read once a frame. */
void gaze_area(float out[4]) {
  const float area = setting(VRSET_AREA);
  const u64 now = sceKernelGetProcessTime();
  if (area >= 1 && area < 2 && now >= g_gz.s.step_us + 2000)
    follow(now);
  gaze_cone(out, area, setting(VRSET_AREASIZE), &g_gz.s, 1);
}
