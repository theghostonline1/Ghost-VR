/* The game's pictures into eye buffers of our own (compose.s on Hmd2's GPU queue), for frames Hmd2
 * can't take as they are: more eye textures than the VR port has buffers for, overlays, WideNear's
 * two pictures, 2D VR screens. Each eye of the output covers the field of view of the frame's
 * first layer, at the pixels of that layer's eye window (a plain copy lands on texel centres), as
 * RGBA16F holding the display-encoded values: sRGB textures are read as UNORM, because Hmd2's
 * reprojection writes what it samples straight into the headset buffer (decoded, they were far
 * too dark; the same rule as gen1.c and the mirror).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "compose_gcn.h"
#include "psvr1_optics.h"

struct cc_layer {
  u32 tsharp[8];
  u32 sampler[4];
  float sx, ox, sy, oy;
  float amul, aadd;
  u32 pad[2];
  float rmul, radd; /* a round edge: alpha also times clamp(r * rmul + radd), r = |tan| */
};
struct cc {
  u32 vsharp[4];
  u32 pitch, nlayers;
  float tx0, dtx, ty0, dty;
  u32 w, h;
  float min_color[3], pad;
  struct cc_layer layer[VR_MAX_LAYERS];
};
_Static_assert(sizeof(struct cc_layer) == 88, "cc layer");
_Static_assert(__builtin_offsetof(struct cc, layer) == 64, "cc header");

static struct {
  u8 *mem; /* shader, 2 constant blocks, command buffer, label */
  u32 seq;
  u32 max_w, max_h;
} g_c;

static u32 pm4(u32 op, u32 body) { return 0xc0000000u | ((body - 1) << 16) | (op << 8); }

/* GCN T# for one of our buffers: linear (tiling index 8), pitch in pixels; data/number format
 * 12/7 = RGBA16F (eye buffers), 10/0 = RGBA8 UNORM (lens masks) */
static void make_tsharp_fmt(u32 t[8], u64 base, u32 w, u32 h, u32 pitch, u32 dfmt, u32 nfmt) {
  t[0] = (u32)(base >> 8);
  t[1] = (u32)((base >> 40) & 0xff) | (dfmt << 20) | (nfmt << 26);
  t[2] = (w - 1) | ((h - 1) << 14) | (4u << 28);
  t[3] = 0xfacu | (8u << 20) | (9u << 28);
  t[4] = (pitch - 1) << 13;
  t[5] = t[6] = t[7] = 0;
}
static void make_tsharp(u32 t[8], u64 base, u32 w, u32 h, u32 pitch) {
  make_tsharp_fmt(t, base, w, h, pitch, 12, 7);
}

/* PS VR's lens view (core/psvr1_optics): per eye, a mask over view tangents -MASK_TAN..MASK_TAN,
 * black with alpha 1 where PS VR never showed the picture (its red channel, the narrowest), 0
 * where it did, edges from 2x2 samples a texel. Games render that part roughest or not at all
 * (Rush of Blood's coarse periphery), and PS VR2's wider view would show it. On PS VR the rim came
 * after reprojection (Sony's lens pass draws it on the panel), so it never moved with a reprojected
 * frame. Here it goes to Hmd2 as an overlay layer, which Hmd2 doesn't reproject (vr2.c); drawn into
 * the picture, its black rim swung into view on a 30 fps game's head turns (Farpoint, 10-31).
 * MASK_TAN covers PS VR2's widest tangent (1.8418 outward), so nothing past PS VR's view shows.
 * Off with PROFILE_PSVR2_FOV, where the game draws PS VR2's own field of view (hmd.c). */
#define MASK_N 384
#define MASK_TAN 1.9f
static struct {
  u32 tsharp[2][8];
  int ready, tried;
} g_mask;

