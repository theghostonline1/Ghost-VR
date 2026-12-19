// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's WideNear frames on the host: hmd.c's widenear() and vr2.c's eye window (extracted from
// the sources by run.sh into widenear_src.inc) and compose.c itself, fed Bravo Team's real frame
// from a tester's log (11-04: one 2688x1512 texture holding wide L and R below, near L and R above).
// Checks the layer pairing libSceHmd uses (its textures and uvs reordered 0, 2, 1, 3), each eye's
// window and the near picture's cell in the constants the GPU gets.
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <stdio.h>
#include <stdlib.h>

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
static int usleep_stub(u32 us) { (void)us; return 0; }
int (*sceKernelUsleep)(u32) = (int (*)(u32))usleep_stub;
static u64 time_stub(void) { static u64 t; return t += 1000; }
u64 (*sceKernelGetProcessTime)(void) = time_stub;
struct vr_state g_vr;
struct agent_header tgovr_hdr; /* the resolution view (compose_osd) stays off: osd 0 */
int agent_snprintf(char *out, size_t n, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(out, n, fmt, ap);
  va_end(ap);
  return r;
}
u32 vr_profile(void) { return PROFILE_PSVR2_FOV; } /* no lens mask: not what's tested */
static struct hmd_fov g_fov = {1.2074f, 1.1813f, 1.2629f, 1.2629f}; /* Bravo Team's GetFieldOfView */
const struct hmd_fov *vr_title_fov(void) { return &g_fov; }
static size_t g_room = (size_t)320 << 20, g_taken_;
size_t vr2_room(void) { return g_room; }
int vr2_has_reserve(void) { return 1; }
void *vr2_dalloc(size_t size, size_t align) { g_taken_ += size; void *p = aligned_alloc(align, (size + align - 1) / align * align); memset(p, 0, size); return p; }
void gen1_note_game_tsharp(const u32 *t) { (void)t; }
int gen1_queue_ready(void) { return 1; }
void comfort_cone(int flat, float out[2]) { (void)flat, out[0] = out[1] = 0; } /* (comfort.c: test_comfort.c) */
void gaze_area(float out[4]) { out[0] = out[1] = out[2] = 0, out[3] = -1; } /* (gaze.c: test_filter_frame.c) */
void gen1_log_last(const char *why) { (void)why; }
volatile u32 g_frames_again_pct; /* vr2.c stats_line's, read by compose.c's filter step-down */
static u8 *g_mem_for_label;
static u32 g_submits;
int gen1_submit_acb(const u32 *cb, u32 ndw) { (void)cb; (void)ndw; g_submits++; return 0; }
int psvr1_visible(int eye, int ch, float tx, float ty) { (void)eye; (void)ch; (void)tx; (void)ty; return 1; }
u64 tsharp_base(const u32 *t) { return ((u64)t[0] | ((u64)(t[1] & 0xff) << 32)) << 8; }
u32 tsharp_width(const u32 *t) { return (t[2] & 0x3fff) + 1; }
u32 tsharp_height(const u32 *t) { return ((t[2] >> 14) & 0x3fff) + 1; }

static struct vr_frame g_sub;
static s32 submit(struct vr_frame *f, u64 *label, s64 flip_arg, const char *what) {
  (void)label, (void)flip_arg, (void)what;
  g_sub = *f;
  return 0;
}
#define HMD_ERR_PARAMETER_NULL (-1)
static void set_pose(struct vr_frame *f, const struct hmd_tracker_state *ts) { (void)f, (void)ts; }
vrset_live g_vrset; /* filter.c's */
int menu_showing(void) { return 0; } /* menu.c: test_menu.c */
int menu_panel(const struct vr_frame *f, int eye, u32 tsharp[8], u32 sampler[4], float row[3][4]) {
  (void)f, (void)eye, (void)tsharp, (void)sampler, (void)row;
  return 0;
}
void gen1_flip_counts(u32 *refreshes, u32 *shown, u32 *again) { *refreshes = *shown = *again = 0; }
#include "widenear_src.inc"
#include "perf.c"
void vr2_nap(u32 us) { sceKernelUsleep(us); } /* vr2.c's: test_made.c */
void *vr2_spare_take(size_t size) { return 0; } /* vr2.c's: test_dmem_slot.c */
#include "compose.c"

static void tsharp(u32 t[8], u64 base, u32 w, u32 h) { make_tsharp_fmt(t, base, w, h, w, 10, 0); }

