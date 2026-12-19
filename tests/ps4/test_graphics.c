// SPDX-License-Identifier: GPL-3.0-or-later
// The Graphics settings in a PS4 game: the agent's own graphics.c and engine.c against a stand-in of each engine.
//  - Unreal: an IConsoleManager with the slots of the real ones (test_engine_rate.c), variables that are ints, floats and
//    references, and Unreal's rule for who may set one (a lower priority than the last one's is refused)
//  - Unity: QualitySettings' functions, its quality levels that put all of them back
// Each setting's value, back to the game's own, a game that sets its own again, one that fights, one that refuses; nothing
// before VR but what counts from the start; on the game's main thread only.
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define EXPECT(cond, ...) do { if (cond) printf("ok   "); else printf("FAIL "), fails++; printf(__VA_ARGS__); printf("\n"); } while (0)
static char g_said[65536];
static int g_lines;
void agent_log(const char *fmt, ...) {
  va_list ap;
  char line[512];
  va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  g_lines++;
  if (strlen(g_said) + strlen(line) + 2 < sizeof g_said)
    strcat(strcat(g_said, line), "\n");
}
static u64 g_clock = 50000000, g_self = 7;
static u64 time_stub(void) { return g_clock; }
static int usleep_stub(u32 us) { g_clock += us; return 0; }
static void *self_stub(void) { return (void *)g_self; }
int (*sceKernelUsleep)(u32) = (int (*)(u32))usleep_stub;
u64 (*sceKernelGetProcessTime)(void) = time_stub;
void *(*scePthreadSelf)(void) = self_stub;
struct vr_state g_vr;
struct agent_header tgovr_hdr;
struct agent_shared g_shared;
struct astro_cfg g_astro;
vrset_live g_vrset;
u64 gen1_refresh_us(void) { return 0; }

#include "engine.c"
#include "graphics.c"
#include "vrmenu.h"

/* ---------------------------------------------------------------- a stand-in Unreal */
enum { INT, FLOAT, REF };
struct var {
  u64 *vt;
  const char *name;
  int kind;
  float v;
  u32 by;       /* who set it last: the priority */
  int sets, stuck, on_wrong_thread;
};
static u64 g_var_vt[32], g_con_vt[40];
static int g_finds, g_sets;
static float from_text(const u16 *t) {
  char a[32];
  int n = 0;
  for (; t[n] && n < 31; n++)
    a[n] = (char)t[n];
  a[n] = 0;
  return strtof(a, 0);
}
static void var_set(struct var *v, const u16 *text, u32 by) {
  g_sets++, v->sets++;
  v->on_wrong_thread |= g_self != 7;
  if (by < v->by || v->stuck)
    return;
  v->by = by;
  v->v = v->kind == INT ? (float)(int)from_text(text) : from_text(text);
}
static float var_float(struct var *v) { return v->v; }
static int var_int(struct var *v) { return (int)v->v; }
static void *var_none(struct var *v) { (void)v; return 0; } /* AsVariableInt and AsVariableFloat of a reference */
static struct var g_vars[40];
static int g_nvars;
static struct var *cv(const char *name) {
  for (int i = 0; i < g_nvars; i++)
    if (!strcmp(g_vars[i].name, name))
      return &g_vars[i];
  return 0;
}
static struct var *con_find(void *con, const u16 *name, int track) {
  (void)con, (void)track;
  char a[80];
  int n = 0;
  for (; name[n] && n < 79; n++)
    a[n] = (char)name[n];
  a[n] = 0;
  g_finds++;
  return cv(a);
}
static void add(const char *name, int kind, float v) {
  g_vars[g_nvars++] = (struct var){g_var_vt, name, kind, v, 0x08000000};
}
static struct { u64 *vt; } g_con = {g_con_vt};
static u64 g_con_static;

