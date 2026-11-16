// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's PS Camera pictures (camera.c, extracted by run.sh into camera_src.inc) read back the way
// Dreams' MmTracker reads them (research/07): the calibration mesh's bilinear lookup (eboot
// 0x46460), depth from the stereo disparity (65.890396 / (uL - uR), 0x45670) and from the sphere's
// radius in pixels (823.63 * R / r), then X = (u - 640) / 823.63 * Z, Y = (v - 400) / -823.63 * Z.
// Every sphere drawn must come back where it was put, in the camera's frame (the player's right is
// the camera's left), within a few millimetres.
#include <stdarg.h>
#include "agent.h"
#include "vr2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
static u32 g_profile;
u32 vr_profile(void) { return g_profile; }
void *vr2_dalloc(size_t size, size_t align) {
  void *p = 0;
  return posix_memalign(&p, align, size) == 0 ? memset(p, 0, size) : 0;
}
static int usleep_stub(u32 us) { (void)us; return 0; }
int (*sceKernelUsleep)(u32) = usleep_stub;

struct ball { float pos[3]; u8 rgb[3]; };
static const struct ball k_balls[] = {
  {{0.25f, -0.45f, 1.25f}, {0, 0, 255}},     /* right hand at the player's side: blue */
  {{-0.30f, 0.10f, 0.60f}, {255, 0, 255}},   /* left hand held out: magenta */
  {{0.00f, 0.20f, 2.50f}, {0, 255, 0}},      /* far: green */
  {{0.10f, -0.10f, 0.35f}, {0, 255, 255}},   /* close to the camera: cyan */
};
static int g_nballs = 4, g_only = -1;
int move_camera_spheres(struct cam_sphere *out, int max) {
  int n = 0;
  for (int i = 0; i < g_nballs && n < max; i++) {
    if (g_only >= 0 && i != g_only)
      continue;
    memcpy(out[n].pos, k_balls[i].pos, 12);
    out[n].radius = 0.0225f;
    memcpy(out[n].rgb, k_balls[i].rgb, 3);
    n++;
  }
  return n;
}

#include "camera_src.inc"

/* MmTracker's point lookup in the calibration mesh (eboot 0x46460), normalised coordinates */
static void mm_rectify(const struct cam_calibration_element *e, float u, float v, float *ou, float *ov) {
  u = u < 0 ? 0 : u > 1 ? 1 : u, v = v < 0 ? 0 : v > 1 ? 1 : v;
  int h = (int)e->h_vertices;
  float fr = v * (float)((int)e->v_vertices - (int)e->top - (int)e->bottom - 1);
  float fc = u * (float)(h - (int)e->left - (int)e->right - 1);
  int row = (int)floorf(fr), col = (int)e->left + (int)floorf(fc);
  long i0 = (long)((int)e->top + row) * h + col, i1 = (long)((int)e->top + 1 + row) * h + col;
  float fy = fr - floorf(fr), fx = fc - floorf(fc);
  if (row + 1 >= (int)e->v_vertices) i1 = i0; /* the edge (the game reads one row on) */
  if (col + 1 >= h) { *ou = e->x_table[i0]; *ov = e->y_table[i0]; return; }
  *ou = fy * (fx * e->x_table[i1 + 1] + (1 - fx) * e->x_table[i1]) +
        (1 - fy) * (fx * e->x_table[i0 + 1] + (1 - fx) * e->x_table[i0]);
  *ov = (1 - fy) * (fx * e->y_table[i0 + 1] + (1 - fx) * e->y_table[i0]) +
        fy * ((1 - fx) * e->y_table[i1] + fx * e->y_table[i1 + 1]);
}

/* the sphere of colour rgb in a picture: centre and radius from its pixels' coverage */
static int find(const u16 *img, const u8 rgb[3], float *cu, float *cv, float *r) {
  double sw = 0, sx = 0, sy = 0;
  long sites = 0;
  for (int y = 0; y < CAM_H; y++)
    for (int x = 0; x < CAM_W; x++) {
      int c = (y & 1) ? ((x & 1) ? 0 : 1) : ((x & 1) ? 1 : 2);
      u16 v = img[(size_t)y * CAM_W + x];
      if (!v || !rgb[c])
        continue;
      /* another sphere's sample here: skip (colours differ in at least one channel) */
      double w = (double)v / (rgb[c] * 16.0);
      if (w > 1.0001) return 0;
      sw += w, sx += w * (x + 0.5), sy += w * (y + 0.5);
      sites++;
    }
  if (sw <= 0) return 0;
  *cu = (float)(sx / sw), *cv = (float)(sy / sw);
  /* coverage summed over the colour's sites; the share of sites the colour has in BGGR */
  double share = (rgb[0] ? 0.25 : 0) + (rgb[1] ? 0.5 : 0) + (rgb[2] ? 0.25 : 0);
  *r = (float)sqrt(sw / share / M_PI);
  return 1;
}

