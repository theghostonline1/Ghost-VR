/* The game's Graphics settings, set in its own engine while it runs: what each one is in Unreal 4 and in Unity is
 * core/engine_gfx.h, where the engine keeps them core/engine_rate.h (found by the payload, handed over in g_engine_in).
 *
 *  - On the game's own main thread, where both engines expect it: the thread the game began on (agent_boot), seen again
 *    in a call games make every frame (sceSystemServiceGetStatus, the pad). A game whose first thread makes neither:
 *    the one that asks for the status, then the one that reads the pad.
 *  - Ten times a second at most, and only once the game is in VR, where the settings are on trial (vrset_file.h). The
 *    two rows marked EARLY are from its start on: the payload puts those on trial itself.
 *  - Nothing set: nothing looked up, nothing called.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "engine_gfx.h"

#define GX_EVERY_US 100000u
#define GX_SETTLED 60       /* frames in VR before the first change: the game's own values are in by then */
#define GX_LOOKS 12         /* for a variable that isn't there (yet): so many times, 2 s apart */

static struct {
  u64 first;                /* the thread the game began on */
  u64 thread, seen;         /* whose calls count, and its last one */
  volatile u32 busy;
  u64 next;
  int engine, known;
  struct {
    u64 var, again;
    u8 looks;
    gx_switch s;
  } u[GX_UNREAL_N];
  gx_switch n[GX_UNITY_N];
  float once;               /* "Picture size" as it was at the first picture in VR */
  int once_known, limits;
  u32 said;
} g_gx;

void graphics_boot(void) { g_gx.first = (u64)scePthreadSelf(); }

/* a number for the log */
static const char *num(float v, char out[24]) {
  u16 wide[24];
  const int n = gx_text(wide, v);
  for (int i = 0; i <= n; i++)
    out[i] = (char)wide[i];
  return out;
}

static float gx_setting(int id, int how) {
  if (!(how & GX_ONCE))
    return setting(id);
  if (!g_gx.once_known)
    g_gx.once = setting(id), g_gx.once_known = 1;
  return g_gx.once;
}

/* ---------------------------------------------------------------- Unreal 4 */
static float cvar_is(u64 var) {
  u64 *vt = object_table(var);
  return vt ? ((float (*)(u64))vt[g_engine_in.con.get_float / 8])(var) : 0;
}

static void unreal_step(u64 now, int in_vr) {
  int density = 0;
  for (int i = 0; i < GX_UNREAL_N; i++) {
    const gx_unreal_row *r = &gx_unreal_rows[i];
    if (!in_vr && !(r->how & GX_EARLY))
      continue;
    /* Unreal from 4.19 on sizes a headset's pictures by the first of these two, before by the second */
    if (r->id == VRSET_DRAWN && density)
      continue;
    const float x = gx_setting(r->id, r->how), def = vrset_defs[r->id].def;
    if (x == def && !g_gx.u[i].s.ours)
      continue;
    if (!g_gx.u[i].var) {
      if (g_gx.u[i].looks >= GX_LOOKS || now < g_gx.u[i].again)
        continue;
      g_gx.u[i].again = now + 2000000, g_gx.u[i].looks++;
      g_gx.u[i].var = cvar_find(r->name);
      if (!g_gx.u[i].var) {
        if (g_gx.u[i].looks == GX_LOOKS)
          LOG_FIRST(g_gx.said, 60, "graphics: this Unreal has no %s", r->name);
        continue;
      }
    }
    density |= r->id == VRSET_DRAWN;
    const u64 var = g_gx.u[i].var;
    gx_switch *s = &g_gx.u[i].s;
    const float is = cvar_is(var);
    float to;
    if (!gx_follow(s, r->how, r->v, x, def, is, &to)) {
      if (s->left == 1)
        s->left = 2, LOG("graphics: %s left to the game, which keeps setting it", r->name);
      continue;
    }
    u16 text[24];
    u64 *vt = object_table(var);
    gx_text(text, to);
    ((void (*)(u64, const u16 *, u32))vt[g_engine_in.con.set / 8])(var, text, ER_SET_BY_CONSOLE);
    const float got = cvar_is(var);
    const int took = gx_wrote(s, to, got, gx_want(r->how, r->v, x, def, s->own) == GX_KEEP);
    char a[24], b[24], c[24];
    LOG_FIRST(g_gx.said, 60, "graphics: %s %s -> %s%s%s", r->name, num(is, a), num(to, b), took ? "" : ", but it says ",
              took ? "" : num(got, c));
    if (s->left == 1)
      s->left = 2, LOG("graphics: %s won't take it: left alone", r->name);
  }
}

