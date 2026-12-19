/* TGOVR's compositor (ps4/gpu/compose.c, the code that runs on the GPU) and its warp
 * (ps4/agent/warp.h) on the host, with Hmd2's table lookup and bilinear sampling simulated as
 * libSceHmd2's FSR branch does them (research/06 section 3).
 *
 * Always: the geometry. A game's eye texture (PS VR's field of view, a game's uv mapping) is
 * composed into the warped eye picture the agent makes, and every simulated panel ray then reads,
 * through Hmd2's tables, what the game's own texture holds at that ray: a smooth picture to 1/1000,
 * an edge at the same place to a twentieth of a panel pixel, both eyes, the frame's corners.
 *
 * With GVR_COMPOSE_REFS=<ppm>[:<ppm>...] (3840x2160 pictures; none are in the repo): the picture
 * quality each way gives. A reference picture is the scene, spread over +-0.45 tangent around the
 * view's middle (75 px/deg); the game draws it at its own size, each texel the average of the scene
 * under it; the panel is 21.85 px/deg (measured, research/06 7b) and its ideal picture is the scene
 * averaged under each panel pixel. Compared with the ideal over the middle 30 degrees (PSNR, SSIM):
 * the old way (Hmd2 samples the game's texture), compose at several output scales with one bilinear
 * sample, EASU, and two other upscalers for reference (Catmull-Rom, Lanczos-3, host only).
 *
 *   cc -O2 -I ps4/agent tests/ps4/test_compose.c -lm && ./a.out
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../ps4/gpu/compose.c"
#include "warp.h"
#include "gaze.h"
#include "vrset.h"

/* ---------------------------------------------------------------- textures (a T# = an index) */
struct img {
  int w, h;
  float4 *px;
  float *f; /* 1D float tables */
};
static struct img g_im[8];
enum { T_GAME, T_OUT, T_COLU, T_ROWV };
static int g_bad_load;

static float4 at(const struct img *m, int x, int y) {
  x = x < 0 ? 0 : x >= m->w ? m->w - 1 : x, y = y < 0 ? 0 : y >= m->h ? m->h - 1 : y;
  return m->px[(size_t)y * m->w + x];
}
float4 LOAD_host(int8 t, int x, int y) {
  const struct img *m = &g_im[t[0]];
  if (x < 0 || y < 0 || x >= m->w || y >= m->h)
    g_bad_load++;
  return at(m, x, y);
}
float LOAD1_host(int8 t, int x) {
  const struct img *m = &g_im[t[0]];
  if (x < 0 || x >= m->w)
    g_bad_load++;
  return m->f[x < 0 ? 0 : x >= m->w ? m->w - 1 : x];
}
static float4 bilinear(const struct img *m, float u, float v) { /* clamped to the edge */
  float x = u * m->w - 0.5f, y = v * m->h - 0.5f;
  int x0 = (int)floorf(x), y0 = (int)floorf(y);
  float fx = x - x0, fy = y - y0;
  return (at(m, x0, y0) * (1 - fx) + at(m, x0 + 1, y0) * fx) * (1 - fy) +
         (at(m, x0, y0 + 1) * (1 - fx) + at(m, x0 + 1, y0 + 1) * fx) * fy;
}
float4 SAMPLE_host(int8 t, int4 s, float u, float v) {
  (void)s;
  return bilinear(&g_im[t[0]], u, v);
}
/* the eye picture is 2_10_10_10 UNORM */
void STORE_host(float4 c, int8 t, int x, int y) {
  struct img *m = &g_im[t[0]];
  for (int i = 0; i < 4; i++)
    c[i] = roundf((c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i]) * 1023.0f) / 1023.0f;
  m->px[(size_t)y * m->w + x] = c;
}
static void img_alloc(struct img *m, int w, int h) {
  free(m->px);
  m->w = w, m->h = h;
  m->px = calloc((size_t)w * h, sizeof(float4));
}

/* ---------------------------------------------------------------- the agent's set-up */
static const double k_psvr2[4] = {1.8418, 0.9472, 1.3290, 1.3290}; /* out, in, top, bottom */
static const double k_psvr[4] = {1.20743, 1.181346, 1.262872, 1.262872}; /* told to the game */

struct eye {
  struct warp_axis ax[2];
  double left, right, up, down; /* the window (PS VR2's view, 5 degrees more) */
  int w, h;
  float *hmd2[2]; /* Hmd2's tables: u -> w */
  float *pix[2];  /* the compositor's: pixel -> u */
  /* the game's uv mapping (PS VR's view, as Sony's games draw it) */
  float sx, ox, sy, oy;
};