static void mask_init(void) {
  g_mask.tried = 1;
  if (vr_profile() & PROFILE_PSVR2_FOV)
    return; /* the game draws PS VR2's own field of view: nothing of PS VR's to hide */
  u8 *mem = vr2_dalloc(MASK_N * MASK_N * 4 * 2, 0x10000);
  if (!mem) {
    LOG("compose: no memory for the lens masks: pictures go without");
    return;
  }
  for (int e = 0; e < 2; e++) {
    u8 *m = mem + (size_t)MASK_N * MASK_N * 4 * e;
    u32 hidden = 0;
    for (int j = 0; j < MASK_N; j++)
      for (int i = 0; i < MASK_N; i++) {
        int seen = 0;
        for (int s = 0; s < 4; s++) {
          float tx = -MASK_TAN + 2.0f * MASK_TAN * ((float)i + 0.25f + 0.5f * (float)(s & 1)) / MASK_N;
          float ty = -MASK_TAN + 2.0f * MASK_TAN * ((float)j + 0.25f + 0.5f * (float)(s >> 1)) / MASK_N;
          seen += psvr1_visible(e, PSVR1_RED, tx, ty);
        }
        u8 *p = m + ((size_t)j * MASK_N + i) * 4;
        p[0] = p[1] = p[2] = 0;
        p[3] = (u8)((4 - seen) * 255 / 4);
        hidden += seen == 0;
      }
    make_tsharp_fmt(g_mask.tsharp[e], (u64)m, MASK_N, MASK_N, MASK_N, 10, 0);
    gen1_note_game_tsharp(g_mask.tsharp[e]); /* Hmd2 keeps it as it is (gen1.c) */
    LOG("compose: eye %d lens mask: %u of %u texels never shown on PS VR", e, hidden, MASK_N * MASK_N);
  }
  g_mask.ready = 1;
}

int compose_lens_mask(u32 tsharp[2][8], u32 *size, float *tan) {
  if (!g_mask.ready)
    return -1;
  memcpy(tsharp, g_mask.tsharp, sizeof g_mask.tsharp);
  *size = MASK_N, *tan = MASK_TAN;
  return 0;
}

int compose_init(u32 w, u32 h, struct compose_target *t, u32 n) {
  if (!g_c.mem) {
    g_c.mem = vr2_dalloc(0x10000, 0x10000);
    if (!g_c.mem)
      return -1;
    memcpy(g_c.mem, k_compose_gcn, sizeof k_compose_gcn);
  }
  u32 pitch = (w + 63) & ~63u, rows = (h + 7) & ~7u;
  for (u32 i = 0; i < n; i++) {
    size_t eye = (size_t)pitch * rows * 8;
    t[i].mem = vr2_dalloc(eye * 2, 0x10000);
    if (!t[i].mem) {
      LOG("compose: no memory for %ux%u eye buffers", w, h);
      return -1;
    }
    t[i].w = w, t[i].h = h, t[i].pitch = pitch;
    for (int e = 0; e < 2; e++) {
      make_tsharp(t[i].tsharp[e], (u64)t[i].mem + eye * e, w, h, pitch);
      gen1_note_game_tsharp(t[i].tsharp[e]); /* Hmd2 keeps it as it is (gen1.c) */
    }
  }
  g_c.max_w = w, g_c.max_h = h;
  LOG("compose: %u buffer pairs of %ux%u (pitch %u) RGBA16F", n, w, h, pitch);
  if (!g_mask.tried)
    mask_init();
  return 0;
}

