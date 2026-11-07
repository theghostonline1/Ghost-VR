/* The output warp for TGOVR's eye pictures (compose.c), freestanding (no libm in the agent).
 *
 * The same warp as PS5XR's (pc/ps5xr/runtime/src/warp.h, research/06 section 4): per axis, with
 * the tangents lo and hi of the view's two edges, stored position w (0..1) shows the rectilinear
 * position u = (1 - k) w + k (tan(-atan lo + w (atan lo + atan hi)) + lo) / (lo + hi). k = 1 spreads
 * the pixels evenly over angle; 1.3 (the default) follows PS VR2's lens from the middle to 50
 * degrees out (research/06 7b). Hmd2 reads, per axis and eye, a table of n entries: entry i = the
 * stored position of rectilinear position (i + 0.5) / n (its "Fsr1dLut", sampled bilinearly).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#define WARP_PI 3.14159265358979323846

static inline double warp_sqrt(double x) {
#if defined(__x86_64__)
  double r;
  __asm__("sqrtsd %1, %0" : "=x"(r) : "x"(x));
  return r;
#else
  return __builtin_sqrt(x); /* host tests */
#endif
}

/* sin and cos by their series: |x| stays below 1.6 here (tangents up to 2.7) */
static inline double warp_sin(double x) {
  double t = x, s = x, x2 = x * x;
  for (int n = 1; n < 14; n++)
    t *= -x2 / ((2.0 * n) * (2.0 * n + 1.0)), s += t;
  return s;
}
static inline double warp_cos(double x) {
  double t = 1.0, s = 1.0, x2 = x * x;
  for (int n = 1; n < 14; n++)
    t *= -x2 / ((2.0 * n - 1.0) * (2.0 * n)), s += t;
  return s;
}
static inline double warp_tan(double x) { return warp_sin(x) / warp_cos(x); }

/* atan: halved twice (atan x = 2 atan(x / (1 + sqrt(1 + x^2)))), then its series */
static inline double warp_atan(double x) {
  int neg = x < 0;
  if (neg)
    x = -x;
  for (int i = 0; i < 2; i++)
    x = x / (1.0 + warp_sqrt(1.0 + x * x));
  double t = x, s = x, x2 = x * x;
  for (int n = 1; n < 40; n++)
    t *= -x2, s += t / (2.0 * n + 1.0);
  s *= 4.0;
  return neg ? -s : s;
}

struct warp_axis {
  double lo, hi, k;  /* edge tangents (both positive), strength */
  double t0, t1;     /* atan lo, atan hi */
};

static inline void warp_axis_set(struct warp_axis *a, double lo, double hi, double k) {
  a->lo = lo, a->hi = hi, a->k = k;
  a->t0 = warp_atan(lo), a->t1 = warp_atan(hi);
}

/* stored w -> rectilinear u */
static inline double warp_u(const struct warp_axis *a, double w) {
  double even = (warp_tan(-a->t0 + w * (a->t0 + a->t1)) + a->lo) / (a->lo + a->hi);
  return (1.0 - a->k) * w + a->k * even;
}

/* rectilinear u -> stored w, by bisection (u rises with w) */
static inline double warp_w(const struct warp_axis *a, double u) {
  double lo = 0.0, hi = 1.0;
  for (int i = 0; i < 44; i++) {
    double mid = 0.5 * (lo + hi);
    if (warp_u(a, mid) < u)
      lo = mid;
    else
      hi = mid;
  }
  return 0.5 * (lo + hi);
}

/* du/dw at the straight-ahead point (tan 0): the stored picture's pixels per unit u there are
 * n / (this), against n for a rectilinear one */
static inline double warp_du_dw_centre(const struct warp_axis *a) {
  return (1.0 - a->k) + a->k * (a->t0 + a->t1) / (a->lo + a->hi);
}

/* n stored pixels over this axis: how many there are per degree straight ahead */
static inline double warp_px_per_deg(const struct warp_axis *a, double n) {
  return n / (warp_du_dw_centre(a) * (a->lo + a->hi)) * (WARP_PI / 180.0);
}

/* the n that gives px_deg pixels per degree straight ahead */
static inline double warp_n_for(const struct warp_axis *a, double px_deg) {
  return px_deg * (180.0 / WARP_PI) * warp_du_dw_centre(a) * (a->lo + a->hi);
}

/* Hmd2's table: entry i = w at u = (i + 0.5) / n */
static inline void warp_hmd2_table(const struct warp_axis *a, float *out, unsigned n) {
  for (unsigned i = 0; i < n; i++)
    out[i] = (float)warp_w(a, (i + 0.5) / n);
}

/* the compositor's table: pixel i of n -> u at its centre, w = (i + 0.5) / n */
static inline void warp_pixel_table(const struct warp_axis *a, float *out, unsigned n) {
  for (unsigned i = 0; i < n; i++)
    out[i] = (float)warp_u(a, (i + 0.5) / n);
}

/* a tangent turned out by deg degrees: tan(atan t + deg) */
static inline double warp_widen(double t, double deg) {
  return warp_tan(warp_atan(t) + deg * (WARP_PI / 180.0));
}
