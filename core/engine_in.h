/* What the payload found in a game's engine (engine_rate.h) and hands to the agent, which uses it while the game runs
 * (ps4/agent/engine.c): addresses in the game, 0 where there is nothing.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

/* Unreal 4's console variables: IConsoleManager and the slots of the functions used (engine_rate.h) */
struct er_console {
  uint64_t manager;  /* the static that holds IConsoleManager's object */
  uint32_t find;     /* its FindConsoleVariable(name) */
  uint32_t as_int, as_float; /* IConsoleVariable's: where its value is (the game thread's, then the render thread's) */
  uint32_t set, get_int, get_float; /* Set(text, who), GetInt(), GetFloat() */
  uint32_t seen;     /* how many places agreed on `find` */
  uint32_t pad;
};
#define ER_SET_BY_CONSOLE 0x09000000u /* the highest "who": nothing the game sets afterwards takes its place */

/* the script functions of UnityEngine.QualitySettings the Graphics settings use (engine_gfx.h GX_UNITY_TABLE) */
enum { GXU_SHADOWS, GXU_SHADOWRES, GXU_CASCADES, GXU_SHADOWFAR, GXU_PROBES, GXU_LODBIAS, GXU_ANISO, GXU_N };

struct engine_in {
  uint32_t size;       /* sizeof: 0 or another = a payload of another version, nothing used */
  uint32_t sequence;   /* the frame sequence written into Unreal's PS VR plugin (90 or 120), 0 = its own */
  struct er_console con;
  uint64_t unity_change, unity_rate; /* PlayStationVR.ChangeOutputModeHMD(fps), GetTargetFrameRate() */
  struct { uint64_t get, set; } unity_gfx[GXU_N]; /* both or neither */
  uint64_t unity_limits; /* Texture.SetGlobalAnisotropicFilteringLimits(at least, at most) */
};
