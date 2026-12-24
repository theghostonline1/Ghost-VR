/* PS VR2 inside the PS4 game: shared by vr2.c (output and tracking), compose.c (the game's pictures
 * into the headset's buffers), gen1.c (PS5 GPU work in a PS4-mode GPU context), ps5compat.c (the
 * PS5 libraries in a PS4 process), sense.c (Sense controllers) and mirror.c (the TV).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "vr.h"
#include "vrset.h" /* core/: the settings a game has in Ghost VR */
#include "buttons.h"
#include "engine_in.h"

/* the four libraries, in load order */
enum { LIB_AGCDRIVER, LIB_AGC, LIB_HMD2, LIB_VRTRACKER2, NLIBS };

/* helpers (vr2.c) */
int vr2_override(int handle, const char *nid, void *fn);
int vr2_find_module(const char *name);
u64 vr2_module_of(u64 addr, const char **name); /* module holding addr, its base */
u64 vr2_module_base(int handle);
void vr2_log_modules(const char *part);
int vr2_override_in(u64 addr, const char *nid, void *fn);
void *vr2_dalloc(size_t size, size_t align);
void *vr2_spare_take(size_t size); /* above the game's range, with enough left there for the game; 0: no */
/* video.c: decoder queues made before the PS5 libraries load */
void video_queues_make(void);
void vr2_reserve(void);
void *vr2_dalloc_type(size_t size, size_t align, int type);
size_t vr2_room(void); /* what vr2_dalloc can still give: the reserve's free part, else free direct memory */
int vr2_has_reserve(void);
int vr2_half_rate(void);
void *vr2_dalloc_own(size_t size, size_t align, int type); /* outside what the game was told of, or none */
int vr2_hand_memory(void);  /* hand.c: free the hand tracking hold for VrHand (1), 0 the game has it, -1 there was none */
/* the work memory VrHand takes on this firmware: the header's hand_work (core/fw), else 60 MB */
static inline unsigned long vr2_hand_work(void) { return tgovr_hdr.hand_work ? tgovr_hdr.hand_work : 0x3c00000ul; }
void vr2_notify(const char *msg);
/* waits going on (waitprof.c): noted as each starts, listed when the game stops sending frames */
#define WAIT_EQUEUE 100 /* sceKernelWaitEqueue, for waitprof_enter */
int waitprof_enter(int fn, u64 from, u64 up, u64 arg);
void waitprof_leave(int slot);
void waitprof_stalls(u64 min_us, const char *why);
/* sceVrTracker2GetResult on the agent's own stack, one caller at a time; first n bytes of the result */
int vr2_tracker_result(const void *param, void *out, size_t n);
int vr2_tracker_says(void); /* its answers have a quality (sense_seen.h), seen on any device, the headset's too */
int vr2_tracking_live(void); /* PS VR2's head tracking has started (the VR thread runs) */
void flip_trace_report(void); /* system.c: the flip events the game got, for a stall report */

/* gen1.c */
void gen1_install(const int handles[NLIBS]);
int gen1_upload_shader(void);
void gen1_note_game_tsharp(const u32 *t);
int gen1_queue_ready(void);
void gen1_log_last(const char *why);
u32 gen1_refreshes(void);
u64 gen1_refresh_us(void);
void gen1_flip_counts(u32 *refreshes, u32 *shown, u32 *again); /* for the stats line */
struct gen1_take { /* what Hmd2 took for the newest refresh */
  u64 frame;       /* vr2.c's number of it */
  u32 at, count;   /* the refresh it was first taken for, and the newest one */
  u64 us;          /* when that was */
};
struct gen1_take gen1_taken(void);
int gen1_submit_acb(const u32 *cb, u32 ndw);
/* the last 10 s (vr2.c stats_line): refreshes that showed a frame again beyond the design, in percent */
extern volatile u32 g_frames_again_pct;
extern volatile u32 g_display_pitch; /* set by ps5compat.c for the linear headset buffers */

/* ps5compat.c */
void ps5compat_install(const int handles[NLIBS]);
void ps5compat_mark_thread(void);
void ps5compat_borrow(int on); /* this thread answers "PS5" to libScePad until borrow(0) */
void ps5compat_allow_vr_layout(void);
void ps5compat_pad(void);
void ps5compat_install_hand(int handle);

