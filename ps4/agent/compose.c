/* The game's pictures into eye pictures of our own (gpu/compose.c on Hmd2's GPU queue), which Hmd2
 * then puts on the panel. Every frame goes this way unless the title's profile sends its plain eye
 * pairs to Hmd2 as they are (PROFILE_DIRECT): more eye textures than the VR port has buffers for,
 * overlays, WideNear's two pictures, 2D VR screens, flipped Unity eyes all need it anyway.
 *
 * Resolution (research/06 section 5, 8): a PS4 game draws its eyes at its own size (Beat Saber
 * 1344x1512, Astro Bot 1440x1536: 9-13 px/deg in the middle of PS VR's view) and nothing in the API
 * makes it draw more. The panel shows 22 px/deg there. So the eye picture here is made at the
 * panel's density times a scale (1.3 when the memory is there: Hmd2's own bilinear step then blurs
 * less, measured on the panel in 7b), over PS VR2's own field of view and 5 degrees more each way
 * (reprojection of a 30 fps game must not run off its edge: past it Hmd2's table path draws black),
 * spread over angle as PS VR2's lens is (warp.h, the warp PS5XR hands Hmd2), and the game's picture
 * is upscaled into it once (gpu/compose.c: Lanczos-3 kept from ringing, chosen by measurement).
 * Hmd2 un-warps it with the per-eye tables registered with the buffers (vr2.c). The pictures hold the display-encoded values (sRGB textures
 * are read as UNORM: Hmd2's reprojection writes what it samples straight into the headset buffer),
 * in 2_10_10_10 like the headset buffer, half the memory of the old RGBA16F at more precision than
 * the games' 8-bit pictures have.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "compose_gcn.h"
#include "psvr1_optics.h"
#include "warp.h"

/* gpu/compose.c struct ck_layer */
struct cc_layer {
  u32 tsharp[8];
  u32 sampler[4];
  float sx, ox, sy, oy;
  float amul, aadd;
  float cellx, celly;
  float rmul, radd;
  float tw, th;
  float x0, y0, x1, y1;
  u32 filter, filter0, pad[2];
};
/* gpu/compose.c struct ck */
struct cc {
  u32 out[8], colu[8], rowv[8];
  u32 w, h, nlayers;
  float grid;
  float tx0, tdx, ty0, tdy;
  float minc[3];
  float split;
  float contrast, inv_gamma, lift, black;
  float gain[3], saturation;
  u32 look, menu, pad1[2];
  float area[4], blind[2], pad2[2];
  struct cc_layer layer[VR_MAX_LAYERS];
  u32 panel[8], panels[4];
  float prow[3][4];
};
_Static_assert(sizeof(struct cc_layer) == 128, "cc layer");
_Static_assert(__builtin_offsetof(struct cc, w) == 96, "cc header");
_Static_assert(__builtin_offsetof(struct cc, minc) == 128, "cc header");
_Static_assert(__builtin_offsetof(struct cc, gain) == 160, "cc header");
_Static_assert(__builtin_offsetof(struct cc, look) == 176, "cc header");
_Static_assert(__builtin_offsetof(struct cc, area) == 192, "cc header");
_Static_assert(__builtin_offsetof(struct cc, layer) == 224, "cc header");
_Static_assert(__builtin_offsetof(struct cc, panel) == 736, "cc panel");
_Static_assert(__builtin_offsetof(struct cc, prow) == 784, "cc panel");

#define WARP_K 1.3          /* the warp's strength (warp.h) */
#define MARGIN_DEG 5.0      /* past PS VR2's field of view, each way */
#define PANEL_PX_DEG 21.85  /* the panel straight ahead (research/06 7b, measured) */
#define TABLE_MAX 4096      /* entries a table may hold (an 8192 px eye is far past any scale here) */
#define KEEP_FREE (16u << 20) /* of the reserve, after the eye pictures */
/* Without a reserve the pictures come from the game's own memory, which it may still want: no more
 * than the old game-sized RGBA16F pairs took (65-72 MB), and 64 MB of it left free */
#define GAME_MEM_MOST (72u << 20)
#define GAME_MEM_KEEP (64u << 20)
/* the scales tried, largest first, until the memory is there; 1.6 only with PROFILE_COMPOSE_1_6
 * (research/06 5a: +0.1-0.2 dB over 1.3x for 1.5x the memory and GPU time) */