static void fresh(void) {
  memset(&g_gx, 0, sizeof g_gx);
  memset(&g_engine_in, 0, sizeof g_engine_in);
  vrset_defaults(g_vrset.v);
  g_vrset.n = VRSET_N;
  g_vr.vr_active = 1, g_vr.frames_in = 1000;
  g_self = 7;
  graphics_boot();
  g_finds = g_sets = g_lines = 0, g_said[0] = 0;
  g_clock += 60000000;
}
/* 4.14's or 4.20's variables, as a game leaves them */
static void unreal(int later) {
  fresh();
  g_nvars = 0;
  memset(g_vars, 0, sizeof g_vars);
  add("r.ShadowQuality", INT, 4), add("r.Shadow.MaxResolution", INT, 1536), add("r.Shadow.CSM.MaxCascades", INT, 4);
  add("r.Shadow.RadiusThreshold", FLOAT, 0.02f), add("r.CapsuleShadows", INT, 1), add("r.Shadow.DistanceScale", FLOAT, 0.8f);
  add("r.AmbientOcclusionLevels", INT, 2), add("r.AmbientOcclusionMaxQuality", FLOAT, 70), add("r.DistanceFieldAO", INT, 1);
  add("r.SSR.Quality", INT, 2), add("r.ViewDistanceScale", FLOAT, 1), add("foliage.LODDistanceScale", FLOAT, 1.2f);
  add("r.StaticMeshLODDistanceScale", FLOAT, 1), add("r.MaxAnisotropy", INT, 4), add("r.MipMapLODBias", FLOAT, 0);
  add("r.ScreenPercentage", FLOAT, 120), add("r.BloomQuality", INT, 4), add("r.LightShaftQuality", INT, 1);
  add("r.MotionBlurQuality", INT, 3), add("r.DepthOfFieldQuality", INT, 2), add("r.SceneColorFringeQuality", INT, 1);
  add("r.SceneColorFringe.Max", FLOAT, -1), add("r.LensFlareQuality", INT, 2), add("r.Tonemapper.Quality", INT, 5);
  add("gc.TimeBetweenPurgingPendingKillObjects", REF, 60);
  if (later)
    add("r.Shadow.MaxCSMResolution", INT, 2048), add("r.VolumetricFog", INT, 1), add("r.VolumetricFog.GridPixelSize", INT, 8),
        add("r.VolumetricFog.GridSizeZ", INT, 128), add("vr.PixelDensity", FLOAT, 1.1f);
  g_con_static = (u64)&g_con;
  g_engine_in.size = sizeof g_engine_in;
  g_engine_in.con = (struct er_console){.manager = (u64)&g_con_static, .find = later ? 0x90 : 0x88, .as_int = later ? 0x40 : 0x38,
                                        .as_float = later ? 0x48 : 0x40, .set = later ? 0x68 : 0x60, .get_int = later ? 0x70 : 0x68,
                                        .get_float = later ? 0x78 : 0x70};
  memset(g_var_vt, 0, sizeof g_var_vt), memset(g_con_vt, 0, sizeof g_con_vt);
  g_con_vt[g_engine_in.con.find / 8] = (u64)con_find;
  g_var_vt[g_engine_in.con.as_int / 8] = g_var_vt[g_engine_in.con.as_float / 8] = (u64)var_none;
  g_var_vt[g_engine_in.con.set / 8] = (u64)var_set, g_var_vt[g_engine_in.con.get_int / 8] = (u64)var_int;
  g_var_vt[g_engine_in.con.get_float / 8] = (u64)var_float;
}
static void run(float seconds) {
  for (int i = 0; i < (int)(seconds * 60); i++)
    g_clock += 16667, graphics_tick(1), graphics_tick(0);
}
static int is(const char *name, float want) {
  struct var *v = cv(name);
  const int ok = v ? fabsf(v->v - want) < 1e-3f : 0;
  if (!ok)
    printf("     %s is %g, not %g\n", name, v ? v->v : -9999, want);
  return ok;
}

