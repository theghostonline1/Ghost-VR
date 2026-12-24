/* The TV: what the headset shows, the way PS VR's reprojection put it on the main video output.
 *
 * With PS VR the reprojection drew the headset picture into the game's main port and flipped it,
 * and the processor unit showed it on the TV. With PS VR2 that port still goes to the TV, but
 * nothing flips it, so the TV kept the game's last 2D picture. Here every frame the game hands
 * over is cropped from its left eye texture into display buffers of our own on that port (a
 * small GCN compute dispatch on Hmd2's GPU queue, mirror.s) and flipped there.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "mirror_gcn.h"
#include "mirror_nv12_gcn.h"
#include "standin.h"

extern standin_in g_standin;      /* standin.c */
extern standin_out g_standin_out;

#define NBUF 3
static s32 g_first = 4; /* our buffers on the main port: after the game's own */
#define HALF_TAN_X 0.85f  /* the crop's horizontal field of view: 2 atan(0.85) = 80 degrees */

struct consts {
  u32 tsharp[8];
  u32 sampler[4];
  u32 vsharp[4];
  float u0, du, v0, dv;
  u32 pitch, pad[3];
  u32 tsharp_c[8]; /* YCbCr 4:2:0 social screen: the chroma plane (mirror_nv12.s) */
};

#define NV12_CODE 0x4000 /* the YCbCr program, after the label in g_m.mem */

static struct {
  volatile s32 port; /* the game's main port */
  u32 attr[10];      /* PS4 SceVideoOutBufferAttribute for our buffers */
  u32 w, h, pitch;   /* pitch in pixels */
  u8 *mem;           /* shader, constants, command buffer, label */
  u8 *buf[NBUF];
} g_m = {.port = -1};

void mirror_note_port(s32 port, const void *attr) {
  const u32 *a = attr;
  if (port < 0 || !a || g_m.port >= 0)
    return;
  /* Always 1080p 32-bit sRGB, linear: VideoOut scales it to the output. The game's own format
   * can be a 4K HDR one (Squadrons: 10-bit, refused for the mirror's buffers, 0x80290001). */
  memset(g_m.attr, 0, sizeof g_m.attr);
  g_m.attr[0] = 0x80000000u, g_m.attr[1] = 1, g_m.attr[2] = a[2];
  g_m.attr[3] = 1920, g_m.attr[4] = 1080, g_m.attr[5] = 1920;
  g_m.w = 1920, g_m.h = 1080, g_m.pitch = 1920;
  __atomic_store_n(&g_m.port, port, __ATOMIC_RELEASE);
  LOG("mirror: main port 0x%x, %ux%u format 0x%x", port, g_m.w, g_m.h, a[0]);
}

/* A GCN T# of a linear 2D texture: data format (IMG_DATA_FORMAT_*), UNORM, channel selects. */
static void linear_tsharp(u64 base, u32 fmt, u32 sel, u32 w, u32 h, u32 pitch, u32 t[8]) {
  t[0] = (u32)(base >> 8);
  t[1] = (u32)((base >> 40) & 0xff) | (fmt << 20) | (0u << 26);
  t[2] = (w - 1) | ((h - 1) << 14) | (4u << 28);
  t[3] = sel | (8u << 20) | (9u << 28);
  t[4] = (pitch - 1) << 13;
  t[5] = t[6] = t[7] = 0;
}

/* GCN T#s for a social screen buffer (PS4 SceVideoOutBufferAttribute: format, tiling, aspect,
 * width, height, pitch). 1 = a linear 32-bit RGB buffer in t (sRGB read as UNORM, as the display
 * buffers it goes to are sRGB-encoded too); 2 = YCbCr 4:2:0, luma in t and chroma in tc (Sony's
 * separate-mode format: The Playroom VR); 0 = a format the mirror can't read. */