static void eye_set(struct eye *E, int e, double scale) {
  E->left = warp_widen(e ? k_psvr2[1] : k_psvr2[0], 5.0);
  E->right = warp_widen(e ? k_psvr2[0] : k_psvr2[1], 5.0);
  E->up = warp_widen(k_psvr2[2], 5.0), E->down = warp_widen(k_psvr2[3], 5.0);
  warp_axis_set(&E->ax[0], E->left, E->right, 1.3);
  warp_axis_set(&E->ax[1], E->up, E->down, 1.3);
  E->w = ((int)(warp_n_for(&E->ax[0], 21.85 * scale) + 0.5) + 7) & ~7;
  E->h = ((int)(warp_n_for(&E->ax[1], 21.85 * scale) + 0.5) + 7) & ~7;
  int n[2] = {E->w, E->h};
  for (int a = 0; a < 2; a++) {
    free(E->hmd2[a]), free(E->pix[a]);
    E->hmd2[a] = malloc(n[a] * sizeof(float)), E->pix[a] = malloc(n[a] * sizeof(float));
    warp_hmd2_table(&E->ax[a], E->hmd2[a], n[a]);
    warp_pixel_table(&E->ax[a], E->pix[a], n[a]);
  }
  double L = e ? k_psvr[1] : k_psvr[0], R = e ? k_psvr[0] : k_psvr[1];
  E->sx = (float)(1.0 / (L + R)), E->ox = (float)(L / (L + R));
  E->sy = (float)(1.0 / (k_psvr[2] + k_psvr[3])), E->oy = (float)(k_psvr[2] / (k_psvr[2] + k_psvr[3]));
}

static struct ck g_k;
static void consts(const struct eye *E, int filter) {
  memset(&g_k, 0, sizeof g_k);
  g_k.out[0] = T_OUT, g_k.colu[0] = T_COLU, g_k.rowv[0] = T_ROWV;
  g_k.w = E->w, g_k.h = E->h, g_k.nlayers = 1;
  g_k.tx0 = (float)-E->left, g_k.tdx = (float)(E->left + E->right);
  g_k.ty0 = (float)-E->up, g_k.tdy = (float)(E->up + E->down);
  struct ck_layer *l = &g_k.layer[0];
  l->t[0] = T_GAME;
  l->sx = E->sx, l->ox = E->ox, l->sy = E->sy, l->oy = E->oy;
  l->amul = 1, l->cellx = l->celly = 1e30f, l->radd = 1;
  l->tw = (float)g_im[T_GAME].w, l->th = (float)g_im[T_GAME].h;
  l->x1 = l->tw, l->y1 = l->th;
  l->filter = l->filter0 = filter;
  g_im[T_COLU].w = E->w, g_im[T_COLU].f = E->pix[0];
  g_im[T_ROWV].w = E->h, g_im[T_ROWV].f = E->pix[1];
}

/* the compositor over the output pixels whose rays fall in [tx0, tx1] x [ty0, ty1] (and 4 more) */
static void compose_region(const struct eye *E, int filter, double tx0, double tx1, double ty0, double ty1) {
  consts(E, filter);
  img_alloc(&g_im[T_OUT], E->w, E->h);
  int xa = (int)(warp_w(&E->ax[0], (tx0 + E->left) / (E->left + E->right)) * E->w) - 4;
  int xb = (int)(warp_w(&E->ax[0], (tx1 + E->left) / (E->left + E->right)) * E->w) + 4;
  int ya = (int)(warp_w(&E->ax[1], (ty0 + E->up) / (E->up + E->down)) * E->h) - 4;
  int yb = (int)(warp_w(&E->ax[1], (ty1 + E->up) / (E->up + E->down)) * E->h) + 4;
  xa = xa < 0 ? 0 : xa, ya = ya < 0 ? 0 : ya, xb = xb > E->w ? E->w : xb, yb = yb > E->h ? E->h : yb;
  for (int y = ya; y < yb; y++)
    for (int x = xa; x < xb; x++)
      compose_host(&g_k, x, y);
}

/* Hmd2's FSR branch for one ray: the rectilinear position across the window, the tables (1D,
 * bilinear, entries at (i + 0.5) / n, clamped), then a bilinear sample of the eye picture. Outside
 * the window: black (what the branch draws). */
static float table(const float *t, int n, double u) {
  double x = u * n - 0.5;
  int i = (int)floor(x);
  double f = x - i;
  int i0 = i < 0 ? 0 : i >= n ? n - 1 : i, i1 = i + 1 < 0 ? 0 : i + 1 >= n ? n - 1 : i + 1;
  return (float)(t[i0] * (1 - f) + t[i1] * f);
}
static float4 hmd2_ray(const struct eye *E, double tx, double ty) {
  double u = (tx + E->left) / (E->left + E->right), v = (ty + E->up) / (E->up + E->down);
  if (u < 0 || u > 1 || v < 0 || v > 1)
    return (float4){0, 0, 0, 1};
  return bilinear(&g_im[T_OUT], table(E->hmd2[0], E->w, u), table(E->hmd2[1], E->h, v));
}
/* the old way: Hmd2 samples the game's own texture */
static float4 game_ray(const struct eye *E, double tx, double ty) {
  return bilinear(&g_im[T_GAME], (float)(tx * E->sx + E->ox), (float)(ty * E->sy + E->oy));
}