/* hand.c: PS VR2 hand tracking (libSceVrHand in the game) for a game that tracks its DualShock 4
 * by the light bar. hand_wanted: the game asked for that (VrTracker RegisterDevice of a DualShock 4),
 * starts it once; hand_palm: a palm seen in the last 150 ms, in VrTracker2 space. */
void hand_wanted(void);
int hand_palm(int hand, float pos[3]);

/* gaze.c: the sharp area around where the player looks (the setting `area`), and the headset cameras' starts, one at a
 * time and 5 s apart (hand tracking's and the eye tracker's) */
void gaze_area(float out[4]);
int cameras_take(void);          /* 1: ours to start something on them */
void cameras_give(int started);  /* done; started: 5 s before the next */
int cameras_calm(u64 now);

/* compose.c: a frame's layers into our own eye buffers on the GPU */
struct compose_target {
  u8 *mem;           /* one buffer pair: left eye, then right eye */
  u32 w, h, pitch;   /* per eye, pixels */
  u32 tsharp[2][8];  /* GCN T# of each eye (2_10_10_10, linear) */
};
int compose_init(const float hmd2_fov[4], struct compose_target *t, u32 n); /* n = 3: for made pictures too; -2: no room for those */
int compose_another(struct compose_target *t); /* a pair more, like those; -1: no memory for it */
const struct warp_axis *compose_axes(void); /* the window's edges and warp: eye, across/down */
int compose_frame(const struct vr_frame *f, const struct compose_target *t,
                  struct eye_window out[2]);
void compose_windows(const struct vr_frame *f, const struct compose_target *t, struct eye_window out[2]);
int compose_wanted(void); /* 1 = the player's settings need the compositor, also for a title shown directly */
void compose_rgba_tsharp(u32 t[8], u64 base, u32 w, u32 h, u32 pitch); /* the GCN T# of a linear RGBA8 picture of ours */
int compose_hmd2_tables(u32 t[2][2][8]); /* Hmd2's warp tables (gfx10 T#s): 1, or 0 without */
int compose_lens_mask(u32 tsharp[2][8], u32 *size, float *tan); /* PS VR's lens view, per eye */

/* made.c: a picture between two of the composed ones (the setting `double`) */
struct made_shot {
  const struct compose_target *t;
  u32 id;              /* another number for every frame; never 0 */
  float rot[4];        /* the head it was drawn for */
  struct eye_window win[2];
};
size_t made_bytes(u32 w, u32 h);
int made_init(u32 w, u32 h);
int made_off(void);
int made_make(const struct made_shot *older, const struct made_shot *newer, const struct compose_target *out, float t, float m);
void vr2_nap(u32 us); /* the VR thread's sleep while the GPU works */
u32 vr2_made_delay(void); /* microseconds the game's frames are shown later for the made ones before them */

/* sense.c */
struct sense_state {
  u32 connected, tracked, intercepted;
  u32 buttons, touch, trigger; /* libScePad bits; trigger 0..255 */
  u32 l2, r2;                  /* `trigger` as the DualShock 4's: which of them it is, a map can change (buttons.c) */
  float stick[2];              /* x right, y up, -1..1 */
  float pos[3], rot[4], vel[3], angvel[3]; /* VrTracker2 space */
  float imu_acc[3], imu_gyro[3]; /* the controller's own IMU (ReadState +0x14, +0x20; units unverified) */
};
void sense_poll(void);
int sense_read(int side, u64 time, struct sense_state *out);
void sense_into_pad(u8 *d); /* aim.c: the Sense controllers into a DualShock 4 report (no Move, no Aim) */
void sense_motion_into_pad(u8 *d); /* and how the pair moves, when it is that controller by the player's choice */
int sense_is_pad(void);            /* it is: the game has no Move and no Aim */
int sense_pad_held(u64 now);       /* the pair is the game's DualShock 4 and in use: its rumble is felt there */
int sense_pad_pose(u64 time, struct tracked *out); /* vr.c: where it is; 0 = no Sense controller is seen */
int player_pad_handle(s32 h);      /* system.c: the DualSense the game plays with */
int vrt_tracks(u32 type);          /* vrtracker.c: the game has a device of this kind tracked now, */
int vrt_tracked(u32 type);         /* or had one at some time */
int sense_connected(int side);
int sense_on_cameras(void);        /* one is on and registered with PS VR2's tracker */
void sense_vibrate(int side, float amp, u32 ms);
int sense_triggers(const void *effects); /* libScePad's parameter for both (core/haptics.h); < 0: not both on */

