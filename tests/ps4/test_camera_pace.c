// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's PS Camera frame pacing (camera.c h_sceCameraGetFrameData, extracted by run.sh) on a simulated
// clock. Three readers seen on the console:
//  - DiRT Rally (CUSA03648 1.04, yamahadx7's agent.log 11-16): its tracker thread clears its
//    SceCameraFrameData and reads in mode 0x10 once per game frame; its watcher (eboot 0xce1190)
//    looks at status[0] of that buffer in the same frame and recalibrates after 1 s of 0 (0xce1940).
//    A read that sleeps leaves the buffer cleared while the watcher looks.
//  - Dreams' MmTracker (research/07): mode 0 in a loop with no sleep of its own; each frame once.
//  - Mode bit 0 (wait for the next frame): always waits.
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

void agent_log(const char *fmt, ...) { (void)fmt; }
static u32 g_profile;
u32 vr_profile(void) { return g_profile; }
void *vr2_dalloc(size_t size, size_t align) {
  void *p = 0;
  return posix_memalign(&p, align, size) == 0 ? memset(p, 0, size) : 0;
}
int move_camera_spheres(struct cam_sphere *out, int max) { (void)out; (void)max; return 0; }

static u64 g_clock, g_slept;
static void *g_thread = (void *)0x100;
static u64 clock_stub(void) { return g_clock; }
static int usleep_stub(u32 us) { g_clock += us; g_slept += us; return 0; }
static void *self_stub(void) { return g_thread; }
u64 (*sceKernelGetProcessTime)(void) = clock_stub;
int (*sceKernelUsleep)(u32) = usleep_stub;
void *(*scePthreadSelf)(void) = self_stub;

#include "camera_src.inc"
#include "camera_pace.inc"

static void start_camera(void) {
  memset(g_cam.reader, 0, sizeof g_cam.reader);
  g_cam.started = 1;
  g_cam.period = 16667; /* 60 fps */
  g_cam.t0 = g_clock;
}

/* one game at frame_us per frame reading in `mode` once a frame: how many frames the read slept
 * (= the buffer sat cleared while another thread looked), and the longest run of them */
static void game_reads(u32 mode, u64 frame_us, int frames, int *slept_frames, u64 *longest_zero_us) {
  struct cam_frame_data fd;
  u64 zero_run = 0, longest = 0;
  *slept_frames = 0;
  for (int i = 0; i < frames; i++) {
    u64 frame_start = g_clock;
    memset(&fd, 0, sizeof fd);
    fd.size_this = sizeof fd;
    fd.read_mode = mode;
    u64 before = g_slept;
    h_sceCameraGetFrameData(1, &fd);
    if (g_slept != before) {
      (*slept_frames)++;
      zero_run += g_slept - before;
    } else
      zero_run = 0;
    if (zero_run > longest)
      longest = zero_run;
    if (fd.status[0] != 1) { printf("  status[0] after the read: %u\n", fd.status[0]); fails++; }
    u64 used = g_clock - frame_start;
    g_clock += used < frame_us ? frame_us - used : 0;
  }
  *longest_zero_us = longest;
}

int main(void) {
  int slept;
  u64 longest;

  /* DiRT Rally at 60 fps against the 60 fps camera, phase 3 ms in */
  g_clock = 1000000; start_camera(); g_clock += 3000;
  game_reads(0x10, 16667, 600, &slept, &longest);
  printf("  DiRT Rally 60 fps mode 0x10: %d of 600 reads slept, longest cleared stretch %llu us\n", slept,
         (unsigned long long)longest);
  EXPECT("DiRT Rally (mode 0x10, once a frame at 60 fps) never waits", slept == 0);

  /* a game frame a little shorter than the camera's (16.4 ms): now and then two reads land in one
   * camera frame, the 8-15 s recalibration rhythm yamahadx7 saw */
  g_clock = 1500000; start_camera(); g_clock += 500;
  game_reads(0x10, 16400, 1800, &slept, &longest);
  printf("  DiRT Rally 16.4 ms frames mode 0x10: %d of 1800 reads slept\n", slept);
  EXPECT("DiRT Rally (mode 0x10, frames a little short of the camera's) never waits", slept == 0);

  /* the same at 120 Hz (its PS VR mode) */
  g_clock = 2000000; start_camera(); g_clock += 1000;
  game_reads(0x10, 8333, 1200, &slept, &longest);
  EXPECT("DiRT Rally (mode 0x10, 120 Hz) never waits", slept == 0);

  /* Dreams: mode 0 in a loop with no sleep: each camera frame once, 60 a second */
  g_clock = 3000000; start_camera();
  {
    struct cam_frame_data fd;
    u64 end = g_clock + 1000000, last = (u64)-1;
    int reads = 0, repeats = 0;
    while (g_clock < end) {
      memset(&fd, 0, sizeof fd);
      fd.size_this = sizeof fd;
      fd.read_mode = 0;
      h_sceCameraGetFrameData(1, &fd);
      if (fd.meta.frame[0] == last) repeats++;
      last = fd.meta.frame[0];
      reads++;
    }
    printf("  Dreams mode 0 loop: %d reads in 1 s, %d repeats\n", reads, repeats);
    EXPECT("Dreams (mode 0, no sleep) is paced to the camera: ~60 reads a second, no frame twice",
           reads >= 59 && reads <= 61 && repeats == 0);
  }

  /* mode bit 0: waits for the next frame on every read */
  g_clock = 4000000; start_camera(); g_clock += 2000;
  game_reads(0x11, 16667, 60, &slept, &longest);
  EXPECT("mode 0x11 (wait for the next frame) waits on every read", slept == 60);
  g_clock = 5000000; start_camera(); g_clock += 2000;
  game_reads(0x1, 16667, 60, &slept, &longest);
  EXPECT("mode 0x1 waits on every read", slept == 60);

  /* two threads: Dreams' mode 0 pacing is per thread, a mode 0x10 reader beside it is not held */
  g_clock = 6000000; start_camera();
  {
    struct cam_frame_data fd;
    int held = 0;
    for (int i = 0; i < 120; i++) {
      g_thread = (void *)0x100;
      memset(&fd, 0, sizeof fd); fd.size_this = sizeof fd; fd.read_mode = 0;
      h_sceCameraGetFrameData(1, &fd);
      g_thread = (void *)0x200;
      u64 before = g_slept;
      memset(&fd, 0, sizeof fd); fd.size_this = sizeof fd; fd.read_mode = 0x10;
      h_sceCameraGetFrameData(1, &fd);
      held += g_slept != before;
    }
    g_thread = (void *)0x100;
    EXPECT("a mode 0x10 reader beside a mode 0 one is never held", held == 0);
  }

  printf("%s\n", fails ? "test_camera_pace: FAIL" : "test_camera_pace: all ok");
  return fails != 0;
}