static u32 build(u32 *cb, u64 shader, const u64 consts[2], const u32 groups[2][2], u64 label,
                 u32 seq) {
  u32 n = 0;
  /* ACQUIRE_MEM (gfx7 compute form): the constants were written by the CPU */
  cb[n++] = pm4(0x58, 6);
  cb[n++] = (1u << 22) | (1u << 23) | (1u << 27) | (1u << 29);
  cb[n++] = 0xffffffffu, cb[n++] = 0xff, cb[n++] = 0, cb[n++] = 0, cb[n++] = 0x0a;
  cb[n++] = pm4(0x76, 4), cb[n++] = 0x204, cb[n++] = 0, cb[n++] = 0, cb[n++] = 0;
  cb[n++] = pm4(0x76, 4), cb[n++] = 0x207, cb[n++] = 8, cb[n++] = 8, cb[n++] = 1;
  cb[n++] = pm4(0x76, 3), cb[n++] = 0x20c, cb[n++] = (u32)(shader >> 8), cb[n++] = (u32)(shader >> 40);
  u32 rsrc1 = ((K_COMPOSE_GCN_VGPRS - 1) / 4) | (((K_COMPOSE_GCN_SGPRS - 1) / 8) << 6) |
              (0xc0u << 12) | (1u << 21);
  u32 rsrc2 = (2u << 1) | (1u << 7) | (1u << 8) | (1u << 11);
  cb[n++] = pm4(0x76, 3), cb[n++] = 0x212, cb[n++] = rsrc1, cb[n++] = rsrc2;
  for (int e = 0; e < 2; e++) {
    cb[n++] = pm4(0x76, 3), cb[n++] = 0x240, cb[n++] = (u32)consts[e],
    cb[n++] = (u32)(consts[e] >> 32);
    cb[n++] = pm4(0x15, 4);
    cb[n++] = groups[e][0], cb[n++] = groups[e][1], cb[n++] = 1, cb[n++] = 0x41;
  }
  /* RELEASE_MEM (gfx7 compute form): caches written back, then 32 bits of label */
  cb[n++] = pm4(0x49, 6);
  cb[n++] = (1u << 16) | (1u << 17) | (1u << 15) | (5u << 8) | 0x14;
  cb[n++] = 1u << 29;
  cb[n++] = (u32)label, cb[n++] = (u32)(label >> 32), cb[n++] = seq, cb[n++] = 0;
  return n;
}

static float absf(float x) { return x < 0 ? -x : x; }
static float minf(float a, float b) { return a < b ? a : b; }

/* A near picture's own cell, as half its width and height in view tangents around its centre (u, v
 * at tan 0). A game may draw all four WideNear pictures into one texture (Bravo Team: wide L and R
 * below, near L and R above, one 2688x1512 texture), and the layer's [0,1] square is then the whole
 * texture: the near layer would cover the view with its neighbours. Its cell ends halfway to the
 * other eye's near picture and to its own wide one when they share its texture. */
static void near_cell(const struct vr_frame *f, const struct vr_layer *l, int eye, float *hx, float *hy) {
  const struct hmd_eye_uv *uv = &l->uv[eye];
  float hu = minf(uv->offset_x, 1 - uv->offset_x), hv = minf(uv->offset_y, 1 - uv->offset_y);
  const struct hmd_eye_uv *other[2] = {0, 0};
  if (!memcmp(l->tsharp[0], l->tsharp[1], 32))
    other[0] = &l->uv[eye ^ 1];
  if (!memcmp(l->tsharp[eye], f->layer[0].tsharp[eye], 32))
    other[1] = &f->layer[0].uv[eye];
  for (int k = 0; k < 2; k++) {
    if (!other[k])
      continue;
    float du = absf(other[k]->offset_x - uv->offset_x), dv = absf(other[k]->offset_y - uv->offset_y);
    if (du > dv)
      hu = minf(hu, du * 0.5f);
    else if (dv > 0)
      hv = minf(hv, dv * 0.5f);
  }
  *hx = uv->scale_x != 0 ? hu / absf(uv->scale_x) : 0;
  *hy = uv->scale_y != 0 ? hv / absf(uv->scale_y) : 0;
}