static int g_fail;
#define CHECK(c, ...)                                                                           \
  do {                                                                                          \
    if (!(c)) {                                                                                 \
      printf("FAIL: " __VA_ARGS__);                                                             \
      printf("\n");                                                                             \
      g_fail++;                                                                                 \
    }                                                                                           \
  } while (0)

/* ---------------------------------------------------------------- geometry */
static float smooth(double tx, double ty) {
  return (float)(0.5 + 0.35 * sin(2 * M_PI * 0.45 * tx + 0.3) * cos(2 * M_PI * 0.4 * ty - 0.2));
}
static double edge_at = 0.137; /* a vertical edge at this tangent: dark left, bright right */

static void game_draw(const struct eye *E, int gw, int gh, int pattern) {
  img_alloc(&g_im[T_GAME], gw, gh);
  for (int y = 0; y < gh; y++)
    for (int x = 0; x < gw; x++) {
      double tx = ((x + 0.5) / gw - E->ox) / E->sx, ty = ((y + 0.5) / gh - E->oy) / E->sy;
      float v;
      if (pattern == 0)
        v = smooth(tx, ty);
      else { /* the edge, area-averaged over the texel */
        double half = 0.5 / gw / E->sx, cov = (tx + half - edge_at) / (2 * half);
        v = (float)(0.2 + 0.6 * (cov < 0 ? 0 : cov > 1 ? 1 : cov));
      }
      g_im[T_GAME].px[(size_t)y * gw + x] = (float4){v, v, v, 1};
    }
}

