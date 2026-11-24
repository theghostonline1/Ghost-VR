// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's eye-picture filter (ps4/agent/filter.c: sharpen and FXAA for every PS VR game, from AstroBotVR2 pull
// request 19) on TGOVR's frames: a simulated GPU queue runs each command buffer's label writes and counts its
// dispatches. Off by default (no memory taken, nothing submitted); two eye pictures get a copy and a filter
// each (4 dispatches); one texture both eyes share is filtered once (2); a flat 2D frame and a frame whose
// eye pictures don't match the copy are left alone; the drawn part is clamped to the picture.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "agent.h"
#include "vr2.h"

static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

void agent_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  printf("  log: ");
  vprintf(fmt, ap);
  printf("\n");
  va_end(ap);
}
static u64 g_clock = 1000;
static u64 clock_stub(void) { return g_clock += 10; }
static int usleep_stub(u32 us) { g_clock += us; return 0; }
u64 (*sceKernelGetProcessTime)(void) = clock_stub;
int (*sceKernelUsleep)(u32) = usleep_stub;
static int g_allocs;
void *vr2_dalloc(size_t size, size_t align) {
  void *p = 0;
  g_allocs++;
  return posix_memalign(&p, align, size) == 0 ? memset(p, 0, size) : 0;
}
int gen1_queue_ready(void) { return 1; }
void aniso_report(u64 now) { (void)now; }
/* the GPU: RELEASE_MEM (0x49) writes its value (or the clock), DISPATCH_DIRECT (0x15) counted */
static int g_submits, g_dispatches, g_last_dispatches;
static u32 g_last_w[4];
int gen1_submit_acb(const u32 *cb, u32 ndw) {
  g_submits++;
  g_last_dispatches = 0;
  for (u32 i = 0; i < ndw;) {
    u32 h = cb[i], op = (h >> 8) & 0xff, len = ((h >> 16) & 0x3fff) + 2;
    if (op == 0x49) {
      u64 addr = cb[i + 3] | (u64)cb[i + 4] << 32;
      u32 sel = cb[i + 2] >> 29;
      if (sel == 1) *(volatile u32 *)addr = cb[i + 5];
      if (sel == 3) *(volatile u64 *)addr = g_clock * 3;
    }
    if (op == 0x15) {
      if (g_last_dispatches < 4) g_last_w[g_last_dispatches] = cb[i + 1];
      g_dispatches++, g_last_dispatches++;
    }
    i += len;
  }
  return 0;
}
struct filter_cfg g_filter_cfg_dummy;
#include "filter.c"

/* a GCN T#: 2D, 8_8_8_8 (10), the base address, width x height, pitch, tiling 13 */
static void tsharp(u32 t[8], u64 base, u32 w, u32 h) {
  memset(t, 0, 32);
  t[0] = (u32)(base >> 8);
  t[1] = (u32)((base >> 40) & 0xff) | (10u << 20);
  t[2] = (w - 1) | ((h - 1) << 14);
  t[3] = (9u << 28) | (13u << 20);
  t[4] = (w - 1) << 13;
}
static void frame(struct vr_frame *f, u64 left, u64 right, u32 w, u32 h, u32 kind) {
  memset(f, 0, sizeof *f);
  f->nlayers = 1;
  f->layer[0].kind = kind;
  tsharp(f->layer[0].tsharp[0], left, w, h);
  tsharp(f->layer[0].tsharp[1], right, w, h);
}
static void reset(float sharp, float fxaa) {
  memset(&g_f, 0, sizeof g_f);
  g_filter_cfg.sharp = sharp, g_filter_cfg.fxaa = fxaa;
  g_submits = g_dispatches = g_allocs = 0;
}

int main(void) {
  struct vr_frame f;
  reset(0, 0);
  frame(&f, 0x10000000, 0x20000000, 1440, 1536, LAYER_EYES);
  for (int i = 0; i < 10; i++)
    filter_frame(&f, 1440, 1536);
  EXPECT("off by default: no memory, nothing submitted", g_allocs == 0 && g_submits == 0);

  reset(0.5f, 0);
  for (int i = 0; i < 6; i++)
    filter_frame(&f, 1440, 1536);
  printf("  %d submits, %d dispatches\n", g_submits, g_dispatches);
  EXPECT("two eye pictures: every frame a copy and a filter for each (4 dispatches)", g_submits == 6 && g_dispatches == 24);
  EXPECT("the dispatch covers the drawn part (1440 / 8 groups)", g_last_w[1] == 180);

  reset(0.5f, 0.5f);
  frame(&f, 0x10000000, 0x10000000, 2048, 1024, LAYER_EYES); /* both eyes side by side in one texture */
  for (int i = 0; i < 4; i++)
    filter_frame(&f, 1000, 1000);
  EXPECT("one texture for both eyes: filtered once a frame (2 dispatches), all of it", g_submits == 4 &&
         g_dispatches == 8 && g_last_w[0] == 2048 / 8);

  reset(0.5f, 0);
  frame(&f, 0x10000000, 0x20000000, 1440, 1536, LAYER_SCREEN);
  filter_frame(&f, 1440, 1536);
  EXPECT("a flat 2D frame: left alone", g_submits == 0);

  reset(0.5f, 0);
  frame(&f, 0x10000000, 0x20000000, 1440, 1536, LAYER_EYES);
  filter_frame(&f, 1440, 1536);
  int before = g_submits;
  tsharp(f.layer[0].tsharp[1], 0x20000000, 1280, 1536); /* the right eye a different size */
  filter_frame(&f, 1440, 1536);
  EXPECT("an eye picture unlike the copy's: left alone", g_submits == before);

  reset(0.5f, 0);
  frame(&f, 0x10000000, 0x20000000, 1440, 1536, LAYER_EYES);
  filter_frame(&f, 5000, 9000);
  EXPECT("a drawn part past the picture is clamped to it", g_submits == 1 && g_last_w[1] == 180);

  printf("%s: test_filter_frame\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