static const float k_scales[] = {1.6f, 1.3f, 1.15f, 1.0f, 0.85f, 0.7f};

/* g_c.mem: the shader, then the two eyes' constants, the command buffer and the label */
#define CONSTS_AT 0x8000
#define CB_AT 0x9000
#define LABEL_AT 0xa000

static struct {
  u8 *mem;      /* shader, 2 constant blocks, command buffer, label */
  u32 *tables;  /* per eye: Hmd2's across and down tables, our column and row tables */
  u32 seq;
  u32 w, h;     /* the eye pictures */
  float scale;
  struct warp_axis axis[2][2]; /* eye, across/down: the window's edges (with the margin) */
  float fov[2][4];             /* eye: left, right, up, down tangents of that window */
  u32 hmd2_t[2][2][8];         /* Hmd2's tables as gfx10 T#s (vr2.c registers them) */
  u32 col_t[2][8], row_t[2][8];
  int warp;
  u32 filter;
} g_c;

/* The player's upscaler (core/vrset.h `upscale`) as gpu/compose.c's filter; 0 (auto) = `own`, what TGOVR picks */
static u32 compose_upscale(float set, u32 own) {
  static const u8 k_filter[5] = {0, 0 /* bilinear */, 3 /* Catmull-Rom */, 2 /* Lanczos-3 */, 1 /* FSR 1's EASU */};
  u32 i = (u32)set;
  return i >= 1 && i <= 4 ? k_filter[i] : own;
}

/* a colour control, an upscaler, the blinders, the menu or the performance view: only the compositor does those */
int compose_wanted(void) {
  if (menu_showing())
    return 1;
  vrset_look k;
  float v[VRSET_N];
  for (int i = 0; i < VRSET_N; i++)
    v[i] = setting(i);
  return vrset_look_of(v, &k) || v[VRSET_UPSCALE] >= 1 || v[VRSET_BLINDERS] != 0 || v[VRSET_DOUBLE] != 0;
}

/* The upscale for the next passes (gpu/compose.c filter: 2 Lanczos-3 over 6x6 texels, 0 one bilinear sample).
 * DRIVECLUB VR (reports 191, 275) left the compositor so little of the GPU that a pass took 9.4-9.8 ms (3 ms in
 * light games) while a quarter of the refreshes showed a frame again: its 60 fps came out at 43. Once a pass takes
 * more than half a refresh and 10% or more of the refreshes go without a new frame, Lanczos-3's 36 reads a pixel
 * step down to one, once, for the rest of the game. A game that keeps its rate keeps Lanczos-3 however long a pass
 * takes (Statik: 6.5 ms, no frame missed), and a title profile's own filter choice stays. */
static u32 compose_filter_next(u32 filter, int profile_chose, u64 avg_us, u32 refresh_hz, u32 again_pct) {
  u64 half_refresh = 500000u / (refresh_hz ? refresh_hz : 120);
  return filter == 2 && !profile_chose && avg_us > half_refresh && again_pct >= 10 ? 0 : filter;
}

static u32 pm4(u32 op, u32 body) { return 0xc0000000u | ((body - 1) << 16) | (op << 8); }

/* GCN T# of one of our linear 2D textures (tiling index 8), pitch in pixels:
 * data/number format 9/0 = 2_10_10_10 UNORM (eye pictures), 10/0 = RGBA8 UNORM (lens masks) */
static void make_tsharp_fmt(u32 t[8], u64 base, u32 w, u32 h, u32 pitch, u32 dfmt, u32 nfmt) {
  t[0] = (u32)(base >> 8);
  t[1] = (u32)((base >> 40) & 0xff) | (dfmt << 20) | (nfmt << 26);
  t[2] = (w - 1) | ((h - 1) << 14) | (4u << 28);
  t[3] = 0xfacu | (8u << 20) | (9u << 28);
  t[4] = (pitch - 1) << 13;
  t[5] = t[6] = t[7] = 0;
}

/* the same for an RGBA8 picture of ours (menu.c) */
void compose_rgba_tsharp(u32 t[8], u64 base, u32 w, u32 h, u32 pitch) { make_tsharp_fmt(t, base, w, h, pitch, 10, 0); }