/* ---------------------------------------------------------------- a stand-in Unity */
static struct { int shadows, res, cascades, probes, aniso, lo, hi, limits; float far, lod; int sets; } U;
static int u_shadows(void) { return U.shadows; }
static void u_set_shadows(int v) { U.shadows = v, U.sets++; }
static int u_res(void) { return U.res; }
static void u_set_res(int v) { U.res = v, U.sets++; }
static int u_cas(void) { return U.cascades; }
static void u_set_cas(int v) { U.cascades = v == 1 ? 1 : v < 4 ? 2 : 4, U.sets++; }
static float u_far(void) { return U.far; }
static void u_set_far(float v) { U.far = v, U.sets++; }
static int u_probes(void) { return (int)0xabcdef00 | U.probes; } /* a bool in al, the rest anything */
static void u_set_probes(int v) { U.probes = v & 1, U.sets++; }
static float u_lod(void) { return U.lod; }
static void u_set_lod(float v) { U.lod = v, U.sets++; }
static int u_aniso(void) { return U.aniso; }
static void u_set_aniso(int v) { U.aniso = v, U.sets++, U.lo = U.hi = -1; }
static void u_limits(int lo, int hi) { U.lo = lo, U.hi = hi, U.limits++; }
static void u_level(void) { U.shadows = 2, U.res = 2, U.cascades = 2, U.far = 40, U.probes = 1, U.lod = 1.5f, U.aniso = 1, U.lo = U.hi = -1; }
static void unity(void) {
  fresh();
  memset(&U, 0, sizeof U);
  u_level();
  g_engine_in.size = sizeof g_engine_in;
#define FN(i, n) g_engine_in.unity_gfx[i].get = (u64)u_##n, g_engine_in.unity_gfx[i].set = (u64)u_set_##n
  FN(GXU_SHADOWS, shadows), FN(GXU_SHADOWRES, res), FN(GXU_CASCADES, cas), FN(GXU_SHADOWFAR, far), FN(GXU_PROBES, probes);
  FN(GXU_LODBIAS, lod), FN(GXU_ANISO, aniso);
  g_engine_in.unity_limits = (u64)u_limits;
}