static void geometry(void) {
  for (int e = 0; e < 2; e++)
    for (int filter = 0; filter < 4; filter++) {
      struct eye E = {0};
      eye_set(&E, e, 1.3);
      const int gw = 1344, gh = 1512;
      /* a smooth picture: every ray over PS VR's view reads what the game's texture holds */
      game_draw(&E, gw, gh, 0);
      /* the rays the panel can show: PS VR's view (the game's) inside PS VR2's window (PS VR's nasal
       * side reaches 49.7 degrees, PS VR2's 43.5) */
      double L = fmin(e ? k_psvr[1] : k_psvr[0], E.left), R = fmin(e ? k_psvr[0] : k_psvr[1], E.right);
      compose_region(&E, filter, -L, R, -k_psvr[2], k_psvr[3]);
      double worst = 0;
      for (int j = 0; j <= 60; j++)
        for (int i = 0; i <= 60; i++) {
          double tx = -L * 0.97 + (L + R) * 0.97 * i / 60, ty = -k_psvr[2] * 0.97 + 2 * k_psvr[2] * 0.97 * j / 60;
          double d = fabs(hmd2_ray(&E, tx, ty).x - game_ray(&E, tx, ty).x);
          if (d > worst && getenv("GVR_DEBUG"))
            printf("  worse at tan %f %f: %f vs %f\n", tx, ty, hmd2_ray(&E, tx, ty).x, game_ray(&E, tx, ty).x);
          worst = d > worst ? d : worst;
        }
      CHECK(worst < 0.002, "eye %d filter %d: smooth picture off by %.4f through Hmd2's tables", e, filter, worst);
      printf("geometry eye %d %s: %dx%d eye picture, smooth picture worst %.5f", e,
             filter == 2 ? "Lanczos-3" : filter ? "EASU" : "bilinear",
             E.w, E.h, worst);
      /* an edge: where Hmd2's rays cross half-way, against the game's texture, in panel pixels */
      game_draw(&E, gw, gh, 1);
      compose_region(&E, filter, edge_at - 0.05, edge_at + 0.05, -0.3, 0.3);
      double worst_px = 0;
      for (int row = -2; row <= 2; row++) {
        double ty = row * 0.12, cross[2];
        for (int way = 0; way < 2; way++) {
          double a = edge_at - 0.03, b = edge_at + 0.03;
          for (int it = 0; it < 50; it++) {
            double m = 0.5 * (a + b);
            float v = way ? hmd2_ray(&E, m, ty).x : game_ray(&E, m, ty).x;
            if (v < 0.5f)
              a = m;
            else
              b = m;
          }
          cross[way] = 0.5 * (a + b);
        }
        double px = fabs(atan(cross[1]) - atan(cross[0])) * 180 / M_PI * 21.85;
        worst_px = px > worst_px ? px : worst_px;
      }
      /* bilinear has to land exactly; the upscalers rebuild a box-filtered edge more steeply, so its
       * half-way point may sit a little off (EASU: 0.07 game texels seen) */
      CHECK(worst_px < (filter ? 0.25 : 0.02), "eye %d filter %d: an edge moved %.3f panel pixels", e, filter, worst_px);
      printf(", an edge within %.4f panel px\n", worst_px);
      /* the window's corners and past PS VR's view: the clamped edge, nothing read outside */
      CHECK(g_bad_load == 0, "texel reads outside the texture: %d", g_bad_load);
      for (int a = 0; a < 2; a++)
        free(E.hmd2[a]), free(E.pix[a]);
    }
  /* the check grid (PROFILE_COMPOSE_GRID): through Hmd2's tables its lines land every 10 degrees */
  {
    struct eye E = {0};
    eye_set(&E, 0, 1.3);
    game_draw(&E, 1344, 1512, 0);
    consts(&E, 2);
    g_k.grid = 10;
    img_alloc(&g_im[T_OUT], E.w, E.h);
    /* a row 5 degrees down, between the grid's rows */
    double ty5 = tan(5 * M_PI / 180);
    int y0 = (int)(warp_w(&E.ax[1], (ty5 + E.up) / (E.up + E.down)) * E.h);
    for (int y = y0 - 2; y <= y0 + 2; y++)
      for (int x = 0; x < E.w; x++)
        compose_host(&g_k, x, y);
    double worst = 0;
    int lines = 0, in = 0;
    double start = 0;
    for (double deg = -65; deg <= 48; deg += 0.005) {
      float4 c = hmd2_ray(&E, tan(deg * M_PI / 180), ty5);
      int on = c.x > 0.9f && c.y > 0.9f && c.z < 0.1f;
      if (on && !in)
        start = deg;
      if (!on && in) {
        double mid = 0.5 * (start + deg - 0.005), off = fabs(mid - 10 * round(mid / 10));
        worst = off > worst ? off : worst, lines++;
      }
      in = on;
    }
    CHECK(lines >= 10 && worst < 0.1, "grid: %d lines, worst %.3f degrees off", lines, worst);
    printf("grid: %d lines across, each within %.3f degrees of a multiple of 10\n", lines, worst);
    g_k.grid = 0;
  }
  /* the tables meet: Hmd2's u -> w and the compositor's w -> u are inverses */
  struct eye E = {0};
  eye_set(&E, 0, 1.0);
  double worst = 0;
  for (int i = 0; i < E.w; i++) {
    double w = (i + 0.5) / E.w, u = E.pix[0][i];
    double back = table(E.hmd2[0], E.w, u);
    worst = fabs(back - w) * E.w > worst ? fabs(back - w) * E.w : worst;
  }
  CHECK(worst < 0.01, "tables don't meet: %.4f px", worst);
  printf("tables: round trip worst %.5f px; 1.0x eye %dx%d = %.2f / %.2f px/deg straight ahead\n", worst, E.w, E.h,
         warp_px_per_deg(&E.ax[0], E.w), warp_px_per_deg(&E.ax[1], E.h));
  /* the freestanding maths against libm */
  double em = 0;
  for (double x = -1.25; x <= 1.25; x += 0.001)
    em = fmax(em, fabs(warp_tan(x) - tan(x)) / (1 + fabs(tan(x))));
  for (double x = -3; x <= 3; x += 0.001)
    em = fmax(em, fabs(warp_atan(x) - atan(x)));
  CHECK(em < 1e-12, "warp.h maths off by %g", em);
}

/* ---------------------------------------------------------------- picture quality */
static struct img g_ref;
#define REF_TAN 0.45 /* the reference spans +-REF_TAN across */

static int ppm_read(const char *path, struct img *m) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return -1;
  int w, h, mx;
  if (fscanf(f, "P6 %d %d %d", &w, &h, &mx) != 3)
    return fclose(f), -1;
  fgetc(f);
  unsigned char *b = malloc((size_t)w * h * 3);
  size_t got = fread(b, 1, (size_t)w * h * 3, f);
  fclose(f);
  if (got != (size_t)w * h * 3)
    return free(b), -1;
  img_alloc(m, w, h);
  for (size_t i = 0; i < (size_t)w * h; i++)
    m->px[i] = (float4){b[i * 3] / 255.0f, b[i * 3 + 1] / 255.0f, b[i * 3 + 2] / 255.0f, 1};
  free(b);
  return 0;
}

static float4 scene(double tx, double ty) {
  double half_y = REF_TAN * g_ref.h / g_ref.w;
  return bilinear(&g_ref, (float)((tx + REF_TAN) / (2 * REF_TAN)), (float)((ty + half_y) / (2 * half_y)));
}

