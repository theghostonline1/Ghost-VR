/* State shared between the PS VR emulation (hmd.c, vrtracker.c, move.c, system.c, ...) and the
 * PS VR2 side (vr.c, vr2.c, compose.c).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "agent.h"
#include "psvr1.h"

struct pose {
  float pos[3];
  float rot[4]; /* x y z w */
};

struct tracked {
  struct pose pose; /* device pose */
  struct pose head;
  struct pose eye[2];
  float vel[3], ang_vel[3], acc[3];
  u32 status;  /* VrTracker status: 1 tracking, 2 not tracking, 3 calibrating */
  u32 quality; /* 0 / 3 / 6 / 9 */
  float ang_acc[3]; /* rad/s^2, game space: a controller's, from the turn of its poses (vr.c hand_turn) */
};

/* One picture of a frame, as a reprojection call handed it over. */
enum {
  LAYER_EYES = 0,    /* the scene: one texture per eye (or one for both), reprojected */
  LAYER_OVERLAY = 1, /* drawn over the scene with its alpha */
  LAYER_NEAR = 2,    /* replaces the scene where it covers it (WideNear's inner picture) */
  LAYER_SCREEN = 3,  /* a flat 2D picture on a screen in front of the player (2D VR) */
};
#define VR_MAX_LAYERS 4

struct vr_layer {
  u32 kind;
  u32 tsharp[2][8]; /* GCN T# per eye (the same one twice for a shared texture) */
  u32 sampler[4];
  struct hmd_eye_uv uv[2];
};

/* Where a frame came from */
enum {
  SRC_START = 0,
  SRC_OVERLAY,
  SRC_WIDENEAR,
  SRC_2DVR,
  SRC_MULTILAYER,
  SRC_DISTORTION,
};

struct vr_frame {
  u32 source, nlayers;
  struct vr_layer layer[VR_MAX_LAYERS];
  struct pose render_pose;
  u64 render_time;
  s64 flip_arg;
  volatile u64 *label; /* the game's frame label (GPU-written when its rendering is done) */
  u64 label_at_start;
  u32 seq;
  /* WideNear: the near picture is whole inside range[0] and gives way to the wide one by range[1]
   * (view tangent radius around its centre); 0, 0 for other frames */
  float near_range[2];
  u64 handed_us; /* when the game handed it over (perf.c) */
};

struct vr_state {
  /* PS VR emulation */
  s32 user_id;
  float ipd;
  struct hmd_fov title_fov;
  volatile u32 reproj_initialized, tracker_init;
  s32 display_vo, display_index[2];
  void *end_eq;
  s32 end_id;
  volatile u32 end_set;
  void *start_eq;
  s32 start_id;
  volatile u64 vblank_period_us;
  volatile u32 vblanks;
  volatile u32 frames_in;
  s32 hmd_tracker_handle, pad_tracker_handle;
  void *vo_buffers[16];
  u32 force_modes;
  u32 vr2_started;
  s32 vr_mode_vo;
  s32 reproj_prio;    /* what the game gave the PS VR reprojection thread */
  u64 reproj_affinity;
  float min_color[3]; /* the game's minimum output colour (SetOutputMinColor), applied in compose */
  volatile u32 refresh_code; /* the VR output mode the game asked for: 0x0d 120 Hz, 0x23 90 Hz */