/* feel.c: the headset's motor and the adaptive triggers from the game's rumble */
int feel_hand(int side, float amp);
void feel_pad_rumble(s32 handle, const u8 v[2], u8 out[2]);
void feel_sense(int side, const struct sense_state *s);
void feel_pad(s32 handle, const u8 *d);
void feel_test(void);
void feel_worn(int worn);

/* standin.c: a console run's stand-in headset (core/standin.h) */
int standin_worn(int real);                        /* what the game is told: worn while a run stands in */
int standin_on(void);
int standin_head(int ok, float p[3], float rel[4]); /* 1: the run's head (rel from the seat's forward) */
int standin_hand(int side, int on, struct sense_state *s); /* the run's buttons for that hand */
void standin_tick(void);
void standin_head_seen(const float p[3], const float q[4]);
int standin_shot_wanted(void);                     /* mirror.c: a picture of both eyes is asked for */
void feel_tick(u64 now);

/* comfort.c: turning, blinders, looking further */
void comfort_sense(int side, struct sense_state *s);
void comfort_pad(u8 *d);
float comfort_turn(u64 now);
float comfort_neck(float yaw);
float comfort_low(int none, u64 now);
void comfort_cone(int flat, float out[2]);

/* buttons.c: what each button does in this game */
void buttons_sense(int phys, struct sense_state *s);
void buttons_held_first(u8 *d);
void buttons_pad(u8 *d);
int buttons_side(int side); /* the Sense controller that is the game's `side` (and the other way round) */
int buttons_crouched(void);
const btn_map *buttons_map(u32 *serial);

/* perf.c: the performance view */
void perf_sense(int side, const struct sense_state *s);
void perf_made(u32 pictures);
void perf_ours(u32 us);
void perf_sizes(const struct vr_frame *f, u32 w, u32 h);
void perf_frame(u32 w, u64 at);
int perf_level(void);
int perf_new(void);
const char *perf_strip(void);
int perf_draw(u8 *px, int pitch);
void perf_give_up(void);

/* menu.c: the settings menu in the headset, and the performance view's panel */
void menu_pad(u8 *d);                          /* one 0x78-byte sample of the player's controller: seen, and what the game may have left in it */
void menu_sense(int side, struct sense_state *s); /* the same for one Sense controller */
void menu_frame(const struct vr_frame *f);     /* the VR thread, once a frame */
int menu_open(void); /* it has the controllers */
int menu_showing(void); /* a panel: the menu, or the performance view */
void menu_give_up(const char *why);
int menu_panel(const struct vr_frame *f, int eye, u32 tsharp[8], u32 sampler[4], float row[3][4]);

/* aim.c: the virtual Aim controller */
int aim_handle(s32 h);
int aim_read(s32 h, u8 *data, s32 num, s32 *out, int state);

/* vr.c: controllers */
void vr_device_pose(u32 type, s32 handle, u64 time, struct tracked *out);
void vr_move_pose(int side, u64 time, struct tracked *out);
void vr_move_imu_frame(const float pose_rot[4], float out[4]); /* the Move's sensor axes */
void vr_reset_controller(u32 type, s32 handle);
void vr_world_to_local(const float q[4], const float v[3], float out[3]);
int move_side_of_handle(s32 handle);
/* move.c: the lit Move spheres the PS Camera would see (camera.c draws them) */
#define CAM_MAX_SPHERES 4
struct cam_sphere {
  float pos[3]; /* game space, metres */
  float radius;
  u8 rgb[3];
};
int move_camera_spheres(struct cam_sphere *out, int max);
/* sense.c: the Sense controllers' buttons for a Move game before PS VR2 starts */
void sense_start_early(void);
void cq_spares_make(void); /* system.c: compute queues to lend once PS VR2 is in */
extern volatile int g_cq_hands_off;
void vr2_say_where(const char *why); /* vr2.c: where the VR thread is, when the headset's refreshes stop */
void gen1_label(u64 *have, u64 *want); /* gen1.c: Hmd2's queue label and the value waited for */ /* system.c: VrHand won't run, its queue is the game's */
void sense_vr_thread_polls(void); /* vr2.c: the VR thread polls from here on */

