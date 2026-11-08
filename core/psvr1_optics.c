#include "psvr1_optics.h"

/* the pass's constants, per channel (red, green, blue) */
static const float k_poly[3][5] = {
    {0.832539f, 0.161281f, 0.255358f, -0.342588f, 0.300792f},
    {0.836706f, 0.159884f, 0.29265f, -0.412525f, 0.353646f},
    {0.842252f, 0.156154f, 0.353725f, -0.528881f, 0.440044f},
};
#define HALF_W 0.944867f /* the eye's panel half-width and half-height in lens units */
#define HALF_H 1.06297f
#define LENS_CX 0.010317f /* default lens-centre offset, 0.342 / 33.1477: left eye -, right + */

static float poly(int ch, float r2) {
  const float *k = k_poly[ch];
  return k[0] + r2 * (k[1] + r2 * (k[2] + r2 * (k[3] + r2 * k[4])));
}

static float root(float x) {
  if (x <= 0.0f)
    return 0.0f;
  float r = x > 1.0f ? x : 1.0f;
  for (int i = 0; i < 24; i++)
    r = 0.5f * (r + x / r);
  return r;
}

int psvr1_visible(int eye, int ch, float tx, float ty) {
  float t = root(tx * tx + ty * ty);
  if (t > poly(ch, 1.0f)) /* beyond the lens circle (r = 1) */
    return 0;
  /* r with r * poly(r^2) = t: rising over [0, 1], so bisection */
  float lo = 0.0f, hi = 1.0f;
  for (int i = 0; i < 24; i++) {
    float mid = 0.5f * (lo + hi);
    if (mid * poly(ch, mid * mid) < t)
      lo = mid;
    else
      hi = mid;
  }
  float r = 0.5f * (lo + hi), s = t > 0.0f ? r / t : 0.0f;
  float x = tx * s, y = ty * s, cx = eye ? LENS_CX : -LENS_CX;
  return x >= cx - HALF_W && x <= cx + HALF_W && y >= -HALF_H && y <= HALF_H;
}

/* the last visible tangent from the centre along a direction, by bisection on the visible run */
static float extent(int eye, float dx, float dy) {
  float lo = 0.0f, hi = 2.5f;
  for (int i = 0; i < 24; i++) {
    float m = 0.5f * (lo + hi);
    if (psvr1_visible(eye, PSVR1_RED, dx * m, dy * m))
      lo = m;
    else
      hi = m;
  }
  return lo;
}

float psvr1_soft_edge(int eye, float tx, float ty) {
  static float ext[2][4]; /* left, right, up, down */
  static int have[2];
  eye = eye ? 1 : 0;
  if (!have[eye]) {
    ext[eye][0] = extent(eye, -1, 0), ext[eye][1] = extent(eye, 1, 0);
    ext[eye][2] = extent(eye, 0, -1), ext[eye][3] = extent(eye, 0, 1);
    have[eye] = 1;
  }
  float u = tx / (tx < 0 ? -ext[eye][0] : ext[eye][1]), v = ty / (ty < 0 ? -ext[eye][2] : ext[eye][3]);
  float r = root(u * u + v * v);
  const float a = 0.88f, b = 1.04f; /* clear inside a, black past b */
  if (r <= a)
    return 0.0f;
  if (r >= b)
    return 1.0f;
  float t = (r - a) / (b - a);
  return t * t * (3.0f - 2.0f * t);
}