static int social_tsharp(void *buf, const u32 *a, u32 t[8], u32 tc[8]) {
  u32 sel;
  if (a[1] != 1) {
    static u32 n;
    if (n++ == 0)
      LOG("mirror: social screen is tiled (%u); the TV mirrors the headset", a[1]);
    return 0;
  }
  u64 base = (u64)buf;
  u32 w = a[3], h = a[4], pitch = a[5] ? a[5] : a[3];
  if (a[0] == 0x08322200) { /* YCBCR420_BT709 */
    /* luma, pitch bytes a row, then Cb Cr pairs at half size from pitch * height (measured) */
    u64 chroma = base + (u64)pitch * h;
    if ((base | chroma) & 0xff || (w | h | pitch) & 1) {
      static u32 n;
      if (n++ == 0)
        LOG("mirror: social screen YCbCr %ux%u pitch %u at %p can't be read; the TV mirrors the "
            "headset", w, h, pitch, buf);
      return 0;
    }
    linear_tsharp(base, 1, 4, w, h, pitch, t);                          /* 8: Y */
    linear_tsharp(chroma, 3, 4 | (5 << 3), w / 2, h / 2, pitch / 2, tc); /* 8_8: Cb Cr */
    static u32 n;
    if (n++ == 0)
      LOG("mirror: social screen YCbCr 4:2:0 %ux%u pitch %u: the game's TV picture on the TV",
          w, h, pitch);
    return 2;
  }
  switch (a[0]) {
  case 0x80000000: /* A8R8G8B8_SRGB: bytes B G R A */
    sel = 6 | (5 << 3) | (4 << 6) | (7 << 9);
    break;
  case 0x80002200: /* A8B8G8R8_SRGB: bytes R G B A */
    sel = 4 | (5 << 3) | (6 << 6) | (7 << 9);
    break;
  default: {
    static u32 n;
    if (n++ == 0)
      LOG("mirror: social screen format 0x%x (tiling %u) not shown; the TV mirrors the headset",
          a[0], a[1]);
    return 0;
  }
  }
  linear_tsharp(base, 10, sel, w, h, pitch, t); /* 8_8_8_8 */
  return 1;
}

/* ---------------------------------------------------------------- GPU */
static u32 pm4(u32 op, u32 body) { return 0xc0000000u | ((body - 1) << 16) | (op << 8); }

/* compute command buffer: one dispatch of 8x8 thread groups, one pixel each, then the label
 * written once its stores are in memory */
static u32 build_acb(u32 *cb, u64 shader, u32 vgprs, u32 sgprs, u64 consts, u64 label, u32 seq, u32 w, u32 h) {
  u32 n = 0;
  /* ACQUIRE_MEM (gfx7 compute form): the constants were written by the CPU */
  cb[n++] = pm4(0x58, 6);
  cb[n++] = (1u << 22) | (1u << 23) | (1u << 27) | (1u << 29);
  cb[n++] = 0xffffffffu, cb[n++] = 0xff, cb[n++] = 0, cb[n++] = 0, cb[n++] = 0x0a;
  cb[n++] = pm4(0x76, 4), cb[n++] = 0x204, cb[n++] = 0, cb[n++] = 0, cb[n++] = 0; /* START */
  cb[n++] = pm4(0x76, 4), cb[n++] = 0x207, cb[n++] = 8, cb[n++] = 8, cb[n++] = 1; /* NUM_THREAD */
  cb[n++] = pm4(0x76, 3), cb[n++] = 0x20c, cb[n++] = (u32)(shader >> 8), cb[n++] = (u32)(shader >> 40);
  /* RSRC1: VGPR and SGPR blocks, float mode 0xc0, DX10 clamp; RSRC2: 2 user SGPRs, group x
   * and y, thread x and y */
  u32 rsrc1 = ((vgprs - 1) / 4) | (((sgprs - 1) / 8) << 6) |
              (0xc0u << 12) | (1u << 21);
  u32 rsrc2 = (2u << 1) | (1u << 7) | (1u << 8) | (1u << 11);
  cb[n++] = pm4(0x76, 3), cb[n++] = 0x212, cb[n++] = rsrc1, cb[n++] = rsrc2;
  cb[n++] = pm4(0x76, 3), cb[n++] = 0x240, cb[n++] = (u32)consts, cb[n++] = (u32)(consts >> 32);
  cb[n++] = pm4(0x15, 4);
  cb[n++] = (w + 7) / 8, cb[n++] = (h + 7) / 8, cb[n++] = 1, cb[n++] = 0x41;
  /* RELEASE_MEM (gfx7 compute form): caches written back, then 32 bits of label */
  cb[n++] = pm4(0x49, 6);
  cb[n++] = (1u << 16) | (1u << 17) | (1u << 15) | (5u << 8) | 0x14;
  cb[n++] = 1u << 29;
  cb[n++] = (u32)label, cb[n++] = (u32)(label >> 32), cb[n++] = seq, cb[n++] = 0;
  return n;
}