/* ---------------------------------------------------------------- Unity */
static float unity_is(const gx_unity_row *r) {
  const u64 get = g_engine_in.unity_gfx[r->fn].get;
  if (r->real)
    return ((float (*)(void))get)();
  const int v = ((int (*)(void))get)();
  return (float)(r->fn == GXU_PROBES ? v & 0xff : v); /* a bool: the rest of eax is anything */
}

static void unity_step(int in_vr) {
  for (int i = 0; i < GX_UNITY_N; i++) {
    const gx_unity_row *r = &gx_unity_rows[i];
    const u64 set = g_engine_in.unity_gfx[r->fn].set;
    gx_switch *s = &g_gx.n[i];
    if (!set || (!in_vr && !(r->how & GX_EARLY)))
      continue;
    const float x = setting(r->id), def = vrset_defs[r->id].def;
    if (x == def && !s->ours)
      continue;
    const float is = unity_is(r);
    float to;
    if (gx_follow(s, r->how, r->v, x, def, is, &to)) {
      if (r->real)
        ((void (*)(float))set)(to);
      else
        ((void (*)(int))set)((int)to);
      const float got = unity_is(r);
      const int took = gx_wrote(s, to, got, gx_want(r->how, r->v, x, def, s->own) == GX_KEEP);
      char a[24], b[24], c[24];
      LOG_FIRST(g_gx.said, 60, "graphics: Unity's %s %s -> %s%s%s", r->name, num(is, a), num(to, b),
                took ? "" : ", but it says ", took ? "" : num(got, c));
      if (r->id == VRSET_FILTERING)
        g_gx.limits = 0; /* Unity sets limits of its own with it */
    }
    if (s->left == 1)
      s->left = 2, LOG("graphics: Unity's %s left to the game", r->name);
    if (r->id == VRSET_FILTERING && g_engine_in.unity_limits && g_gx.limits != (int)x + 1) {
      const int at = x < 0.5f ? -1 : x < 1.5f ? 4 : x < 2.5f ? 8 : 16; /* -1: Unity's own */
      ((void (*)(int, int))g_engine_in.unity_limits)(at, at);
      LOG_FIRST(g_gx.said, 60, "graphics: Unity's anisotropic limits -> %d", at);
      g_gx.limits = (int)x + 1;
    }
  }
}

/* From the hooks of calls a game makes every frame, after the call itself. `status`: sceSystemServiceGetStatus. */
void graphics_tick(int status) {
  if (!g_gx.known) {
    g_gx.engine = g_astro.on ? GX_NONE : gx_engine(&g_engine_in);
    g_gx.known = 1;
  }
  if (g_gx.engine == GX_NONE)
    return;
  const u64 now = now_us(), self = (u64)scePthreadSelf();
  if (self != g_gx.thread && self != g_gx.first) {
    if (!g_gx.seen)
      g_gx.seen = now; /* the first thread has that long to show itself */
    if (now - g_gx.seen < (status ? 3000000u : 6000000u))
      return;
  }
  g_gx.thread = self;
  g_gx.seen = now;
  if (now < g_gx.next || __atomic_exchange_n(&g_gx.busy, 1, __ATOMIC_ACQUIRE))
    return;
  g_gx.next = now + GX_EVERY_US;
  const int in_vr = g_vr.vr_active && g_vr.frames_in > GX_SETTLED;
  if (g_gx.engine == GX_UNREAL)
    unreal_step(now, in_vr);
  else
    unity_step(in_vr);
  __atomic_store_n(&g_gx.busy, 0, __ATOMIC_RELEASE);
}

/* for the menu (menu.c): whether it has the page Graphics, and what is on it */
int graphics_engine(void) { return g_astro.on ? GX_NONE : gx_engine(&g_engine_in); }