/* pad[0], pad[1]: the largest |tan x|, |tan y| the layer covers (compose.s), a near picture's cell */
static void layer_consts(struct cc_layer *c, const struct vr_frame *f, u32 i, int eye) {
  const struct vr_layer *l = &f->layer[i];
  memcpy(c->tsharp, l->tsharp[eye], 32);
  if (((c->tsharp[1] >> 26) & 0xf) == 9) /* NUM_FORMAT SRGB -> UNORM: keep the encoded values */
    c->tsharp[1] &= ~(0xfu << 26);
  memcpy(c->sampler, l->sampler, 16);
  c->sx = l->uv[eye].scale_x, c->ox = l->uv[eye].offset_x;
  c->sy = l->uv[eye].scale_y, c->oy = l->uv[eye].offset_y;
  c->amul = l->kind == LAYER_NEAR ? 0.0f : 1.0f;
  c->aadd = l->kind == LAYER_NEAR ? 1.0f : 0.0f;
  float hx = 1e30f, hy = 1e30f;
  if (l->kind == LAYER_NEAR)
    near_cell(f, l, eye, &hx, &hy);
  memcpy(&c->pad[0], &hx, 4);
  memcpy(&c->pad[1], &hy, 4);
  /* A WideNear near picture is round: the game renders a circle in its square cell (Bravo Team:
   * cell +-0.5051, range 0.3789 0.5051, the corners black, a tester's photo 11-04), whole inside
   * range[0] and blended into the wide picture by range[1], so its corners never show */
  float r0 = f->near_range[0], r1 = f->near_range[1];
  c->rmul = 0.0f, c->radd = 1.0f;
  if (l->kind == LAYER_NEAR && r1 > 0.0f) {
    float width = r1 - r0 > 1e-4f ? r1 - r0 : 1e-4f;
    c->rmul = -1.0f / width, c->radd = r1 / width;
    static u32 m;
    LOG_FIRST(m, 1, "compose: near picture round, whole to tan %f, gone by %f", r0, r1);
  }
  static u32 n;
  if (l->kind == LAYER_NEAR)
    LOG_FIRST(n, 2, "compose: eye %d near picture covers tan +-%f x +-%f", eye, hx, hy);
}

/* A WideNear frame's eye window holds the near picture at its own sharpness: the base window's
 * size times how many more texels a tangent the near picture has (Bravo Team 2.4x), up to the
 * target's size. */
static void near_detail(const struct vr_frame *f, int eye, struct eye_window *w) {
  const struct vr_layer *b = &f->layer[0];
  for (u32 i = 1; i < f->nlayers && i < VR_MAX_LAYERS; i++) {
    const struct vr_layer *l = &f->layer[i];
    if (l->kind != LAYER_NEAR || b->uv[eye].scale_x == 0 || b->uv[eye].scale_y == 0)
      continue;
    float rx = absf(l->uv[eye].scale_x) * (float)tsharp_width(l->tsharp[eye]) /
               (absf(b->uv[eye].scale_x) * (float)tsharp_width(b->tsharp[eye]));
    float ry = absf(l->uv[eye].scale_y) * (float)tsharp_height(l->tsharp[eye]) /
               (absf(b->uv[eye].scale_y) * (float)tsharp_height(b->tsharp[eye]));
    if (rx > 1)
      w->w = (u32)((float)w->w * rx + 0.5f);
    if (ry > 1)
      w->h = (u32)((float)w->h * ry + 0.5f);
  }
}

/* 2D VR: the picture fills the eye buffer; its field of view is the virtual screen's */
#define SCREEN_HALF_TAN_X 0.40f /* a 16:9 screen 2 m away, 1.6 m wide */