/* GCN T# of a 1D 32-bit float table (our column and row tables): X only */
static void make_table_gcn(u32 t[8], u64 base, u32 n) {
  t[0] = (u32)(base >> 8);
  t[1] = (u32)((base >> 40) & 0xff) | (4u << 20) | (7u << 26);
  t[2] = (n - 1) | (4u << 28);
  t[3] = 4u | (8u << 20) | (8u << 28);
  t[4] = (((n + 63) & ~63u) - 1) << 13;
  t[5] = t[6] = t[7] = 0;
}

/* gfx10 T# of a 1D 32_FLOAT table, the words Call of the Mountain's own tables have (research/06
 * section 3; PS5XR psvr2.c tsharp_table). Hmd2 sets its size to the frame's eye size each frame;
 * gen1.c turns it into a GCN one for the translated shader. */
static void make_table_gfx10(u32 t[8], u64 base, u32 n) {
  memset(t, 0, 32);
  t[0] = (u32)(base >> 8);
  t[1] = (u32)((base >> 40) & 0xff) | (22u << 20) | (((n - 1) & 3u) << 30);
  t[2] = ((n - 1) >> 2) & 0xfffu;
  t[3] = 4u | (8u << 28);
  t[5] = 0x00700000;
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
        /* a soft edge, not PS VR's outline (user 11-07: black rim, two semicircles) */
        float tx = -MASK_TAN + 2.0f * MASK_TAN * ((float)i + 0.5f) / MASK_N;
        float ty = -MASK_TAN + 2.0f * MASK_TAN * ((float)j + 0.5f) / MASK_N;
        p[3] = (u8)(psvr1_soft_edge(e, tx, ty) * 255.0f + 0.5f);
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

/* The window each eye picture covers: PS VR2's field of view (Hmd2's own tangents: out, in, top,
 * bottom of the left eye), MARGIN_DEG more each way; the warp over it, and the picture size that
 * holds PANEL_PX_DEG * scale pixels a degree straight ahead. */
static void window_init(const float hmd2_fov[4], float scale, int warp, u32 *w, u32 *h) {
  float f[4] = {hmd2_fov[0], hmd2_fov[1], hmd2_fov[2], hmd2_fov[3]};
  if (!(f[0] > 0.5f && f[0] < 4 && f[1] > 0.5f && f[1] < 4 && f[2] > 0.5f && f[2] < 4 && f[3] > 0.5f && f[3] < 4)) {
    static const float k_psvr2[4] = {1.8418f, 0.9472f, 1.3290f, 1.3290f}; /* measured 10-31 */
    LOG("compose: Hmd2's field of view %f %f %f %f unusable: PS VR2's measured one instead", f[0], f[1], f[2], f[3]);
    memcpy(f, k_psvr2, sizeof f);
  }
  double k = warp ? WARP_K : 0.0;
  for (int e = 0; e < 2; e++) {
    double left = warp_widen(e ? f[1] : f[0], MARGIN_DEG), right = warp_widen(e ? f[0] : f[1], MARGIN_DEG);
    double up = warp_widen(f[2], MARGIN_DEG), down = warp_widen(f[3], MARGIN_DEG);
    warp_axis_set(&g_c.axis[e][0], left, right, k);
    warp_axis_set(&g_c.axis[e][1], up, down, k);
    g_c.fov[e][0] = (float)left, g_c.fov[e][1] = (float)right, g_c.fov[e][2] = (float)up, g_c.fov[e][3] = (float)down;
  }
  double nw = warp_n_for(&g_c.axis[0][0], PANEL_PX_DEG * scale);
  double nh = warp_n_for(&g_c.axis[0][1], PANEL_PX_DEG * scale);
  *w = ((u32)(nw + 0.5) + 7) & ~7u;
  *h = ((u32)(nh + 0.5) + 7) & ~7u;
  if (*w > TABLE_MAX)
    *w = TABLE_MAX;
  if (*h > TABLE_MAX)
    *h = TABLE_MAX;
}

static size_t target_bytes(u32 w, u32 h) { return (size_t)((w + 63) & ~63u) * h * 4 * 2; }

/* The eye pictures (n pairs), their tables and the shader. The scale is the largest of k_scales
 * whose pictures leave KEEP_FREE of the reserve (or of the free direct memory without one). */
int compose_init(const float hmd2_fov[4], struct compose_target *t, u32 n) {
  if (!g_c.mem) {
    g_c.mem = vr2_dalloc(0x10000, 0x10000);
    if (!g_c.mem)
      return -1;
    _Static_assert(sizeof k_compose_gcn <= CONSTS_AT, "the compose shader outgrew its space");
    memcpy(g_c.mem, k_compose_gcn, sizeof k_compose_gcn);
  }
  if (!g_c.tables) {
    g_c.tables = vr2_dalloc(2 * 4 * TABLE_MAX * 4, 0x10000);
    if (!g_c.tables)
      return -1;
  }
  g_c.warp = !(vr_profile() & PROFILE_NO_WARP);
  g_c.filter = vr_profile() & PROFILE_BILINEAR ? 0 : vr_profile() & PROFILE_EASU ? 1 : 2;
  size_t room = vr2_room(), keep = KEEP_FREE, most = (size_t)-1;
  if (!vr2_has_reserve())
    keep = GAME_MEM_KEEP, most = GAME_MEM_MOST;
  u32 w = 0, h = 0;
  float scale = 0;
  for (u32 i = vr_profile() & PROFILE_COMPOSE_1_6 ? 0 : 1; i < sizeof k_scales / sizeof k_scales[0]; i++) {
    /* without the warp a rectilinear picture holds the middle's density only at 1.5x the pixels
     * across: kept to the old pictures' size instead (2048 at most) */
    float s = g_c.warp ? k_scales[i] : k_scales[i] * 0.5f;
    window_init(hmd2_fov, s, g_c.warp, &w, &h);
    size_t need = target_bytes(w, h) * n + (n > 2 ? made_bytes(w, h) : 0);
    if (n > 2 && k_scales[i] < 0.8f)
      return -2; /* a softer picture is too much for it */
    if ((need + keep <= room && need <= most) || i + 1 == sizeof k_scales / sizeof k_scales[0]) {
      scale = s;
      break;
    }
  }
  u32 pitch = (w + 63) & ~63u;
  for (u32 i = 0; i < n; i++) {
    size_t eye = (size_t)pitch * h * 4;
    t[i].mem = vr2_dalloc(eye * 2, 0x10000);
    if (!t[i].mem) {
      LOG("compose: no memory for %ux%u eye pictures (%lu MB free)", w, h, (unsigned long)(room >> 20));
      return -1;
    }
    t[i].w = w, t[i].h = h, t[i].pitch = pitch;
    for (int e = 0; e < 2; e++) {
      make_tsharp_fmt(t[i].tsharp[e], (u64)t[i].mem + eye * e, w, h, pitch, 9, 0);
      gen1_note_game_tsharp(t[i].tsharp[e]); /* Hmd2 keeps it as it is (gen1.c) */
    }
  }
  g_c.w = w, g_c.h = h, g_c.scale = scale;
  /* per eye, 4 tables of TABLE_MAX floats: Hmd2's across and down, our column and row */
  for (int e = 0; e < 2; e++) {
    float *tab = (float *)g_c.tables + (size_t)e * 4 * TABLE_MAX;
    warp_hmd2_table(&g_c.axis[e][0], tab, w);
    warp_hmd2_table(&g_c.axis[e][1], tab + TABLE_MAX, h);
    warp_pixel_table(&g_c.axis[e][0], tab + 2 * TABLE_MAX, w);
    warp_pixel_table(&g_c.axis[e][1], tab + 3 * TABLE_MAX, h);
    make_table_gfx10(g_c.hmd2_t[e][0], (u64)tab, w);
    make_table_gfx10(g_c.hmd2_t[e][1], (u64)(tab + TABLE_MAX), h);
    make_table_gcn(g_c.col_t[e], (u64)(tab + 2 * TABLE_MAX), w);
    make_table_gcn(g_c.row_t[e], (u64)(tab + 3 * TABLE_MAX), h);
  }
  double gx = 1.0 / warp_du_dw_centre(&g_c.axis[0][0]), gy = 1.0 / warp_du_dw_centre(&g_c.axis[0][1]);
  LOG("compose: %u pairs of %ux%u eye pictures (pitch %u, 2_10_10_10, %lu MB of %lu free): %.2fx the panel's "
      "%.1f px/deg straight ahead (%.1f across, %.1f down), warp %.1f (%.2fx / %.2fx a flat picture's middle), "
      "view %.4f %.4f %.4f %.4f, %s",
      n, w, h, pitch, (unsigned long)((target_bytes(w, h) * n) >> 20), (unsigned long)(room >> 20),
      (double)scale, PANEL_PX_DEG, warp_px_per_deg(&g_c.axis[0][0], w), warp_px_per_deg(&g_c.axis[0][1], h),
      g_c.warp ? WARP_K : 0.0, gx, gy, (double)g_c.fov[0][0], (double)g_c.fov[0][1], (double)g_c.fov[0][2],
      (double)g_c.fov[0][3], g_c.filter == 2 ? "Lanczos-3 upscale" : g_c.filter ? "EASU upscale" : "bilinear");
  LOG("compose: eye pictures at %p, %p; tables at %p", t[0].mem, n > 1 ? t[1].mem : 0, g_c.tables);
  if (!g_mask.tried)
    mask_init();
  return 0;
}

/* One more pair like compose_init's, where the game has no use for the memory; -1: there is none */
int compose_another(struct compose_target *t) {
  const u32 w = g_c.w, h = g_c.h, pitch = (w + 63) & ~63u;
  const size_t eye = (size_t)pitch * h * 4;
  u8 *mem = w ? vr2_spare_take(eye * 2) : 0;
  LOG("compose: a third pair (%lu MB) above the game's memory: %s", (unsigned long)(eye * 2 >> 20), mem ? "yes" : "no room");
  if (!mem)
    return -1;
  t->mem = mem, t->w = w, t->h = h, t->pitch = pitch;
  for (int e = 0; e < 2; e++) {
    make_tsharp_fmt(t->tsharp[e], (u64)mem + eye * (u64)e, w, h, pitch, 9, 0);
    gen1_note_game_tsharp(t->tsharp[e]);
  }
  return 0;
}

const struct warp_axis *compose_axes(void) { return &g_c.axis[0][0]; }

/* Hmd2's tables for the registered layers: 1 and their T#s (eye, across/down), 0 without the warp */
int compose_hmd2_tables(u32 t[2][2][8]) {
  if (!g_c.warp || !g_c.w)
    return 0;
  memcpy(t, g_c.hmd2_t, sizeof g_c.hmd2_t);
  return 1;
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
  c->cellx = c->celly = 1e30f;
  if (l->kind == LAYER_NEAR)
    near_cell(f, l, eye, &c->cellx, &c->celly);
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
    LOG_FIRST(n, 2, "compose: eye %d near picture covers tan +-%f x +-%f", eye, c->cellx, c->celly);
  /* the texels this eye may read: its window (vr2.c; a shared texture's half, a dynamic resolution
   * game's drawn part), the whole texture for a 2D screen */
  u32 tw = tsharp_width(l->tsharp[eye]), th = tsharp_height(l->tsharp[eye]);
  c->tw = (float)tw, c->th = (float)th;
  if (l->kind == LAYER_SCREEN) {
    c->x0 = c->y0 = 0, c->x1 = (float)tw, c->y1 = (float)th;
  } else {
    struct eye_window w;
    vr_eye_window(l, eye, &w);
    c->x0 = (float)w.x, c->y0 = (float)w.y, c->x1 = (float)(w.x + w.w), c->y1 = (float)(w.y + w.h);
  }
  if (l->kind == LAYER_NEAR && c->cellx < 1e29f) {
    /* a near picture reads only its own cell of a shared texture */
    float ua = c->ox - c->cellx * absf(c->sx), ub = c->ox + c->cellx * absf(c->sx);
    float va = c->oy - c->celly * absf(c->sy), vb = c->oy + c->celly * absf(c->sy);
    float xa = (float)(int)(ua * (float)tw), xb = (float)(int)(ub * (float)tw + 0.999f);
    float ya = (float)(int)(va * (float)th), yb = (float)(int)(vb * (float)th + 0.999f);
    c->x0 = xa > c->x0 ? xa : c->x0, c->x1 = xb < c->x1 ? xb : c->x1;
    c->y0 = ya > c->y0 ? ya : c->y0, c->y1 = yb < c->y1 ? yb : c->y1;
    if (c->x1 <= c->x0 || c->y1 <= c->y0)
      c->x0 = 0, c->y0 = 0, c->x1 = (float)tw, c->y1 = (float)th;
  }
  /* A 2D MSAA texture (T# type 14, an array of them 15) reads black through image_load.2d, which the Lanczos
   * and EASU paths use: Minecraft 469's Start2dVr screen (`L base 0x400234880000 1920x1080 dfmt 10 nfmt 0 tile
   * 10 type 14`) composed black with a pixel row while the TV mirror, which samples the same T#, showed it.
   * Such a layer takes the sampling path (filter 0), the same read as the mirror. */
  const u32 ttype = c->tsharp[3] >> 28;
  c->filter = ttype == 14 || ttype == 15 ? 0 : compose_upscale(setting(VRSET_UPSCALE), g_c.filter);
  c->filter0 = ttype == 14 || ttype == 15 ? 0 : g_c.filter;
  static u32 nmsaa;
  if (ttype == 14 || ttype == 15)
    LOG_FIRST(nmsaa, 1, "compose: layer %u is a multisampled texture (T# type %u): sampled, not loaded", i, ttype);
}

/* 2D VR: the picture on a virtual screen; its field of view is the screen's */
#define SCREEN_HALF_TAN_X 0.40f /* a 16:9 screen 2 m away, 1.6 m wide */

/* The eye windows a frame goes to Hmd2 with: the whole eye picture, over PS VR2's view (with the
 * margin), or the screen's for 2D VR. */
void compose_windows(const struct vr_frame *f, const struct compose_target *t, struct eye_window out[2]) {
  for (int e = 0; e < 2; e++) {
    out[e].x = out[e].y = 0, out[e].w = t->w, out[e].h = t->h;
    if (f->layer[0].kind == LAYER_SCREEN) {
      u32 tw = tsharp_width(f->layer[0].tsharp[0]), th = tsharp_height(f->layer[0].tsharp[0]);
      out[e].left = out[e].right = SCREEN_HALF_TAN_X;
      out[e].up = out[e].down = SCREEN_HALF_TAN_X * (float)th / (float)(tw ? tw : 1);
    } else {
      out[e].left = g_c.fov[e][0], out[e].right = g_c.fov[e][1];
      out[e].up = g_c.fov[e][2], out[e].down = g_c.fov[e][3];
    }
  }
}

int compose_frame(const struct vr_frame *f, const struct compose_target *t,
                  struct eye_window out[2]) {
  static int broken; /* a pass that never finished: no more passes this session */
  if (broken || !g_c.mem || !f->nlayers || !gen1_queue_ready())
    return -1;
  struct cc *k[2] = {(struct cc *)(g_c.mem + CONSTS_AT), (struct cc *)(g_c.mem + CONSTS_AT + 0x400)};
  _Static_assert(sizeof(struct cc) <= 0x400, "compose constants");
  u32 *cb = (u32 *)(g_c.mem + CB_AT);
  volatile u32 *label = (volatile u32 *)(g_c.mem + LABEL_AT);
  u64 consts[2];
  u32 groups[2][2];
  compose_windows(f, t, out);
  const struct vr_layer *base = &f->layer[0];
  vrset_look look;
  float set[VRSET_N];
  for (int i = 0; i < VRSET_N; i++)
    set[i] = setting(i);
  const int graded = vrset_look_of(set, &look);
  float area[4] = {0, 0, 0, -1};
  if (base->kind != LAYER_SCREEN)
    gaze_area(area);
  float blind[2];
  comfort_cone(base->kind == LAYER_SCREEN, blind);
  for (int e = 0; e < 2; e++) {
    struct cc *c = k[e];
    memset(c, 0, sizeof *c);
    u64 dst = (u64)t->mem + (u64)t->pitch * t->h * 4 * e;
    make_tsharp_fmt(c->out, dst, t->w, t->h, t->pitch, 9, 0);
    memcpy(c->colu, g_c.col_t[e], 32);
    memcpy(c->rowv, g_c.row_t[e], 32);
    c->w = t->w, c->h = t->h;
    c->grid = vr_profile() & PROFILE_COMPOSE_GRID ? 10.0f : 0.0f;
    c->nlayers = f->nlayers < VR_MAX_LAYERS ? f->nlayers : VR_MAX_LAYERS;
    for (int i = 0; i < 3; i++)
      c->minc[i] = g_vr.min_color[i];
    for (u32 i = 0; i < c->nlayers; i++)
      layer_consts(&c->layer[i], f, i, e);
    if (base->kind == LAYER_SCREEN) {
      /* the "tangent" is the picture's own u, v */
      c->tx0 = 0, c->tdx = 1, c->ty0 = 0, c->tdy = 1;
      c->layer[0].sx = 1, c->layer[0].ox = 0, c->layer[0].sy = 1, c->layer[0].oy = 0;
    } else {
      c->tx0 = -out[e].left, c->tdx = out[e].left + out[e].right;
      c->ty0 = -out[e].up, c->tdy = out[e].up + out[e].down;
    }
    c->menu = (u32)menu_panel(f, e, c->panel, c->panels, c->prow);
    memcpy(c->area, area, sizeof c->area);
    memcpy(c->blind, blind, sizeof c->blind);
    c->look = (u32)graded;
    c->contrast = look.contrast, c->inv_gamma = look.inv_gamma, c->lift = look.lift, c->black = look.black;
    memcpy(c->gain, look.gain, sizeof c->gain);
    c->saturation = look.saturation;
    if (set[VRSET_COMPARE] != 0) { /* the sides change straight ahead (the middle of a flat screen) */
      double ahead = base->kind == LAYER_SCREEN ? 0.5 : (double)out[e].left / (double)(out[e].left + out[e].right);
      c->split = (float)((g_c.warp ? warp_w(&g_c.axis[e][0], ahead) : ahead) * t->w);
    }
    consts[e] = (u64)c;
    groups[e][0] = (t->w + 7) / 8, groups[e][1] = (t->h + 7) / 8;
  }
  u32 seq = ++g_c.seq;
  u32 ndw = build(cb, (u64)g_c.mem, consts, groups, (u64)label, seq);
  __asm__ volatile("mfence" ::: "memory");
  u64 t0 = now_us();
  int rc = gen1_submit_acb(cb, ndw);
  int done = 0;
  for (int i = 0; rc == 0 && i < 400 && !(done = *label == seq); i++)
    vr2_nap(50);
  static u32 errors;
  if ((rc != 0 || !done) && errors++ < 8)
    LOG("compose: frame %u: submit 0x%x, %s", seq, rc, done ? "done" : "GPU timed out");
  if (rc == 0 && !done && errors <= 2)
    gen1_log_last("compose timed out");
  if (rc == 0 && !done) {
    for (int i = 0; i < 20000 && *label != seq; i++) /* up to 1 s more */
      vr2_nap(50);
    if (*label != seq) {
      broken = 1;
      LOG("compose: the GPU never finished a pass: composing stops");
    }
  }
  /* how long a pass takes, submit to done (an upper bound: the CPU polls every 50 us), every 10 s */
  static u64 sum, worst, n, at;
  if (rc == 0 && done) {
    u64 d = now_us() - t0;
    perf_ours((u32)d);
    perf_sizes(f, t->w, t->h);
    sum += d, n++, worst = d > worst ? d : worst;
    if (!at)
      at = t0;
    if (t0 - at >= 10000000) {
      LOG("compose: %lu passes, %lu us each (worst %lu) for 2 x %ux%u", (unsigned long)n,
          (unsigned long)(sum / n), (unsigned long)worst, t->w, t->h);
      u32 next = compose_filter_next(g_c.filter, (vr_profile() & (PROFILE_BILINEAR | PROFILE_EASU)) != 0 ||
                                                       set[VRSET_UPSCALE] >= 1, sum / n,
                                     g_vr.refresh_hz, g_frames_again_pct);
      if (next != g_c.filter) {
        LOG("compose: a pass takes %lu us, more than half a refresh, and %u%% of the refreshes showed a frame again: "
            "one bilinear sample from now, not Lanczos-3", (unsigned long)(sum / n), g_frames_again_pct);
        g_c.filter = next;
      }
      sum = worst = n = 0, at = t0;
    }
  }
  return rc == 0 && done ? 0 : -1;
}