  /* ---- everything above survives a hot swap (append new persistent fields here) ---- */
  volatile u32 tracker_reads;
  /* latest frame */
  struct vr_frame frame[4];
  volatile u32 frame_w; /* sequence of the newest frame; frame[seq & 3] */
  volatile u64 last_frame_us;
  volatile u64 hmd_open_us; /* when the game opened the headset (hmd.c), 0 before: the stall list for a game that
                             * opens it and hands no frame at all (Skyrim VR 535) */
  volatile u32 vr_active; /* the game is handing over VR frames (reprojection started) */
  s32 pad_led; /* light bar colour the game gave the controller (0..4) */
  /* The game's main VideoOut port as the PS VR reprojection drove it: flipped every refresh. Its
   * vblank events on the VR queue are replaced by ours. vbl_eq: one of those queues, 0 if none (all
   * of them: g_vbl in system.c). */
  void *vbl_eq;
  /* the game's flip event on its port (system.c): raised as each of its frames is shown */
  void *flip_eq;
  s32 flip_vo;
  u64 flip_udata;
  volatile u64 flip_count;
  void *volatile reproj_cb[2];      /* the game's reprojection callbacks: before, after a pass */
  void *volatile reproj_cb_user[2];
  s32 main_vo;
  volatile u64 vbl_count, vbl_time, vbl_tsc;
  volatile s64 vbl_flip_arg;
  volatile u32 hmd_off; /* PS VR2's attachment sensor: the headset is not on a head (as the game is told) */
  volatile u32 hmd_off_real; /* the sensor itself, with a console run's stand-in headset too (core/standin.h) */
  volatile u32 refresh_hz; /* the headset's refresh rate in VR mode (90 or 120) */
  s32 main_last_index;     /* highest buffer index the game registered on its main port */
  volatile u64 game_tv_flip_us; /* the game's last flip of a picture of its own on its main port */
  volatile u64 mirror_flip_us;  /* the TV mirror's last flip there */
  /* a blank flip of the game's that TGOVR kept off the TV while the mirror ran (system.c): its flip
   * event is still owed to the game, with the game's own flip_arg */
  volatile u32 owed_flip;
  volatile s64 owed_flip_arg;
  volatile u32 last_flip_dropped; /* the game's last flip on its main port was one of those */
  char title_id[16];
  /* the game asked to track a Move or an aim controller: the Sense controllers stand in and go on
   * VrTracker2 (sense.c). A DualShock 4 game leaves the headset cameras to hand tracking. */
  volatile u32 wants_sense;
};

extern struct vr_state g_vr;

/* vr.c: seat, head, controllers */
void vr_init_defaults(void);
void vr_submit_frame(const struct vr_frame *f);
void vr_get_pose(int hmd, u64 prediction_time, struct tracked *out);
void vr_recenter(void);
void vr_request_recenter(const char *why);
int vr_reset_event(int take); /* a ResetVrPosition owed to the game (take: and hand it over) */
u64 vr_seat_age_ms(void); /* since the seat last changed */
void vr_watch_head(const char *why); /* log the head the game reads next, and a second on (its origin) */
void vr_pad_read(u8 *sample); /* one 0x78-byte scePadRead sample; may hold back buttons */
int vr_options_held(int who, int down, const char *what); /* OPTIONS/START held 1 s resets the view (who: 0 pad, 1 left Move, 2 right) */
void vr_game_to_tracker(const struct pose *g, float pos[3], float rot[4]);
void vr_tracker_to_game(const float pos[3], const float rot[4], struct pose *out);
int vr_seat_ok(void);
const struct hmd_fov *vr_title_fov(void); /* the field of view games are told (hmd.c) */
int vr2_head_pose(u64 time, float pos[3], float quat[4]);
int vr2_device_pose(int which, u64 time, float pos[3], float quat[4], float vel[3], float angvel[3]);
void agent_tick(void);
void vr2_start(void);
void vr2_preload(void);

/* the eye window of a layer: which pixels of its texture show which field of view */
struct eye_window {
  u32 x, y, w, h;               /* pixels of the texture */
  float left, right, up, down;  /* tangent magnitudes to each side */
};
void vr_eye_window(const struct vr_layer *l, int eye, struct eye_window *out);
u32 tsharp_width(const u32 *t);
u32 tsharp_height(const u32 *t);
u64 tsharp_base(const u32 *t);

/* Bump to make a hot-swapped agent run the PS VR2 bring-up again in the same game. */
#define VR2_BUILD 12

static inline u64 now_us(void) { return sceKernelGetProcessTime(); }

#define LOG_FIRST(counter, n, ...)                                                               \
  do {                                                                                           \
    if (__atomic_fetch_add(&(counter), 1, __ATOMIC_RELAXED) < (n))                               \
      LOG(__VA_ARGS__);                                                                          \
  } while (0)