static int setup(void) {
  if (g_m.w < 640 || g_m.w > 3840 || g_m.h < 360 || g_m.h > 2160) {
    LOG("mirror: unexpected main port size, no TV mirror");
    return -1;
  }
  g_m.mem = vr2_dalloc(0x10000, 0x10000);
  if (!g_m.mem)
    return -1;
  memcpy(g_m.mem, k_mirror_gcn, sizeof k_mirror_gcn);
  memcpy(g_m.mem + NV12_CODE, k_mirror_nv12_gcn, sizeof k_mirror_nv12_gcn);
  void *addrs[NBUF];
  for (int i = 0; i < NBUF; i++) {
    /* rows rounded to 8 (the dispatch covers whole 8x8 groups) */
    g_m.buf[i] = vr2_dalloc((size_t)g_m.pitch * ((g_m.h + 7) & ~7u) * 4, 0x10000);
    if (!g_m.buf[i])
      return -1;
    addrs[i] = g_m.buf[i];
  }
  g_first = g_vr.main_last_index + 1;
  if (g_first < 2)
    g_first = 2;
  if (g_first > 16 - NBUF)
    g_first = 16 - NBUF;
  int rc = hooks_register_buffers(g_m.port, g_first, addrs, NBUF, g_m.attr);
  LOG("mirror: %d buffers on the main port (pitch %u) -> 0x%x, at %p %p %p", NBUF, g_m.pitch, rc,
      g_m.buf[0], g_m.buf[1], g_m.buf[2]);
  return rc < 0 ? -1 : 0;
}

/* ---------------------------------------------------------------- a console run's picture of both eyes */
/* core/standin.h: when a run asks, the frame the game just handed over goes through the mirror's shader once more, each
 * eye's whole window (vr_eye_window) into its half of one linear buffer, B G R A. Only on request: nothing a frame. */
#define SHOT_EYE_W 960
#define SHOT_EYE_H 1080
#define SHOT_W (2 * SHOT_EYE_W)
static u8 *g_shot;
static void wait_drawn(const struct vr_frame *f);

/* the shader's sampling for `out_w` x `out_h` pixels over texture pixels x..x+w, y..y+h of a W x H texture */
static void shot_uv(struct consts *k, u32 x, u32 y, u32 w, u32 h, u32 W, u32 H) {
  const float du = (float)w / (float)SHOT_EYE_W / (float)W, dv = (float)h / (float)SHOT_EYE_H / (float)H;
  k->u0 = (float)x / (float)W + 0.5f * du, k->du = du;
  k->v0 = (float)y / (float)H + 0.5f * dv, k->dv = dv;
}