int main(void) {
  /* -- nothing to do */
  unreal(0);
  run(10);
  EXPECT(!g_finds && !g_sets && !g_lines, "nothing set: nothing looked up, nothing set, nothing said");
  fresh();
  g_vrset.v[VRSET_SHADOWS] = 1;
  run(2);
  EXPECT(graphics_engine() == GX_NONE && !g_lines, "a game of another engine: nothing");
  unreal(0);
  g_engine_in.size--;
  g_vrset.v[VRSET_SHADOWS] = 1;
  run(2);
  EXPECT(!g_finds, "a payload of another version: nothing");

  /* -- every choice of every setting, in 4.14 and 4.20 */
  for (int later = 0; later < 2; later++) {
    int ok = 1, rows = 0;
    for (int id = 0; id < VRSET_N; id++) {
      if (!gx_in(GX_UNREAL, id) || !(vrset_defs[id].sides & VRSET_PS4))
        continue;
      float x;
      const char *w;
      int wn;
      for (int c = 1; vrm_choice(&vrset_defs[id], c, &x, &w, &wn); c++) {
        unreal(later);
        struct var before[40];
        memcpy(before, g_vars, sizeof before);
        g_vrset.v[id] = x;
        run(1);
        for (int i = 0; i < g_nvars; i++) {
          float want = before[i].v;
          for (int r = 0; r < GX_UNREAL_N; r++) {
            const gx_unreal_row *row = &gx_unreal_rows[r];
            if (row->id != id || strcmp(row->name, g_vars[i].name) || (id == VRSET_DRAWN && later && !strcmp(row->name, "r.ScreenPercentage")))
              continue;
            const float to = gx_want(row->how, row->v, x, vrset_defs[id].def, before[i].v);
            want = to == GX_KEEP ? want : to, rows++;
          }
          if (fabsf(g_vars[i].v - want) > 1e-3f)
            ok = 0, printf("     %s %.*s: %s is %g, not %g\n", vrset_defs[id].key, wn, w, g_vars[i].name, g_vars[i].v, want);
          ok &= !g_vars[i].on_wrong_thread;
        }
        g_vrset.v[id] = vrset_defs[id].def;
        run(1);
        for (int i = 0; i < g_nvars; i++)
          if (fabsf(g_vars[i].v - before[i].v) > 1e-3f && id != VRSET_DRAWN)
            ok = 0, printf("     %s back: %s is %g, was %g\n", vrset_defs[id].key, g_vars[i].name, g_vars[i].v, before[i].v);
      }
    }
    EXPECT(ok && rows > 40, "Unreal %s: every choice sets what the table says (%d values), nothing else, and goes back", later ? "4.20" : "4.14", rows);
  }
  unreal(0);
  g_vrset.v[VRSET_SHADOWS] = 1, g_vrset.v[VRSET_DETAIL] = 2, g_vrset.v[VRSET_CLEANUP] = 5, g_vrset.v[VRSET_LENS] = 1;
  run(1);
  EXPECT(is("r.ShadowQuality", 0) && is("r.CapsuleShadows", 0) && is("r.Shadow.MaxResolution", 1536) && is("r.ViewDistanceScale", 2) && is("foliage.LODDistanceScale", 2.4f) &&
             is("r.StaticMeshLODDistanceScale", 0.5f) && is("gc.TimeBetweenPurgingPendingKillObjects", 300) && is("r.Tonemapper.Quality", 1) && is("r.SceneColorFringe.Max", 0),
         "shadows off, detail twice as far, clean-up every 5 minutes, lens effects off: by hand");
  {
    const int sets = g_sets;
    run(20);
    EXPECT(g_sets == sets, "set once, then left alone (%d)", g_sets - sets);
  }
  /* -- the game sets its own */
  g_vrset.v[VRSET_LENS] = 0;
  run(1);
  cv("r.ViewDistanceScale")->v = 0.6f, cv("r.ShadowQuality")->v = 3;
  run(1);
  EXPECT(is("r.ViewDistanceScale", 1.2f) && is("r.ShadowQuality", 0) && is("r.SceneColorFringe.Max", -1), "a level with values of its own: ours from those");
  g_vrset.v[VRSET_SHADOWS] = 0, g_vrset.v[VRSET_DETAIL] = 1;
  run(1);
  EXPECT(is("r.ViewDistanceScale", 0.6f) && is("r.ShadowQuality", 3) && is("r.CapsuleShadows", 1), "and back to those");
  unreal(0);
  g_vrset.v[VRSET_BLOOM] = 1;
  for (int i = 0; i < 1200; i++)
    cv("r.BloomQuality")->v = 4, run(0.2f);
  EXPECT(cv("r.BloomQuality")->sets == 40 && strstr(g_said, "left to the game"), "a game that sets it every frame: left to it after 40 (%d)", cv("r.BloomQuality")->sets);
  unreal(0);
  cv("r.SSR.Quality")->stuck = 1;
  g_vrset.v[VRSET_REFLECTIONS] = 1;
  run(10);
  EXPECT(cv("r.SSR.Quality")->sets == 3 && strstr(g_said, "won't take it"), "one that won't take it: three tries (%d)", cv("r.SSR.Quality")->sets);
  /* -- one the game makes later, one it never has */
  unreal(0);
  g_vrset.v[VRSET_FOG] = 2, g_vrset.v[VRSET_SHADOWS] = 2;
  cv("r.ShadowQuality")->name = "not yet";
  run(5);
  g_vars[0].name = "r.ShadowQuality";
  run(3);
  EXPECT(is("r.ShadowQuality", 2), "a variable made later is found then");
  run(60);
  const int finds = g_finds;
  run(60);
  EXPECT(g_finds == finds && strstr(g_said, "this Unreal has no r.VolumetricFog.GridSizeZ"), "one this Unreal doesn't have: 12 looks, then no more");

  /* -- when */
  unreal(0);
  g_vr.vr_active = 0, g_vr.frames_in = 0;
  g_vrset.v[VRSET_SHADOWS] = 2, g_vrset.v[VRSET_FILTERING] = 4, g_vrset.v[VRSET_DRAWN] = 1.4f;
  run(5);
  EXPECT(is("r.MaxAnisotropy", 16) && is("r.MipMapLODBias", -0.5f) && is("r.ShadowQuality", 4) && is("r.ScreenPercentage", 120) && g_sets == 2, "before VR: only what counts from the start");
  g_vr.vr_active = 1, g_vr.frames_in = 30;
  run(1);
  EXPECT(g_sets == 2, "the first pictures in VR: not yet");
  g_vr.frames_in = 100;
  run(1);
  EXPECT(is("r.ShadowQuality", 2) && is("r.ScreenPercentage", 168), "then the rest: the picture size 120 x 1.4 = 168");
  g_vrset.v[VRSET_DRAWN] = 0.7f;
  run(1);
  EXPECT(is("r.ScreenPercentage", 168), "another picture size: from the next start");
  unreal(1);
  g_vrset.v[VRSET_DRAWN] = 0.7f;
  run(1);
  EXPECT(is("vr.PixelDensity", 0.77f) && is("r.ScreenPercentage", 120), "4.20: the picture size through vr.PixelDensity alone");
  cv("r.ShadowQuality")->v = 4;
  {
    int most = 0;
    for (int s = 0; s < 5; s++) { /* a value the player turns through fast */
      const int was = g_sets;
      for (int i = 0; i < 60; i++)
        g_vrset.v[VRSET_SHADOWS] = (float)(1 + i / 5 % 2), g_clock += 16667, graphics_tick(1);
      most = g_sets - was > most ? g_sets - was : most;
    }
    EXPECT(most <= 10 * 6, "at most ten looks a second (%d values in one)", most);
  }

  /* -- on which thread */
  unreal(0);
  g_vrset.v[VRSET_SHADOWS] = 1;
  for (int i = 0; i < 600; i++)
    g_clock += 16667, g_self = 9, graphics_tick(1), g_self = 11, graphics_tick(0), g_self = 7, i % 30 ? (void)0 : graphics_tick(0);
  EXPECT(is("r.ShadowQuality", 0) && !cv("r.ShadowQuality")->on_wrong_thread, "the first thread makes one of the calls: only there");
  unreal(0);
  g_vrset.v[VRSET_SHADOWS] = 1;
  int early = 0;
  for (int i = 0; i < 600; i++) {
    g_clock += 16667, g_self = 11, graphics_tick(0), g_self = 9, graphics_tick(1);
    early |= i < 170 && g_sets;
  }
  EXPECT(is("r.ShadowQuality", 0) && !early && g_gx.thread == 9, "it makes neither: after 3 s the one that asks for the system's status");
  g_vrset.v[VRSET_SHADOWS] = 2;
  for (int i = 0; i < 600; i++)
    g_clock += 16667, g_self = 11, graphics_tick(0);
  EXPECT(is("r.ShadowQuality", 2) && g_gx.thread == 11, "that one gone: the one that reads the pad");

  /* -- Unity */
  unity();
  run(5);
  EXPECT(graphics_engine() == GX_UNITY && !U.sets && !U.limits, "Unity, nothing set: nothing");
  g_vrset.v[VRSET_SHADOWS] = 1;
  run(1);
  EXPECT(U.shadows == 0 && U.res == 2, "Unity: shadows off");
  g_vrset.v[VRSET_SHADOWS] = 5;
  run(1);
  EXPECT(U.shadows == 2 && U.res == 3 && U.cascades == 4, "Unity: the highest");
  g_vrset.v[VRSET_SHADOWFAR] = 0.5f, g_vrset.v[VRSET_DETAIL] = 0.8f, g_vrset.v[VRSET_REFLECTIONS] = 1, g_vrset.v[VRSET_FILTERING] = 2;
  run(1);
  EXPECT(U.far == 20 && fabsf(U.lod - 1.2f) < 1e-5f && !U.probes && U.aniso == 2 && U.lo == 8 && U.hi == 8, "Unity: shadows half as far, less far detail, no live reflections, 8x");
  {
    const int sets = U.sets, limits = U.limits;
    run(20);
    EXPECT(U.sets == sets && U.limits == limits, "set once, then left alone");
  }
  u_level(), U.far = 60;
  run(1);
  EXPECT(U.res == 3 && U.far == 30 && U.aniso == 2 && U.lo == 8, "the game picks a quality level: ours on top of its values");
  for (int i = 0; i < VRSET_N; i++)
    g_vrset.v[i] = vrset_defs[i].def;
  run(1);
  EXPECT(U.shadows == 2 && U.res == 2 && U.cascades == 2 && U.far == 60 && U.lod == 1.5f && U.probes == 1 && U.aniso == 1, "and all of the game's own again");
  unity();
  g_engine_in.unity_gfx[GXU_CASCADES].set = 0;
  g_vr.vr_active = 0;
  g_vrset.v[VRSET_FILTERING] = 3, g_vrset.v[VRSET_SHADOWS] = 2;
  run(1);
  EXPECT(U.aniso == 2 && U.lo == 16 && U.shadows == 2, "before VR: only the filtering, 16x");
  g_vr.vr_active = 1;
  run(1);
  EXPECT(U.shadows == 1 && U.res == 0 && U.cascades == 2, "a function this Unity doesn't have is left out");
  g_astro.on = 1;
  g_gx.known = 0;
  EXPECT(graphics_engine() == GX_NONE, "Astro Bot with its own extras: those");
  printf("%s: test_graphics\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
