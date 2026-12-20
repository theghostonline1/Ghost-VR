/* TGOVR agent: freestanding code that runs inside the PS4 game process.
 * The payload (payload/main.c) maps it, applies its relative relocations,
 * resolves its imports by NID in the game's modules, points the game's GOT
 * slots for the hooked functions at it and saves the old values in the
 * hooks' "orig" pointers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "nids_gen.h"

typedef int8_t s8;
typedef uint8_t u8;
typedef int16_t s16;
typedef uint16_t u16;
typedef int32_t s32;
typedef uint32_t u32;
typedef int64_t s64;
typedef uint64_t u64;

#define AGENT_MAGIC 0x313052564F475400ull /* "\0TGOVR01" */
#define LOG_SIZE (256 * 1024)

struct agent_import {
  const char *module;
  const char *nid;
  void **slot;
};

struct agent_hook {
  const char *nid;
  void *hook;
  void **orig;
  u64 slot; /* game VA of the eboot GOT slot (filled by the injector, 0 = not imported) */
};

/* Shared with the injector, which polls it with kernel reads. */
struct agent_shared {
  volatile u64 log_wpos; /* bytes ever written; the ring holds the last LOG_SIZE */
  volatile u32 log_lock;
  volatile u32 boot_done;
  volatile u32 cmd;      /* written by the injector */
  volatile u32 cmd_seq;
  volatile u64 cmd_arg[4];
  volatile u32 cmd_ack;
  volatile u32 repatch;  /* set by the agent: GOT needs re-pointing (injector does it) */
  char log[LOG_SIZE];
};

/* Hmd2's reprojection shader as GCN code: built on the console by the injector (from the
 * console's own libSceHmd2) and written here before the agent is mapped. */
#define GCN_MAX_DWORDS 0x1400
struct agent_gcn {
  u32 magic, dwords, rsrc1_vgprs, rsrc1_sgprs;
  u32 code[GCN_MAX_DWORDS];
};

struct agent_header {
  u64 magic;
  struct agent_import *imports;
  u32 nimports;
  struct agent_hook *hooks;
  u32 nhooks;
  struct agent_shared *shared;
  void (*boot)(void); /* unused */
  void *vr_state;     /* struct vr_state; its first vr_persist bytes survive a hot swap */
  u32 vr_persist;
  void *unbound_stub; /* what CMD_STUB points unbound imports at */
  struct agent_gcn *gcn;
  u32 ipd_um; /* written by the injector: the eye distance saved by CMD_SAVE_IPD, 0 = none */
  u32 profile; /* written by the injector: PROFILE_* flags for this title */
  char title_id[16]; /* written by the injector */
  u32 firmware;      /* written by the injector: the firmware profile it selected (core/fw) */
  /* written by the injector (research/06 5b): a UE4 game's r.ScreenPercentage kept at least at
   * ue4_pct (0 = left alone), through the statics its PS VR plugin keeps the value's address in */
  u32 ue4_pct;
  u64 ue4_value[4];
  /* written by the injector: the render scale it set for the game's engine, in percent (0 = the game's own);
   * `unused` was the resolution view's switch, now perf.c's g_perf_in */
  u32 unused, render_pct;
  /* written by the injector: hand tracking for light-bar games is on (/data/tgovr/hands, the app's
   * Settings > PS VR GAMES > Hand tracking; off by default since 0.9.10: four games took the console
   * down inside sceVrHandInitialize) */
  u32 hands;
  /* written by the injector: this title's mod files are mounted at /tgovr_mods (OUT_DIR/mods/
   * <TITLEID>, payload mount_mods): mods.c opens a copy there in place of the game's file */
  u32 mods;
  /* written by the injector: the Sense rumble strength the player chose (core/rumble.h: 1 + percent, 0 = not
   * set = full), /data/ghostvr/rumble.txt */
  u32 rumble;
  /* written by the injector: the game's launch read in the kernel log (payload kernel_sisr_say): 1 = the
   * kernel said where its SISR segment starts (sisr_base), 2 = it said nothing of one, 0 = not read */
  u32 sisr;
  u64 sisr_base;
  /* written by the injector: the work memory libSceVrHand asks for on this firmware (core/fw hand_work: 80 MB for
   * 9.x's 7.6 MB build), 0 = 60 MB */
  u32 hand_work;
};
_Static_assert(__builtin_offsetof(struct agent_header, ue4_value) == 120, "agent header");
_Static_assert(__builtin_offsetof(struct agent_header, unused) == 152, "agent header");
_Static_assert(__builtin_offsetof(struct agent_header, hands) == 160, "agent header");
_Static_assert(__builtin_offsetof(struct agent_header, mods) == 164, "agent header");
_Static_assert(__builtin_offsetof(struct agent_header, rumble) == 168, "agent header");
_Static_assert(__builtin_offsetof(struct agent_header, sisr_base) == 176, "agent header");
_Static_assert(__builtin_offsetof(struct agent_header, hand_work) == 184, "agent header");
extern struct agent_header tgovr_hdr; /* core.c */