int compose_frame(const struct vr_frame *f, const struct compose_target *t,
                  struct eye_window out[2]) {
  static int broken; /* a pass that never finished: no more passes this session */
  if (broken || !g_c.mem || !f->nlayers || !gen1_queue_ready())
    return -1;
  struct cc *k[2] = {(struct cc *)(g_c.mem + 0x2000), (struct cc *)(g_c.mem + 0x2400)};
  u32 *cb = (u32 *)(g_c.mem + 0x3000);
  volatile u32 *label = (volatile u32 *)(g_c.mem + 0x4000);
  u64 consts[2];
  u32 groups[2][2];
  for (int e = 0; e < 2; e++) {
    struct cc *c = k[e];
    memset(c, 0, sizeof *c);
    const struct vr_layer *base = &f->layer[0];
    struct eye_window w;
    if (base->kind == LAYER_SCREEN) {
      u32 tw = tsharp_width(base->tsharp[0]), th = tsharp_height(base->tsharp[0]);
      w.w = tw < t->w ? tw : t->w, w.h = th < t->h ? th : t->h, w.x = w.y = 0;
      float ty = SCREEN_HALF_TAN_X * (float)th / (float)(tw ? tw : 1);
      w.left = w.right = SCREEN_HALF_TAN_X, w.up = w.down = ty;
    } else {
      vr_eye_window(base, e, &w);
      near_detail(f, e, &w);
    }
    if (w.w > t->w)
      w.w = t->w;
    if (w.h > t->h)
      w.h = t->h;
    if (w.w < 8 || w.h < 8)
      return -1;
    u64 dst = (u64)t->mem + (u64)t->pitch * ((t->h + 7) & ~7u) * 8 * e;
    c->vsharp[0] = (u32)dst, c->vsharp[1] = (u32)(dst >> 32) & 0xffff;
    c->vsharp[2] = t->pitch * ((t->h + 7) & ~7u) * 8;
    c->vsharp[3] = 0x24fac;
    c->pitch = t->pitch * 8;
    c->nlayers = f->nlayers;
    for (int k = 0; k < 3; k++)
      c->min_color[k] = g_vr.min_color[k];
    c->w = w.w, c->h = w.h;
    if (base->kind == LAYER_SCREEN) {
      /* tangent = the picture's own u, v */
      c->tx0 = 0.5f / (float)w.w, c->dtx = 1.0f / (float)w.w;
      c->ty0 = 0.5f / (float)w.h, c->dty = 1.0f / (float)w.h;
      layer_consts(&c->layer[0], f, 0, 0);
      c->layer[0].sx = 1, c->layer[0].ox = 0, c->layer[0].sy = 1, c->layer[0].oy = 0;
    } else {
      /* pixel centres across the window's field of view: x right, y down */
      c->dtx = (w.left + w.right) / (float)w.w;
      c->tx0 = -w.left + 0.5f * c->dtx;
      c->dty = (w.up + w.down) / (float)w.h;
      c->ty0 = -w.up + 0.5f * c->dty;
      for (u32 i = 0; i < f->nlayers && i < VR_MAX_LAYERS; i++)
        layer_consts(&c->layer[i], f, i, e);
    }
    out[e] = w;
    out[e].x = out[e].y = 0;
    consts[e] = (u64)c;
    groups[e][0] = (w.w + 7) / 8, groups[e][1] = (w.h + 7) / 8;
  }
  u32 seq = ++g_c.seq;
  u32 ndw = build(cb, (u64)g_c.mem, consts, groups, (u64)label, seq);
  __asm__ volatile("mfence" ::: "memory");
  int rc = gen1_submit_acb(cb, ndw);
  int done = 0;
  for (int i = 0; rc == 0 && i < 400 && !(done = *label == seq); i++)
    sceKernelUsleep(50);
  static u32 errors;
  if ((rc != 0 || !done) && errors++ < 8)
    LOG("compose: frame %u: submit 0x%x, %s", seq, rc, done ? "done" : "GPU timed out");
  if (rc == 0 && !done) {
    for (int i = 0; i < 20000 && *label != seq; i++) /* up to 1 s more */
      sceKernelUsleep(50);
    if (*label != seq) {
      broken = 1;
      LOG("compose: the GPU never finished a pass: composing stops");
    }
  }
  return rc == 0 && done ? 0 : -1;
}