static int shot_eye(u8 *mem, struct consts *k, u32 *cb, volatile u32 *label, u32 *seq, const struct vr_layer *ly,
                    int eye) {
  const int flat = ly->kind == LAYER_SCREEN;
  const u32 *t = ly->tsharp[flat ? 0 : eye];
  const u32 W = tsharp_width(t), H = tsharp_height(t);
  if (W < 16 || H < 16)
    return STANDIN_SHOT_NO_FRAME;
  if (flat) {
    shot_uv(k, 0, 0, W, H, W, H);
  } else {
    struct eye_window ew;
    vr_eye_window(ly, eye, &ew);
    if (ew.w < 16 || ew.h < 16)
      return STANDIN_SHOT_NO_FRAME;
    shot_uv(k, ew.x, ew.y, ew.w, ew.h, W, H);
  }
  memcpy(k->tsharp, t, 32);
  k->tsharp[1] &= ~(0xfu << 26); /* as the TV's: the bytes as they are, sRGB-encoded */
  memcpy(k->sampler, ly->sampler, 16);
  const u64 out = (u64)g_shot + (u64)eye * SHOT_EYE_W * 4;
  k->vsharp[0] = (u32)out, k->vsharp[1] = (u32)(out >> 32) & 0xffff;
  k->vsharp[2] = SHOT_W * SHOT_EYE_H * 4 - (u32)eye * SHOT_EYE_W * 4;
  k->vsharp[3] = 0x24fac;
  k->pitch = SHOT_W * 4;
  const u32 s = ++*seq;
  u32 ndw = build_acb(cb, (u64)mem, K_MIRROR_GCN_VGPRS, K_MIRROR_GCN_SGPRS, (u64)k, (u64)label, s, SHOT_EYE_W,
                      SHOT_EYE_H);
  __asm__ volatile("mfence" ::: "memory");
  int rc = gen1_submit_acb(cb, ndw), done = 0;
  for (int i = 0; rc == 0 && i < 300 && !(done = *label == s); i++)
    sceKernelUsleep(100);
  return rc == 0 && done ? STANDIN_SHOT_OK : STANDIN_SHOT_GPU;
}

static void shot_take(u8 *mem, struct consts *k, u32 *cb, volatile u32 *label, u32 *seq, const struct vr_frame *f) {
  const u32 ask = __atomic_load_n(&g_standin.shot_ask, __ATOMIC_ACQUIRE);
  int err = STANDIN_SHOT_OK;
  if (!g_shot)
    g_shot = vr2_dalloc((size_t)SHOT_W * SHOT_EYE_H * 4, 0x10000);
  if (!g_shot) {
    err = STANDIN_SHOT_NO_MEMORY;
  } else {
    wait_drawn(f);
    for (int eye = 0; eye < 2 && err == STANDIN_SHOT_OK; eye++)
      err = shot_eye(mem, k, cb, label, seq, &f->layer[0], eye);
    if (err == STANDIN_SHOT_OK && f->layer[0].kind == LAYER_SCREEN)
      err = STANDIN_SHOT_FLAT;
  }
  g_standin_out.shot_w = SHOT_W, g_standin_out.shot_h = SHOT_EYE_H, g_standin_out.shot_pitch = SHOT_W;
  g_standin_out.shot_at = (u64)g_shot;
  g_standin_out.shot_err = err;
  static u32 told;
  LOG_FIRST(told, 4, "mirror: a picture of both eyes for the console run (%d) at %p", err, g_shot);
  __atomic_store_n(&g_standin_out.shot_done, ask, __ATOMIC_RELEASE);
  __atomic_fetch_add(&g_standin_out.serial, 1, __ATOMIC_RELEASE);
}

/* ---------------------------------------------------------------- the loop */
/* The flips the port still has to show (SceVideoOutFlipStatus: flipPendingNum), -1 when it doesn't say. The port takes
 * as many a second as the game set it to, and Blood & Truth has its at 30 for its 2D menus: the mirror's 38 filled the
 * queue (0x80290012) and it went on to the next buffer all the same, which was still queued or on the TV. So the TV
 * showed newer pictures, then older ones again, and pictures cut across (report 644, its showcase clip; 652). */
static int flips_pending(void) {
  u64 st[8] = {0};
  if (!sceVideoOutGetFlipStatus || sceVideoOutGetFlipStatus(g_m.port, st) != 0)
    return -1;
  return (int)(st[6] >> 32);
}

/* The game's GPU may still be drawing the frame it handed over: its label turns nonzero when it is done (vr2.c's
 * wait_label does the same for the headset). Games that never write it aren't waited for after a second of that. */
static void wait_drawn(const struct vr_frame *f) {
  static u32 never;
  if (!f->label || f->label_at_start || never >= 60)
    return;
  const u64 t0 = now_us();
  while (!*f->label && now_us() - t0 < 12000)
    sceKernelUsleep(500);
  never = *f->label ? 0 : never + 1;
}