/* the game's texture: each texel the scene averaged under it (8x8 points) */
static void game_render(const struct eye *E, int gw, int gh) {
  img_alloc(&g_im[T_GAME], gw, gh);
  for (int y = 0; y < gh; y++)
    for (int x = 0; x < gw; x++) {
      float4 s = 0;
      for (int j = 0; j < 8; j++)
        for (int i = 0; i < 8; i++) {
          double tx = ((x + (i + 0.5) / 8) / gw - E->ox) / E->sx, ty = ((y + (j + 0.5) / 8) / gh - E->oy) / E->sy;
          s += scene(tx, ty);
        }
      g_im[T_GAME].px[(size_t)y * gw + x] = s * (1.0f / 64);
    }
}

/* the panel: N x N pixels of 1/21.85 degree around the middle */
#define PANEL_N 656
#define PANEL_DEG (1.0 / 21.85)
static double ray_tan(int p) { return tan(((p + 0.5) - PANEL_N / 2.0) * PANEL_DEG * M_PI / 180); }

static void panel_ideal(float4 *out) {
  for (int y = 0; y < PANEL_N; y++)
    for (int x = 0; x < PANEL_N; x++) {
      float4 s = 0;
      for (int j = 0; j < 6; j++)
        for (int i = 0; i < 6; i++) {
          double ax = ((x + (i + 0.5) / 6) - PANEL_N / 2.0) * PANEL_DEG * M_PI / 180;
          double ay = ((y + (j + 0.5) / 6) - PANEL_N / 2.0) * PANEL_DEG * M_PI / 180;
          s += scene(tan(ax), tan(ay));
        }
      out[(size_t)y * PANEL_N + x] = s * (1.0f / 36);
    }
}

/* other upscalers, host only: each output pixel's ray read from the game's texture */
/* kind: 0 Catmull-Rom, 1 Lanczos-3, 2 Lanczos-2, 3 Lanczos-2 deringed, 4 Lanczos-3 deringed */
static float cubic_w(double x, int kind) {
  x = fabs(x);
  if (kind == 0)
    return (float)(x < 1 ? 1.5 * x * x * x - 2.5 * x * x + 1 : x < 2 ? -0.5 * x * x * x + 2.5 * x * x - 4 * x + 2 : 0);
  double a = kind == 2 || kind == 3 ? 2 : 3;
  if (x < 1e-6)
    return 1;
  return x < a ? (float)(a * sin(M_PI * x) * sin(M_PI * x / a) / (M_PI * M_PI * x * x)) : 0;
}
static float4 kernel_read(double u, double v, int kind) {
  const struct img *m = &g_im[T_GAME];
  double x = u * m->w - 0.5, y = v * m->h - 0.5;
  int x0 = (int)floor(x), y0 = (int)floor(y), r = kind == 0 || kind == 2 || kind == 3 ? 2 : 3;
  float4 s = 0;
  float ws = 0;
  for (int j = -r + 1; j <= r; j++)
    for (int i = -r + 1; i <= r; i++) {
      float w = cubic_w(x - (x0 + i), kind) * cubic_w(y - (y0 + j), kind);
      s += at(m, x0 + i, y0 + j) * w, ws += w;
    }
  s *= 1.0f / ws;
  if (kind >= 3) { /* inside the four nearest texels' range, as EASU */
    float4 a = at(m, x0, y0), b = at(m, x0 + 1, y0), c = at(m, x0, y0 + 1), d = at(m, x0 + 1, y0 + 1);
    for (int ch = 0; ch < 3; ch++) {
      float lo = fminf(fminf(a[ch], b[ch]), fminf(c[ch], d[ch])), hi = fmaxf(fmaxf(a[ch], b[ch]), fmaxf(c[ch], d[ch]));
      s[ch] = fminf(hi, fmaxf(lo, s[ch]));
    }
  }
  for (int c = 0; c < 3; c++)
    s[c] = s[c] < 0 ? 0 : s[c] > 1 ? 1 : s[c];
  return s;
}
static void compose_other(const struct eye *E, int kind, double t0, double t1) {
  img_alloc(&g_im[T_OUT], E->w, E->h);
  int xa = (int)(warp_w(&E->ax[0], (t0 + E->left) / (E->left + E->right)) * E->w) - 4;
  int xb = (int)(warp_w(&E->ax[0], (t1 + E->left) / (E->left + E->right)) * E->w) + 4;
  int ya = (int)(warp_w(&E->ax[1], (t0 + E->up) / (E->up + E->down)) * E->h) - 4;
  int yb = (int)(warp_w(&E->ax[1], (t1 + E->up) / (E->up + E->down)) * E->h) + 4;
  for (int y = ya; y < yb; y++)
    for (int x = xa; x < xb; x++) {
      double tx = -E->left + E->pix[0][x] * (E->left + E->right), ty = -E->up + E->pix[1][y] * (E->up + E->down);
      float4 c = kernel_read(tx * E->sx + E->ox, ty * E->sy + E->oy, kind);
      c.w = 1;
      STORE_host(c, (int8){T_OUT}, x, y);
    }
}

static double luma(float4 c) { return 0.2126 * c.x + 0.7152 * c.y + 0.0722 * c.z; }