/* mirror.c: the TV */
void mirror_start(void);
void mirror_note_port(s32 port, const void *attr);
int social_frame(void **addr, const u32 **attr);

/* system.c / hmd.c / defaults.c */
void hooks_log_audio(void);
s32 hooks_register_buffers(s32 port, s32 start, void *const *addrs, s32 n, const void *attr);
void hmd_distortion_flipped(s64 flip_arg);
void defaults_report(void);
/* calib.c: where Blood & Truth's calibration stands, for the log; once a refresh */
void calib_tick(void);

/* the game's own VR settings (core/vrset.h: its page's vr.ini), written by the payload at the start and at each change
 * (payload/main.c vr_settings). setting(): one of them; a value is a whole float, so reading it needs no lock */
extern vrset_live g_vrset;
extern btn_live g_buttons; /* the player's button map, from the payload too */
static inline float setting(int id) { return g_vrset.n == VRSET_N ? *(volatile float *)&g_vrset.v[id] : vrset_defs[id].def; }
/* every one as it is now; the live copy can change between two reads of it */
static inline void settings(float v[VRSET_N]) {
  for (int i = 0; i < VRSET_N; i++)
    v[i] = setting(i);
}

/* filter.c: the eye pictures' filter for every game (sharpen, smooth). Here: Astro Bot's anisotropic filtering
 * (astro_aniso.c), written by the payload (astrobot.c pictures_settings); its offsets are in aniso_entry's jump */
struct filter_cfg {
  u32 free0[2];
  u32 aniso;         /* MAX_ANISO_RATIO: 0 off, 1 2x, 2 4x, 3 8x, 4 16x */
  u32 free1;
  u64 aniso_back;    /* where aniso_entry goes on in the game's code */
};
extern struct filter_cfg g_filter_cfg;
void filter_frame(const struct vr_frame *f, u32 vw, u32 vh);

/* engine.c: the frame rate the game runs at (its page's "Game frames"), "Less delay" */
u32 rate_hz(void);                             /* the headset's refreshes a second */
int rate_events(u32 refresh, int in_vr);       /* once a refresh: how many times it raises the game's events */
u32 rate_later_us(void);                       /* how long after the refresh */
int rate_every_second(void);                   /* 1 = they come every second refresh */
void rate_frame(u64 pose_time, int alone);     /* a frame of the game's went to the headset; alone: none made beside it */

/* what the payload found of the game's engine (core/engine_rate.h); Unreal's console variables */
extern struct engine_in g_engine_in;
u64 cvar_find(const char *name);               /* 0: none of that name (yet) */
u64 *object_table(u64 obj);                    /* an object's functions, 0 if it can't be one */

/* graphics.c: the settings of the page "Graphics", in the game's own engine */
void graphics_boot(void);
void graphics_tick(int status);                /* from the calls a game makes every frame */
int graphics_engine(void);                     /* GX_*: which engine, so what there is to set */

/* astro*.c: Astro Bot 1.00's title module (AstroBotVR2's changes, payload astrobot.c), on only when the
 * injector found that build with the extras asked for on its page (g_astro.on) */
struct astro_cfg {
  u32 on;
  u32 frame_pace; /* 1: a frame for every refresh (90 or 120 fps), 2: the game's 60 */
  u32 refresh_hz; /* 90, or 0 for 120 */
  u32 pads;       /* PADS_* (astrobot.c pad_options) */
  u64 game_base;  /* the eboot's image base */
};
extern struct astro_cfg g_astro;
int vr2_hmd_handle(void); /* Hmd2's handle (-1 before it opens) */
s32 astro_pad_read(s32 handle, u8 *data, s32 num, s32 n); /* every read of the game's controller */
int astro_pad_vibration(s32 handle, const u8 *p);         /* the game's rumble; 1: handled */
void astro_head_pose(const float w[3], u64 now);          /* the head's spin, each pose */
void astro_worn(int worn);                                /* the headset put on (1) or off */
void astro_vr_ready(void);                                /* Hmd2 is up */
void astro_tick(u64 now);                                 /* the VR thread's loop */