static void *mirror_thread(void *arg) {
  (void)arg;
  /* the game's main port, and Hmd2's GPU queue (which the dispatch goes on) */
  for (u32 waited = 0; g_shared.cmd != CMD_QUIT && (g_m.port < 0 || !gen1_queue_ready());
       waited++) {
    /* The game set its main port up before the agent came in: it is the port it gave the PS VR
     * reprojection, with the buffers a PS4 game's TV picture has (1080p, 32-bit sRGB). */
    if (g_m.port < 0 && waited >= 20 && g_vr.display_vo > 0 && gen1_queue_ready()) {
      static const u32 k_attr[10] = {0x80000000u, 1, 0, 1920, 1080, 1920, 0, 0, 0, 0};
      LOG("mirror: the game's main port was set up before the agent came in: 0x%x, 1080p assumed",
          g_vr.display_vo);
      mirror_note_port(g_vr.display_vo, k_attr);
      if (g_vr.main_last_index < 3)
        g_vr.main_last_index = 3;
    }
    sceKernelUsleep(100000);
  }
  if (g_shared.cmd == CMD_QUIT || setup() != 0)
    return 0;
  u8 *mem = g_m.mem;
  struct consts *k = (struct consts *)(mem + 0x1000);
  u32 *cb = (u32 *)(mem + 0x2000);
  volatile u32 *label = (volatile u32 *)(mem + 0x3000);
  u32 last = g_vr.frame_w, seq = 0, cur = 0, errors = 0, shown = 0, refused = 0, stale = 0;
  u64 not_before = 0;
  int nv12 = 0;
  LOG("mirror: headset -> TV");
  while (g_shared.cmd != CMD_QUIT) {
    u32 w = g_vr.frame_w;
    if (w == last) {
      sceKernelUsleep(2000);
      continue;
    }
    last = w;
    struct vr_frame f = g_vr.frame[w & 3];
    const struct vr_layer *ly = &f.layer[0];
    if (tsharp_width(ly->tsharp[0]) < 256)
      continue; /* the game's 1x1 black "paused" picture: the TV keeps the last frame */
    if (standin_shot_wanted())
      shot_take(mem, k, cb, label, &seq, &f);
    /* the TV shows 60 a second: a faster game's frames in between are skipped (a flip queued
     * for each one fills the port's queue, 0x80290012) */
    if (now_us() - g_vr.mirror_flip_us < 15000)
      continue;
    /* one buffer on the TV, at most one queued: the third is free to draw into */
    if (flips_pending() > 1 || now_us() < not_before)
      continue;
    if (now_us() - g_vr.game_tv_flip_us < 300000) {
      static u32 nown;
      LOG_FIRST(nown, 1, "mirror: the game shows a TV picture of its own: no mirror while it does");
      continue;
    }
    void *sbuf;
    const u32 *sattr;
    nv12 = 0;
    if (social_frame(&sbuf, &sattr) &&
        (nv12 = social_tsharp(sbuf, sattr, k->tsharp, k->tsharp_c)) != 0) {
      nv12 = nv12 == 2;
      /* the game's own TV picture (separate mode): all of it, scaled to the TV */
      k->u0 = 0.5f / (float)g_m.w, k->du = 1.0f / (float)g_m.w;
      k->v0 = 0.5f / (float)g_m.h, k->dv = 1.0f / (float)g_m.h;
      memcpy(k->sampler, ly->sampler, 16);
      goto dispatch;
    }
    if (ly->kind == LAYER_SCREEN) { /* a 2D picture in VR: all of it */
      memcpy(k->tsharp, ly->tsharp[0], 32);
      k->tsharp[1] &= ~(0xfu << 26);
      memcpy(k->sampler, ly->sampler, 16);
      k->u0 = 0.5f / (float)g_m.w, k->du = 1.0f / (float)g_m.w;
      k->v0 = 0.5f / (float)g_m.h, k->dv = 1.0f / (float)g_m.h;
      goto dispatch;
    }
    /* the left eye maps tan(x) to u = offset + tan * scale (v likewise, down = +) */
    float tx = HALF_TAN_X, ty = HALF_TAN_X * (float)g_m.h / (float)g_m.w;
    float sx = ly->uv[0].scale_x, sy = ly->uv[0].scale_y;
    float dtx = 2 * tx / (float)g_m.w, dty = 2 * ty / (float)g_m.h;
    memcpy(k->tsharp, ly->tsharp[0], 32);
    k->tsharp[1] &= ~(0xfu << 26); /* sRGB -> UNORM: the display buffer is sRGB-encoded too */
    memcpy(k->sampler, ly->sampler, 16);
    k->u0 = ly->uv[0].offset_x + sx * (-tx + 0.5f * dtx), k->du = sx * dtx;
    k->v0 = ly->uv[0].offset_y + sy * (-ty + 0.5f * dty), k->dv = sy * dty;
    wait_drawn(&f);
  dispatch:;
    u64 out = (u64)g_m.buf[cur];
    k->vsharp[0] = (u32)out, k->vsharp[1] = (u32)(out >> 32) & 0xffff;
    k->vsharp[2] = g_m.pitch * ((g_m.h + 7) & ~7u) * 4;
    k->vsharp[3] = 0x24fac; /* 32-bit UINT, x y z w */
    k->pitch = g_m.pitch * 4;
    seq++;
    u32 ndw = nv12 ? build_acb(cb, (u64)mem + NV12_CODE, K_MIRROR_NV12_GCN_VGPRS,
                               K_MIRROR_NV12_GCN_SGPRS, (u64)k, (u64)label, seq, g_m.w, g_m.h)
                   : build_acb(cb, (u64)mem, K_MIRROR_GCN_VGPRS, K_MIRROR_GCN_SGPRS, (u64)k,
                               (u64)label, seq, g_m.w, g_m.h);
    __asm__ volatile("mfence" ::: "memory");
    int rc = gen1_submit_acb(cb, ndw);
    int done = 0;
    for (int i = 0; rc == 0 && i < 300 && !(done = *label == seq); i++)
      sceKernelUsleep(100);
    if (rc != 0 || !done) {
      if (errors++ < 8)
        LOG("mirror: frame %u: submit 0x%x, %s", seq, rc, done ? "done" : "GPU timed out");
      if (rc == 0 && !done && errors <= 2)
        gen1_log_last("mirror timed out");
      if (errors > 30) {
        LOG("mirror: giving up");
        return 0;
      }
      continue;
    }
    /* The queue was busy so long that the game has handed over a newer frame: it may be drawing into this one's
     * texture again. The next one, then (but not for ever: a slow GPU still gets a picture on the TV). */
    if (g_vr.frame_w != w && stale < 3) {
      stale++;
      continue;
    }
    stale = 0;
    /* flip_arg as PS VR's reprojection gave it: the game's frame */
    rc = sceVideoOutSubmitFlip(g_m.port, g_first + (s32)cur, 1, f.flip_arg);
    g_vr.mirror_flip_us = now_us();
    if (rc != 0) {
      /* not taken: this buffer is drawn into again, two refreshes of a 60 Hz TV from now */
      not_before = now_us() + 33000;
      if (refused++ < 8)
        LOG("mirror: flip -> 0x%x (%d pending)", rc, flips_pending());
      continue;
    }
    shown++;
    if (shown == 1 || shown % 7200 == 0)
      LOG("mirror: frame %u on the TV (u %f+%f v %f+%f), %u drawn, %u flips refused", shown, k->u0, k->du, k->v0, k->dv,
          seq, refused);
    cur = (cur + 1) % NBUF;
  }
  return 0;
}

void mirror_start(void) {
  u8 attr[64], thr[16];
  scePthreadAttrInit(attr);
  scePthreadAttrSetstacksize(attr, 128 * 1024);
  int rc = scePthreadCreate(thr, attr, mirror_thread, 0, "TGOVR TV");
  scePthreadAttrDestroy(attr);
  if (rc)
    LOG("mirror: thread -> 0x%x", rc);
}