/* per-title behaviour (payload/profiles.c) */
#define PROFILE_L1_COMBOS 0x1    /* L1 + stick turns the view, L1 + d-pad moves the controller */
#define PROFILE_FIRST_X_SEAT 0x2 /* the first press of X takes the seat */
#define PROFILE_BGM_TO_MAIN 0x4  /* the BGM audio port plays on the earphones only */
#define PROFILE_MOVE_SWAP 0x8    /* Move 0 is the left hand */
#define PROFILE_FORCE_COPY 0x10  /* always copy the game's pictures (no direct registration) */
#define PROFILE_NO_RESERVE 0x20  /* no direct memory reserve at boot (vr2.c) */
#define PROFILE_TAKE_BACK 0x40   /* the reserve may come off a block set aside before the game ran */
#define PROFILE_DIRECT 0x80      /* eye pictures to Hmd2 as they are, not composed (compose.c) */
#define PROFILE_PSVR2_FOV 0x200  /* PS VR2's own field of view, no lens view (hmd.c): for comparison */
#define PROFILE_BILINEAR 0x400   /* compose reads the game's pictures with one bilinear sample (no upscaler) */
#define PROFILE_EASU 0x2000      /* compose upscales with EASU instead of Lanczos-3 */
#define PROFILE_COMPOSE_1_6 0x4000 /* compose's eye pictures at 1.6x the panel when the memory is there */
#define PROFILE_OWN_RENDER_SIZE 0x8000 /* the game draws at its own size (no UE4/Unity render size raise) */
#define PROFILE_NO_WARP 0x800    /* compose's eye pictures flat (rectilinear), no Hmd2 tables */
#define PROFILE_COMPOSE_GRID 0x1000 /* compose draws a 10 degree grid over the picture (checks) */
#define PROFILE_CAM_MIRROR 0x10000 /* camera.c draws the PS Camera's pictures unmirrored (before 11-16): for comparison */
/* The Move's motion sensors turned a further 180 degrees about its x, y or z axis (move.c), for
 * comparison: RX gives back the frame before 11-16 */
#define PROFILE_MOVE_IMU_RX 0x20000
#define PROFILE_MOVE_IMU_RY 0x40000
#define PROFILE_MOVE_IMU_RZ 0x80000
/* The Move's pose turned up by the hand angle (vr.c): the Sense controller's pose points 32 degrees below the hand
 * holding it (PS5XR's grip_pitch, measured in Half-Life: Alyx). Beat Saber's sabers pointed down (report 338). */
#define PROFILE_MOVE_HAND_ANGLE 0x100000
/* Hand tracking never starts in this title, whatever the player chose: its start took the console down (hand.c:
 * Spice and Wolf 77, DOOM 3 VR 409 and the Discord report of a console left needing safe mode, Keep Talking and
 * Richie's Plank 104/105) */
#define PROFILE_NO_HANDS 0x200000
/* The game's requests over its whole direct memory range go to the extra segment first while they fit there, so
 * its fixed blocks leave PS VR2 room in its own range (vr2.c; the payload learns it: core/dmem_learn.h, RE7 524/526) */
#define PROFILE_DMEM_FIRST 0x400000
/* The game draws each eye into a texture of its own, as the agent saw (core/unity_learn.h, written by the payload) */
#define PROFILE_EYE_TEXTURES 0x800000
u32 vr_profile(void);

struct size_align {
  u64 size, align;
};

#define CMD_QUIT 1
#define CMD_RESOLVE 2 /* injector: resolve every import slot that is still zero */
#define CMD_STUB 5    /* injector: unbound imports of modules cmd_arg[0..3] -> unbound_stub */
#define CMD_OVERRIDE 6 /* injector: module cmd_arg[0]'s import of NID (char *)cmd_arg[1] -> cmd_arg[2];
                          cmd_arg[3] != 0: the module whose code holds that address instead */
#define CMD_STAGE 7 /* injector: copy PS5 lib cmd_arg[0] (0-3, 4 = libSceVrHand) into the game's
                     * sandbox as /tgovr/<name>; cmd_arg[1] = 1 deletes it */
#define CMD_SAVE_IPD 8 /* injector: keep cmd_arg[0] (micrometres) for the next start */
#define CMD_NOTIFY 9 /* injector: show (char *)cmd_arg[0] as a PS5 notification */
#define CMD_MODEL 10 /* injector: libSceVrHand model cmd_arg[0] into cmd_arg[1] (cmd_arg[2] bytes);
                      * answer in cmd_arg[3]: bytes, -1 not read, -2 buffer too small */
#define CMD_CAMERA 11 /* injector: cmd_arg[0] = 1: let the game open the headset cameras (raise its
                       * credentials), 0: its own back; answer in cmd_arg[0] */
#define CMD_TRACE 12 /* injector: module cmd_arg[0]'s imports from the libraries whose letters are in
                      * (char *)cmd_arg[1] -> the trampolines of struct trace_table cmd_arg[2], each
                      * NID's bound address kept in it; answer (imports pointed) in cmd_arg[0] */
#define TRACE_MAX 32
struct trace_table {
  u32 n, pad;
  struct {
    char nid[16];
    u64 orig, tramp;
  } e[TRACE_MAX];
};
int agent_request(u32 cmd);
/* A request with its arguments; one at a time (the hand thread asks while others may). k < 4:
 * cmd_arg[k] afterwards into *out. 0 = answered within wait_ms. */
int agent_call(u32 cmd, u64 a0, u64 a1, u64 a2, u64 a3, u32 wait_ms, u32 k, u64 *out);

/* Imports: one function pointer per entry of imports.def. */
#define IMP(ret, name, args) extern ret(*name) args;
#include "imports.inc"
#undef IMP

void agent_log(const char *fmt, ...);
int agent_vsnprintf(char *out, size_t n, const char *fmt, __builtin_va_list ap);
int agent_snprintf(char *out, size_t n, const char *fmt, ...);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);

extern struct agent_shared g_shared;
extern struct agent_gcn g_gcn;

#define LOG(...) agent_log(__VA_ARGS__)