/* PSNR (RGB) and SSIM (luma, 11x11 Gaussian, sigma 1.5) against the ideal */
static void score(const float4 *a, const float4 *ideal, double *psnr, double *ssim) {
  double se = 0;
  for (size_t i = 0; i < (size_t)PANEL_N * PANEL_N; i++)
    for (int c = 0; c < 3; c++)
      se += (a[i][c] - ideal[i][c]) * (a[i][c] - ideal[i][c]);
  *psnr = 10 * log10(1.0 / (se / ((double)PANEL_N * PANEL_N * 3)));
  double g[11], gs = 0;
  for (int i = 0; i < 11; i++)
    g[i] = exp(-(i - 5) * (i - 5) / (2 * 1.5 * 1.5)), gs += g[i];
  const double c1 = 0.01 * 0.01, c2 = 0.03 * 0.03;
  double sum = 0;
  int n = 0;
  for (int y = 5; y < PANEL_N - 5; y += 2)
    for (int x = 5; x < PANEL_N - 5; x += 2) {
      double ma = 0, mb = 0, va = 0, vb = 0, cv = 0;
      for (int j = 0; j < 11; j++)
        for (int i = 0; i < 11; i++) {
          double w = g[i] * g[j] / (gs * gs);
          double p = luma(a[(size_t)(y + j - 5) * PANEL_N + x + i - 5]);
          double q = luma(ideal[(size_t)(y + j - 5) * PANEL_N + x + i - 5]);
          ma += w * p, mb += w * q, va += w * p * p, vb += w * q * q, cv += w * p * q;
        }
      va -= ma * ma, vb -= mb * mb, cv -= ma * mb;
      sum += ((2 * ma * mb + c1) * (2 * cv + c2)) / ((ma * ma + mb * mb + c1) * (va + vb + c2)), n++;
    }
  *ssim = sum / n;
}

static void panel_from(const struct eye *E, int old, float4 *out) {
  for (int y = 0; y < PANEL_N; y++)
    for (int x = 0; x < PANEL_N; x++)
      out[(size_t)y * PANEL_N + x] = old ? game_ray(E, ray_tan(x), ray_tan(y)) : hmd2_ray(E, ray_tan(x), ray_tan(y));
}

static void ppm_write(const char *path, const float4 *p, int w, int h) {
  FILE *f = fopen(path, "wb");
  if (!f)
    return;
  fprintf(f, "P6 %d %d 255\n", w, h);
  for (int i = 0; i < w * h; i++)
    for (int c = 0; c < 3; c++)
      fputc((int)(p[i][c] < 0 ? 0 : p[i][c] > 1 ? 255 : p[i][c] * 255 + 0.5f), f);
  fclose(f);
}

static void quality(char *refs) {
  static float4 ideal[PANEL_N * PANEL_N], got[PANEL_N * PANEL_N];
  const char *out_dir = getenv("GVR_COMPOSE_OUT");
  /* Beat Saber, Squadrons; GVR_COMPOSE_GAMES=WxH,WxH for others */
  static int game_w[2] = {1344, 1728}, game_h[2] = {1512, 1944};
  const char *gs = getenv("GVR_COMPOSE_GAMES");
  if (gs)
    sscanf(gs, "%dx%d,%dx%d", &game_w[0], &game_h[0], &game_w[1], &game_h[1]);
  static const double scales[3] = {1.0, 1.3, 1.6};
  static const char *const way[] = {"old (Hmd2 samples the game)", "compose bilinear", "compose EASU",
                                    "compose Catmull-Rom", "compose Lanczos-3", "compose Lanczos-2",
                                    "compose Lanczos-2 deringed", "compose Lanczos-3 deringed",
                                    "compose Lanczos-3 (GPU code)"};
  double sum_p[2][32] = {{0}}, sum_s[2][32] = {{0}};
  int nref = 0;
  for (char *path = strtok(refs, ":"); path; path = strtok(0, ":")) {
    if (ppm_read(path, &g_ref) != 0) {
      printf("quality: can't read %s\n", path);
      continue;
    }
    nref++;
    panel_ideal(ideal);
    if (out_dir) {
      char p[512];
      snprintf(p, sizeof p, "%s/ref%d_ideal.ppm", out_dir, nref);
      ppm_write(p, ideal, PANEL_N, PANEL_N);
    }
    double t = tan(PANEL_N / 2.0 * PANEL_DEG * M_PI / 180) + 0.01;
    for (int g = 0; g < 2; g++) {
      struct eye E = {0};
      eye_set(&E, 0, 1.0);
      game_render(&E, game_w[g], game_h[g]);
      int col = 0;
      for (int s = -1; s < 3; s++)
        for (int w = s < 0 ? 0 : 1; w <= (s < 0 ? 0 : 8); w++, col++) {
          if (s >= 0)
            eye_set(&E, 0, scales[s]);
          if (w == 0)
            ;
          else if (w <= 2)
            compose_region(&E, w - 1, -t, t, -t, t);
          else if (w == 8)
            compose_region(&E, 2, -t, t, -t, t);
          else
            compose_other(&E, w - 3, -t, t);
          panel_from(&E, w == 0, got);
          double p, q;
          score(got, ideal, &p, &q);
          sum_p[g][col] += p, sum_s[g][col] += q;
          printf("ref %d game %dx%d %-30s %s: PSNR %.2f dB SSIM %.4f\n", nref, game_w[g], game_h[g], way[w],
                 s < 0 ? "    " : (char[8]){'x', '0' + (int)scales[s], '.', '0' + (int)(scales[s] * 10 + 0.5) % 10, 0},
                 p, q);
          if (out_dir && (w == 0 || ((w == 2 || w == 1 || w == 8) && s == 1))) {
            char pth[512];
            snprintf(pth, sizeof pth, "%s/ref%d_g%d_w%d_s%d.ppm", out_dir, nref, game_w[g], w, s);
            ppm_write(pth, got, PANEL_N, PANEL_N);
          }
        }
    }
  }
  if (!nref)
    return;
  printf("\nmean over %d pictures (PSNR dB / SSIM):\n", nref);
  for (int g = 0; g < 2; g++) {
    int col = 0;
    for (int s = -1; s < 3; s++)
      for (int w = s < 0 ? 0 : 1; w <= (s < 0 ? 0 : 8); w++, col++)
        printf("game %4dx%-4d %-30s x%.1f  %.2f / %.4f\n", game_w[g], game_h[g], way[w], s < 0 ? 0 : scales[s],
               sum_p[g][col] / nref, sum_s[g][col] / nref);
  }
}