int main(void) {
  /* the frame: StartWideNearWithOverlay #1 in the log (one texture for the four pictures) */
  static u32 atlas[8], ov[2][8], sampler[4];
  tsharp(atlas, 0x2368b0000, 2688, 1512);
  tsharp(ov[0], 0x232060000, 1344, 1512);
  tsharp(ov[1], 0x2338a0000, 1344, 1512);
  struct hmd_widenear_param p;
  memset(&p, 0, sizeof p);
  for (int i = 0; i < 4; i++)
    p.texture[i] = atlas;
  p.sampler = sampler;
  /* as the game handed them over (log: layer 0's uv L/R then layer 1's, read as entries 0-3) */
  p.uv[0] = (struct hmd_eye_uv){0.1047f, 0.1980f, 0.1264f, 0.75f};
  p.uv[1] = (struct hmd_eye_uv){0.2475f, 0.4949f, 0.1250f, 0.25f};
  p.uv[2] = (struct hmd_eye_uv){0.1047f, 0.1980f, 0.3736f, 0.75f};
  p.uv[3] = (struct hmd_eye_uv){0.2475f, 0.4949f, 0.3750f, 0.25f};
  p.range[0] = 0.3789f, p.range[1] = 0.5051f; /* the log's "range 0.3789 0.5051" */
  u64 label = 0;
  p.frame_label = &label;
  struct hmd_tracker_state ts;
  memset(&ts, 0, sizeof ts);
  struct hmd_overlay_param o;
  memset(&o, 0, sizeof o);
  o.texture[0] = ov[0], o.texture[1] = ov[1], o.sampler = sampler;
  o.uv[0] = o.uv[1] = (struct hmd_eye_uv){0.4186f, 0.3959f, 0.5055f, 0.5f};
  EXPECT("widenear takes the frame", widenear(&p, &ts, 1, &o, "StartWideNearWithOverlay") == 0);
  struct vr_frame *f = &g_sub;
  EXPECT("3 layers: wide, near, overlay", f->nlayers == 3 && f->layer[0].kind == LAYER_EYES &&
                                           f->layer[1].kind == LAYER_NEAR && f->layer[2].kind == LAYER_OVERLAY);
  EXPECT("wide layer = entries 0 and 2", f->layer[0].uv[0].offset_x == 0.1264f && f->layer[0].uv[1].offset_x == 0.3736f);
  EXPECT("near layer = entries 1 and 3", f->layer[1].uv[0].offset_x == 0.125f && f->layer[1].uv[1].offset_x == 0.375f);
  EXPECT("both eyes' wide pictures at one scale", f->layer[0].uv[0].scale_x == f->layer[0].uv[1].scale_x);

  struct eye_window w[2];
  for (int e = 0; e < 2; e++)
    vr_eye_window(&f->layer[0], e, &w[e]);
  printf("  wide windows: L %ux%u+%u+%u, R %ux%u+%u+%u\n", w[0].w, w[0].h, w[0].x, w[0].y, w[1].w, w[1].h, w[1].x, w[1].y);
  EXPECT("both eyes' wide windows the same size", w[0].w == w[1].w && w[0].h == w[1].h);
  EXPECT("left eye's wide picture in its quarter", w[0].x == 0 && w[0].w == 672 && w[0].y == 756 && w[0].h == 756);
  EXPECT("right eye's wide picture in its quarter", w[1].x == 672 && w[1].w == 672 && w[1].y == 756);

  struct compose_target t[1];
  static const float psvr2_fov[4] = {1.8418f, 0.9472f, 1.3290f, 1.3290f};
  EXPECT("compose buffers", compose_init(psvr2_fov, t, 1) == 0);
  g_mem_for_label = g_c.mem;
  /* the GPU's label: written as the pass ends; here before it's waited for */
  struct eye_window out[2];
  *(volatile u32 *)(g_c.mem + LABEL_AT) = g_c.seq + 1;
  int rc = compose_frame(f, &t[0], out);
  EXPECT("compose_frame submits one pass", rc == 0 && g_submits == 1);
  EXPECT("the performance view's sizes: the eye's part of the shared texture, and what goes out",
         g_p.game_w == 672 && g_p.game_h == 756 && g_p.out_w == 2576 && g_p.out_h == 2728);
  for (int e = 0; e < 2; e++) {
    struct cc *c = (struct cc *)(g_c.mem + CONSTS_AT + (e ? 0x400 : 0));
    float hx = c->layer[1].cellx, hy = c->layer[1].celly, wx = c->layer[0].cellx, wy = c->layer[2].celly;
    printf("  eye %d: %ux%u, near cell tan +-%.4f x +-%.4f, near uv %.4f %.4f\n", e, c->w, c->h, hx, hy,
           c->layer[1].ox, c->layer[1].oy);
    EXPECT("near cell = its quarter of the texture (tan +-0.505)", hx > 0.50f && hx < 0.51f && hy > 0.50f && hy < 0.51f);
    EXPECT("wide and overlay layers have no cell", wx > 1e29f && wy > 1e29f);
    /* gpu/compose.c: a *= clamp(|tan| * rmul + radd, 0, 1). The game renders a circle in the near cell
     * and its corners are black (tester's photo 11-04): they must not cover the wide picture. */
    float rm = c->layer[1].rmul, ra = c->layer[1].radd;
#define ROUND(r) ((r) * rm + ra < 0 ? 0.0f : (r) * rm + ra > 1 ? 1.0f : (r) * rm + ra)
    EXPECT("near picture whole inside range[0]", ROUND(0.0f) == 1.0f && ROUND(0.3780f) == 1.0f);
    EXPECT("near picture half way at the middle of the range", ROUND(0.4420f) > 0.49f && ROUND(0.4420f) < 0.51f);
    EXPECT("near picture gone at range[1] and in the cell's corners", ROUND(0.5052f) == 0.0f && ROUND(0.7143f) == 0.0f);
    EXPECT("wide and overlay layers not rounded", c->layer[0].rmul == 0 && c->layer[0].radd == 1 &&
           c->layer[2].rmul == 0 && c->layer[2].radd == 1);
    EXPECT("eye picture at 1.3x the panel's density over PS VR2's view (2576x2728)", c->w == 2576 && c->h == 2728);
    EXPECT("Hmd2 gets the whole eye picture", out[e].w == 2576 && out[e].h == 2728 && out[e].x == 0);
    /* the texels each layer may read: the near picture its own quarter, the wide one its own */
    printf("  eye %d reads: wide %.0f-%.0f x %.0f-%.0f, near %.0f-%.0f x %.0f-%.0f\n", e, c->layer[0].x0,
           c->layer[0].x1, c->layer[0].y0, c->layer[0].y1, c->layer[1].x0, c->layer[1].x1, c->layer[1].y0, c->layer[1].y1);
    EXPECT("near picture reads only its quarter", c->layer[1].x0 >= (e ? 672 : 0) && c->layer[1].x1 <= (e ? 1344 : 672) &&
           c->layer[1].y0 >= 0 && c->layer[1].y1 <= 756);
    EXPECT("wide picture reads only its quarter", c->layer[0].x0 >= (e ? 672 : 0) && c->layer[0].x1 <= (e ? 1344 : 672) &&
           c->layer[0].y0 >= 756 && c->layer[0].y1 <= 1512);
    EXPECT("Lanczos-3 by default", c->layer[0].filter == 2 && c->layer[1].filter == 2);
    /* the near cell's edge in texels: inside its own quarter */
    float u0 = c->layer[1].ox - hx * c->layer[1].sx, u1 = c->layer[1].ox + hx * c->layer[1].sx;
    float v0 = c->layer[1].oy - hy * c->layer[1].sy, v1 = c->layer[1].oy + hy * c->layer[1].sy;
    EXPECT("near cell stays in the eye's near quarter",
           u0 >= (e ? 0.25f : 0.0f) - 1e-3f && u1 <= (e ? 0.5f : 0.25f) + 1e-3f && v0 >= -1e-3f && v1 <= 0.5f + 1e-3f);
  }
  /* Minecraft 469: Start2dVr's screen layer is a 2D MSAA texture (`L base 0x400234880000 1920x1080 dfmt 10
   * nfmt 0 tile 10 type 14`): read with image_load.2d it composed black; sampled (the mirror's read) it shows */
  {
    static struct vr_frame m;
    m.nlayers = 1;
    m.layer[0].kind = LAYER_SCREEN;
    tsharp(m.layer[0].tsharp[0], 0x400234880000ull, 1920, 1080);
    m.layer[0].tsharp[0][3] = (m.layer[0].tsharp[0][3] & 0x0fffffffu) | (14u << 28);
    memcpy(m.layer[0].tsharp[1], m.layer[0].tsharp[0], 32);
    struct cc_layer cl;
    layer_consts(&cl, &m, 0, 0);
    EXPECT("469: a 2D MSAA screen layer is sampled (filter 0), not loaded", cl.filter == 0);
    m.layer[0].tsharp[0][3] = (m.layer[0].tsharp[0][3] & 0x0fffffffu) | (15u << 28);
    layer_consts(&cl, &m, 0, 0);
    EXPECT("an array of 2D MSAA textures (type 15) too", cl.filter == 0);
    m.layer[0].tsharp[0][3] = (m.layer[0].tsharp[0][3] & 0x0fffffffu) | (9u << 28);
    layer_consts(&cl, &m, 0, 0);
    EXPECT("a plain 2D layer keeps the frame's upscale", cl.filter == g_c.filter && g_c.filter != 0);
  }
  /* the player's settings (core/vrset.h) in the pass's constants, taken up between two frames */
  {
    struct cc *c = (struct cc *)(g_c.mem + CONSTS_AT), *r = (struct cc *)(g_c.mem + CONSTS_AT + 0x400);
    EXPECT("nothing set: no colours, no compare view, TGOVR's own upscaler", !c->look && c->split == 0 && !compose_wanted() &&
           c->layer[0].filter0 == c->layer[0].filter);
    vrset_defaults(g_vrset.v);
    g_vrset.n = VRSET_N;
    g_vrset.v[VRSET_SHARPEN] = 1;
    EXPECT("sharpening alone doesn't need the compositor", !compose_wanted());
    g_vrset.v[VRSET_CONTRAST] = 40, g_vrset.v[VRSET_WARMTH] = 50, g_vrset.v[VRSET_UPSCALE] = 4, g_vrset.v[VRSET_COMPARE] = 1;
    *(volatile u32 *)(g_c.mem + LABEL_AT) = g_c.seq + 1;
    EXPECT("a frame with settings composes", compose_frame(f, &t[0], out) == 0 && compose_wanted());
    EXPECT("contrast and warmth in both eyes", c->look && r->look && c->contrast > 0.399f && c->contrast < 0.401f && c->gain[2] < c->gain[0] &&
           r->gain[2] == c->gain[2] && c->saturation == 1 && c->inv_gamma == 1);
    EXPECT("FSR 1 picked, TGOVR's own left of the compare view", c->layer[0].filter == 1 && c->layer[0].filter0 == 2);
    /* straight ahead: 1.8418 + 5 degrees out, 0.9472 + 5 in, through the warp; the right eye mirrored */
    printf("  compare view changes sides at %.1f and %.1f of %u\n", (double)c->split, (double)r->split, c->w);
    EXPECT("the sides change straight ahead, mirrored", c->split > c->w * 0.5f && c->split < c->w * 0.75f &&
           c->split + r->split > (float)c->w - 0.5f && c->split + r->split < (float)c->w + 0.5f);
    for (int i = 0; i < 5; i++) {
      static const u32 want[5] = {2, 0, 3, 2, 1};
      g_vrset.v[VRSET_UPSCALE] = (float)i;
      struct cc_layer cl;
      layer_consts(&cl, f, 0, 0);
      EXPECT("each upscaler's number", cl.filter == want[i]);
    }
    vrset_defaults(g_vrset.v);
    *(volatile u32 *)(g_c.mem + LABEL_AT) = g_c.seq + 1;
    EXPECT("and back to nothing set", compose_frame(f, &t[0], out) == 0 && !c->look && c->split == 0);
  }
  { /* made pictures: a third pair and the passes' own memory, in what the game leaves; under 0.85x the panel's density: none */
    static const float fov[4] = {1.8418f, 0.9472f, 1.3290f, 1.3290f};
    static const struct { u32 mb; int rc; float at_least; } c[] = {{320, 0, 1.25f}, {190, 0, 0.99f}, {160, 0, 0.99f}, {150, 0, 0.8f}, {100, -2, 0}};
    for (u32 i = 0; i < sizeof c / sizeof *c; i++) {
      struct compose_target three[3];
      g_room = (size_t)c[i].mb << 20;
      const size_t before = g_taken_;
      const int rc = compose_init(fov, three, 3);
      const size_t pairs = g_taken_ - before;
      const int rc2 = rc == 0 ? made_init(three[0].w, three[0].h) : 0;
      printf("  %u MB left: %d, %.2fx the panel, %ux%u, %zu MB of pictures, %zu MB for the passes\n", c[i].mb, rc, rc ? 0.0 : (double)g_c.scale,
             rc ? 0 : three[0].w, rc ? 0 : three[0].h, pairs >> 20, (g_taken_ - before - pairs) >> 20);
      EXPECT("made pictures' memory", rc == c[i].rc && rc2 == 0 && (rc || ((double)g_c.scale >= (double)c[i].at_least && g_taken_ - before + KEEP_FREE <= g_room)));
      if (rc == 0)
        for (int k = 0; k < 3; k++)
          free(three[k].mem);
    }
  }
  printf(fails ? "test_widenear: %d failed\n" : "test_widenear: all passed\n", fails);
  return fails != 0;
}
