/* The performance view for PS4 PS VR games (core/perf.h, the same one PS5XR shows: pc/ps5xr/runtime/src/xr_perf.c): the
 * game's frames as it hands them over, the pictures the headset showed, and the GPU time of our own passes. Its panel is
 * drawn by menu.c, which has the memory and the place in the compositor for it.
 *
 * The console's sensors are read by the payload, a process of its own (payload/sensors.c): it writes them into
 * g_perf_in while g_perf_want says the player looks at them. What the game's own GPU work takes isn't known here: the
 * game hands its command buffers to the PS4 driver itself.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "perf.h"

__attribute__((used)) prf_live g_perf_in;       /* from the payload */
__attribute__((used)) volatile u32 g_perf_want; /* to it: the sensors are on view */

static struct {
  perf_meter m;
  int started, level, fresh;
  u32 last_w;       /* g_vr.frame_w of the frame before */
  u64 last_us;
  u32 ours_us;      /* this frame's passes so far */
  int game_w, game_h, out_w, out_h;
  prf_turn turn;
  int turned;
  char strip[64];
  u64 said_us;
} g_p;

/* A read of a Sense controller: is it held upside down? */
void perf_sense(int side, const struct sense_state *s) {
  g_p.turned = prf_turned(&g_p.turn, side & 1, s->connected && !s->intercepted, s->rot, now_us());
}

/* a pass of ours on the GPU took this long (compose.c: submit to done; filter.c: the GPU's own clock) */
void perf_ours(u32 us) { g_p.ours_us += us; }

/* pictures made between the game's (made.c) */
void perf_made(u32 pictures) { prf_made(&g_p.m, pictures); }

/* what the game drew for an eye (its part of the texture, not the texture) and what went out, once composed */
void perf_sizes(const struct vr_frame *f, u32 w, u32 h) {
  const struct vr_layer *b = &f->layer[0];
  struct eye_window e = {.w = tsharp_width(b->tsharp[0]), .h = tsharp_height(b->tsharp[0])};
  if (b->kind != LAYER_SCREEN)
    vr_eye_window(b, 0, &e);
  g_p.game_w = (int)e.w, g_p.game_h = (int)e.h;
  g_p.out_w = (int)w, g_p.out_h = (int)h;
}

int perf_level(void) { return g_p.level; }
const char *perf_strip(void) { return g_p.strip; }
int perf_new(void) { return g_p.fresh; }
int perf_draw(u8 *px, int pitch) {
  g_p.fresh = 0;
  return prf_draw(&g_p.m.out, g_p.level, px, pitch);
}
/* the compositor can't show it: not asked for again in this run */
void perf_give_up(void) { g_p.level = 0, g_p.started = -1, g_perf_want = 0, g_p.strip[0] = 0; }

/* Once a frame on the VR thread; w = the game's frame count with this one, at = when the game handed it over. */
void perf_frame(u32 w, u64 at) {
  if (g_p.started < 0)
    return;
  if (!g_p.started) {
    prf_start(&g_p.m);
    g_p.started = 1, g_p.last_w = w - 1;
  }
  /* frames the VR thread never saw (the game was faster) count too, spread over the time since */
  u32 n = w - g_p.last_w;
  if (n > 1 && n < 16 && at > g_p.last_us)
    for (u32 i = 1; i < n; i++)
      prf_frame(&g_p.m, g_p.last_us + (at - g_p.last_us) * i / n);
  prf_frame(&g_p.m, at);
  g_p.last_w = w, g_p.last_us = at;
  if (g_p.ours_us)
    prf_our_gpu(&g_p.m, (float)g_p.ours_us * 0.001f), g_p.ours_us = 0;
  u32 refreshes, shown, again;
  gen1_flip_counts(&refreshes, &shown, &again);
  prf_shown(&g_p.m, shown);
  int was = g_p.level;
  g_p.level = prf_level(setting(VRSET_PERF), (int)g_perf_in.everywhere, g_p.turned);
  g_perf_want = g_p.level == PRF_ALL;
  if (g_p.level != was) {
    LOG("performance view: %s", g_p.level == PRF_ALL ? "everything" : g_p.level ? "frames a second" : "off");
    g_p.fresh = 1;
  }
  u64 now = now_us();
  if (prf_read(&g_p.m, now, (float)g_vr.refresh_hz)) {
    prf_numbers *o = &g_p.m.out;
    o->game_w = g_p.game_w, o->game_h = g_p.game_h, o->out_w = g_p.out_w, o->out_h = g_p.out_h;
    o->sense = g_perf_in.sense;
    g_p.fresh = 1;
    if (g_p.level)
      prf_strip(o, g_p.strip);
    /* once a minute, with or without the view: a report says how it ran */
    if (!g_p.said_us)
      g_p.said_us = now;
    if (now - g_p.said_us >= 60000000) {
      g_p.said_us = now;
      LOG("performance: %u fps, 1%% low %u, %u shown of %u Hz; our GPU time %u us", (u32)(o->real + 0.5f), (u32)(o->low + 0.5f),
          (u32)(o->shown + 0.5f), g_vr.refresh_hz, o->gpu_ours > 0 ? (u32)(o->gpu_ours * 1000.0f) : 0);
    }
  }
  if (!g_p.level)
    g_p.strip[0] = 0;
}