/* The player's colour controls (core/look.h): with none set the picture is what it was; with them every pixel is
 * look.h's answer for the pixel without; left of `split` (the compare view) nothing changes, the upscaler included. */
static void colours(void) {
  struct eye E = {0};
  eye_set(&E, 0, 1.0);
  img_alloc(&g_im[T_GAME], 1344, 1512);
  for (int y = 0; y < 1512; y++)
    for (int x = 0; x < 1344; x++)
      g_im[T_GAME].px[(size_t)y * 1344 + x] = (float4){0.5f + 0.5f * sinf(x * 0.05f), y / 1511.0f, 0.5f + 0.5f * cosf((x + y) * 0.03f), 1};
  const int x0 = E.w / 2 - 80, y0 = E.h / 2 - 60, W = 160, H = 120;
  float4 *was = malloc(sizeof(float4) * W * H), *easu_ = malloc(sizeof(float4) * W * H);
  const char *sets[] = {"brightness = 20\ncontrast = 40\nsaturation = -30\nwarmth = 50\n", "gamma = 1.2\n",
                        "darklift = 66\nblack = 2\n", "saturation = -100\n", "contrast = -40\nsaturation = 30\nwarmth = -50\n"};
  consts(&E, 2);
  img_alloc(&g_im[T_OUT], E.w, E.h);
  for (int f = 1; f < 3; f++) {
    g_k.layer[0].filter = g_k.layer[0].filter0 = f;
    for (int j = 0; j < H; j++)
      for (int i = 0; i < W; i++) {
        compose_host(&g_k, x0 + i, y0 + j);
        (f == 2 ? was : easu_)[j * W + i] = g_im[T_OUT].px[(size_t)(y0 + j) * E.w + x0 + i];
      }
  }
  for (int n = 0; n < 5; n++) {
    float v[VRSET_N], worst = 0;
    vrset_look l;
    vrset_defaults(v);
    vrset_parse(sets[n], strlen(sets[n]), VRSET_PS4, v);
    CHECK(vrset_look_of(v, &l), "no colour in set %d", n);
    g_k.look = 1, g_k.contrast = l.contrast, g_k.inv_gamma = l.inv_gamma, g_k.lift = l.lift, g_k.black = l.black;
    memcpy(g_k.gain, l.gain, sizeof g_k.gain);
    g_k.saturation = l.saturation;
    g_k.split = n == 0 ? (float)(x0 + 40) : 0;
    g_k.layer[0].filter0 = n == 0 ? 1 : 2; /* the compare view: EASU left, Lanczos-3 and the colours right */
    int differ = 0;
    for (int j = 0; j < H; j++)
      for (int i = 0; i < W; i++) {
        compose_host(&g_k, x0 + i, y0 + j);
        float4 got = g_im[T_OUT].px[(size_t)(y0 + j) * E.w + x0 + i], in = was[j * W + i], want;
        if (n == 0 && i < 40) {
          want = easu_[j * W + i];
        } else {
          float g[3];
          for (int c = 0; c < 3; c++)
            g[c] = look_tone(in[c], l.gain[c], l.contrast, l.inv_gamma, l.lift, l.black);
          float lum = look_luma(g[0], g[1], g[2]);
          for (int c = 0; c < 3; c++)
            want[c] = look_sat(g[c], lum, l.saturation);
        }
        for (int c = 0; c < 3; c++)
          worst = fmaxf(worst, fabsf(got[c] - want[c])), differ += fabsf(got[c] - in[c]) > 0.01f;
      }
    /* the pixel without them was stored in 10 bits before look.h got it: a step or two on a steep part */
    CHECK(worst < 3.0f / 1023, "colour set %d: %.4f off", n, worst);
    CHECK(differ > W * H, "colour set %d changes next to nothing", n);
  }
  printf("colours: look.h's values in all 5 sets, the compare view's left side as without\n");
  free(was), free(easu_);
}