int main(void) {
  /* the mesh: identity at every vertex and between them, both cameras, both function types */
  struct cam_calibration_data *cd = calloc(1, sizeof *cd);
  u32 param[3] = {12, 0, 1};
  h_sceCameraGetCalibrationData(param, cd);
  EXPECT("calibration block is the size MmTracker copies (0x4ff8)", sizeof *cd == 0x4ff8);
  float worst = 0;
  for (int c = 0; c < 2; c++)
    for (int i = 0; i <= 200; i++) {
      float u = (float)i / 200.0f, v = fmodf((float)i * 0.37f, 1.0f), ou, ov;
      mm_rectify(&cd->data[c], u, v, &ou, &ov);
      float e = fabsf(ou - u) + fabsf(ov - v);
      worst = e > worst ? e : worst;
    }
  printf("  mesh: worst error %g\n", worst);
  EXPECT("calibration mesh leaves points where they are", worst < 1e-5f);

  /* frame 0 and frame 1 (the two sets), then frame 2 over frame 0's set (cleared first) */
  g_cam.format[0][0] = g_cam.format[1][0] = 1;
  cam_alloc();
  EXPECT("pictures allocated", g_cam.img[0][0] && g_cam.img[1][1]);
  float worst_mm = 0, worst_rz = 0;
  u64 frame = 10;
  for (int i = 0; i < 4; i++, frame++) {
    const struct ball *b = &k_balls[i];
    g_only = i;
    draw_frame(frame);
    int set = (int)(frame & 1);
    float uL, vL, rL, uR, vR, rR;
    int okL = find(g_cam.img[set][0], b->rgb, &uL, &vL, &rL), okR = find(g_cam.img[set][1], b->rgb, &uR, &vR, &rR);
    char what[96];
    snprintf(what, sizeof what, "sphere %d (%u %u %u) in both pictures", i, b->rgb[0], b->rgb[1], b->rgb[2]);
    EXPECT(what, okL && okR);
    if (!okL || !okR) continue;
    float ru, rv, du, dv;
    mm_rectify(&cd->data[0], uL / 1280.0f, vL / 800.0f, &ru, &rv);
    mm_rectify(&cd->data[1], uR / 1280.0f, vR / 800.0f, &du, &dv);
    float z = 65.890396f / (ru * 1280.0f - du * 1280.0f);
    float zr = 823.63f * 0.0225f / rL;
    float x = (ru * 1280.0f - 640.0f) / 823.63f * z, y = (rv * 800.0f - 400.0f) / -823.63f * z;
    float ex = x - b->pos[0], ey = y - b->pos[1], ez = z - b->pos[2]; /* mirrored: x as it is (11-16) */
    float e = sqrtf(ex * ex + ey * ey + ez * ez) * 1000.0f, erz = fabsf(zr - b->pos[2]) * 1000.0f;
    printf("  sphere %d: put %.3f %.3f %.3f, MmTracker reads %.4f %.4f %.4f (radius %.2f px: depth %.4f), off %.2f mm, radius depth off %.1f mm\n",
           i, b->pos[0], b->pos[1], b->pos[2], x, y, z, rL, zr, e, erz);
    worst_mm = e > worst_mm ? e : worst_mm;
    worst_rz = erz > worst_rz ? erz : worst_rz;
    EXPECT("same row in both pictures", fabsf(vL - vR) < 0.05f);
  }
  EXPECT("stereo position within 5 mm of where the sphere is", worst_mm < 5.0f);
  EXPECT("depth from the radius within 2% at every distance", worst_rz < 0.02f * 2500.0f);
  /* all four at once in one set, one alone in the other: the sets are separate */
  float u, v, r;
  g_only = -1;
  draw_frame(20);
  g_only = 2;
  draw_frame(21);
  EXPECT("frame 21's pictures hold only what frame 21 drew", find(g_cam.img[1][0], k_balls[2].rgb, &u, &v, &r) &&
         !find(g_cam.img[1][0], k_balls[1].rgb, &u, &v, &r));
  g_only = -1;
  /* nothing left over outside the boxes after a redraw with fewer spheres */
  g_nballs = 0;
  draw_frame(22);
  long lit = 0;
  for (size_t k = 0; k < (size_t)CAM_W * CAM_H; k++)
    lit += g_cam.img[0][0][k] != 0 || g_cam.img[0][1][k] != 0;
  EXPECT("a frame with no spheres is black (old ones cleared)", lit == 0);
  /* mirrored by default (Dreams, console 11-16): the player's right is the picture's right; the
   * profile bit draws the old unmirrored way */
  g_profile = 0, g_nballs = 1;
  draw_frame(24);
  EXPECT("the picture is mirrored: the right hand right of centre", find(g_cam.img[0][0], k_balls[0].rgb, &u, &v, &r) && u > 640);
  g_profile = PROFILE_CAM_MIRROR;
  draw_frame(26);
  EXPECT("PROFILE_CAM_MIRROR draws the old way: the right hand left of centre", find(g_cam.img[0][0], k_balls[0].rgb, &u, &v, &r) && u < 640);
  printf("%s: camera pictures\n", fails ? "FAIL" : "PASS");
  return fails != 0;
}