/* The sharp area: the upscaler whole inside it, one bilinear sample past its rim (and nothing more read there), for
 * each upscaler; a layer on top the same; the compare view's left side without it. */
static void area(void) {
  struct eye E = {0};
  eye_set(&E, 0, 1.0);
  img_alloc(&g_im[T_GAME], 1344, 1512);
  for (int y = 0; y < 1512; y++)
    for (int x = 0; x < 1344; x++)
      g_im[T_GAME].px[(size_t)y * 1344 + x] = (float4){0.5f + 0.4f * sinf(x * 1.3f), 0.5f + 0.4f * cosf(y * 1.7f), 0.5f + 0.3f * cosf((x + y) * 0.9f), 1};
  const double gx = 0.15, gy = -0.1; /* right of and above straight ahead (y down here) */
  for (int f = 1; f < 4; f++) {
    float4 *pass[3] = {0};
    for (int p = 0; p < 3; p++) { /* bilinear, the upscaler everywhere, the area */
      consts(&E, p ? f : 0);
      g_k.area[3] = -1;
      if (p == 2) {
        gaze_cone_at(g_k.area, (float)gx, (float)gy, 10);
        g_k.split = (float)E.w * 0.3f, g_k.layer[0].filter0 = 1;
      }
      img_alloc(&g_im[T_OUT], E.w, E.h);
      for (int y = 0; y < E.h; y += 3)
        for (int x = 0; x < E.w; x += 3)
          compose_host(&g_k, x, y);
      pass[p] = g_im[T_OUT].px, g_im[T_OUT].px = 0;
    }
    int in = 0, past = 0, left = 0, wrong = 0, rim = 0;
    for (int y = 0; y < E.h; y += 3)
      for (int x = (int)(E.w * 0.3f) / 3 * 3 + 3; x < E.w; x += 3) {
        const double tx = -E.left + E.pix[0][x] * (E.left + E.right), ty = -E.up + E.pix[1][y] * (E.up + E.down);
        const double a = acos((tx * gx + ty * gy + 1) / sqrt((tx * tx + ty * ty + 1) * (gx * gx + gy * gy + 1))) * 57.29577951;
        const size_t i = (size_t)y * E.w + x;
        const float4 got = pass[2][i];
        if (a > 9.9 && a < 10 + GAZE_RIM + 0.1) {
          for (int c = 0; c < 3; c++)
            rim++, wrong += got[c] < fminf(pass[0][i][c], pass[1][i][c]) - 0.0011f || got[c] > fmaxf(pass[0][i][c], pass[1][i][c]) + 0.0011f;
          continue;
        }
        const float4 want = a < 10 ? pass[1][i] : pass[0][i];
        *(a < 10 ? &in : &past) += 1;
        for (int c = 0; c < 3; c++)
          wrong += fabsf(got[c] - want[c]) > 0.0011f;
      }
    if (f == 1) /* the compare view's left: TGOVR's own choice, whole */
      for (int y = 0; y < E.h; y += 3)
        for (int x = 0; x < (int)(E.w * 0.3f) - 3; x += 3, left++)
          for (int c = 0; c < 3; c++)
            wrong += fabsf(pass[2][(size_t)y * E.w + x][c] - pass[1][(size_t)y * E.w + x][c]) > 0.0011f;
    CHECK(!wrong && in > 3000 && rim > 3000 && past > 50000, "the sharp area, filter %d: %d wrong (%d inside, %d past it, %d on the left)", f, wrong, in, past, left);
    for (int p = 0; p < 3; p++)
      free(pass[p]);
  }
  img_alloc(&g_im[T_OUT], 8, 8);
  printf("the sharp area: each upscaler whole inside it, bilinear past it\n");
}

int main(void) {
  geometry();
  colours();
  area();
  char *refs = getenv("GVR_COMPOSE_REFS");
  if (refs && *refs)
    quality(strdup(refs));
  printf("%s: %d failure(s)\n", g_fail ? "FAIL" : "ok", g_fail);
  return g_fail != 0;
}
