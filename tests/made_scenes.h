/* Scenes whose picture at any time is known exactly, for the tests of made pictures on both tracks (tests/pc/test_made.c,
 * tests/ps4/test_made.c): a textured world all round, the head turning, a ball flying across, a score hung at the head,
 * and another place altogether.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <math.h>
#include <stdint.h>

static void scene_mul(const float a[4], const float b[4], float o[4])
{
    const float r[4] = {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                        a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    for (int i = 0; i < 4; i++)
        o[i] = r[i];
}
static void scene_rot(const float q[4], const float v[3], float o[3])
{
    const float c[3] = {2 * (q[1] * v[2] - q[2] * v[1]), 2 * (q[2] * v[0] - q[0] * v[2]), 2 * (q[0] * v[1] - q[1] * v[0])};
    const float r[3] = {v[0] + q[3] * c[0] + q[1] * c[2] - q[2] * c[1], v[1] + q[3] * c[1] + q[2] * c[0] - q[0] * c[2],
                        v[2] + q[3] * c[2] + q[0] * c[1] - q[1] * c[0]};
    for (int i = 0; i < 3; i++)
        o[i] = r[i];
}
enum { STILL, TURNS, MOVES, SCORE, BOTH_, OTHER };
static float noise1(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}
static float noise(float x, float y)
{
    const float fx = floorf(x), fy = floorf(y);
    float a = x - fx, b = y - fy;
    const int i = (int)fx, j = (int)fy;
    a = a * a * (3 - 2 * a), b = b * b * (3 - 2 * b);
    const float p = noise1(i, j), q = noise1(i + 1, j), r = noise1(i, j + 1), t = noise1(i + 1, j + 1);
    return (p + (q - p) * a) * (1 - b) + (r + (t - r) * a) * b;
}
static void yaw_pitch(const float d[3], float *yaw, float *pitch) /* degrees, right and up */
{
    *yaw = atan2f(d[0], -d[2]) * 57.29578f;
    *pitch = atan2f(d[1], sqrtf(d[0] * d[0] + d[2] * d[2])) * 57.29578f;
}
static void head_quat(int what, float t, float q[4]) /* the head at time t: turning 2.4 degrees right and 0.8 up a frame */
{
    const float k = what == TURNS || what == SCORE || what == BOTH_ ? t : 0.0f, y = -2.4f * k / 57.29578f / 2, p = 0.8f * k / 57.29578f / 2;
    const float qy[4] = {0, sinf(y), 0, cosf(y)}, qp[4] = {sinf(p), 0, 0, cosf(p)};
    scene_mul(qy, qp, q);
}
static void seen(int what, const float world[3], const float head[3], float t, float c[3])
{
    float yaw, pitch;
    if (what == SCORE || what == BOTH_) { /* digits' worth of bars, hung at the head */
        yaw_pitch(head, &yaw, &pitch);
        const float x = (yaw + 8) / 0.8f, y = (pitch - 4) / 0.8f;
        if (x >= 0 && x < 20 && y >= 0 && y < 4 && noise1((int)x + 100, (int)y) > 0.5f) {
            c[0] = c[1] = c[2] = 0.95f;
            return;
        }
    }
    yaw_pitch(world, &yaw, &pitch);
    const float oy = yaw - (what == MOVES || what == BOTH_ ? -6 + 3.0f * t : 300), op = pitch + 10 - 1.0f * t;
    if (oy * oy + op * op < 49) { /* a ball of its own pattern, 3 degrees a frame across */
        const float n = noise(oy * 1.3f + 50, op * 1.3f + 50);
        c[0] = 0.3f + 0.6f * n, c[1] = 0.25f + 0.2f * n, c[2] = 0.15f;
        return;
    }
    const float s = what == OTHER ? 1.7f : 1.0f, o = what == OTHER ? 900 : 0;
    const float n = 0.5f * noise(yaw * 0.5f * s + o, pitch * 0.5f * s) + 0.3f * noise(yaw * 1.6f * s + o, pitch * 1.6f * s) + 0.2f * noise(yaw * 4 * s + o, pitch * 4 * s);
    c[0] = 0.15f + 0.5f * n, c[1] = 0.2f + 0.6f * n, c[2] = 0.35f + 0.5f * n * n;
}
/* What a view direction (right, up, back) of the head as it was at time q shows at time t. */
typedef struct { int what; float t, turned[4], rel[4]; } scene;
static scene scene_at(int what, float t, float q)
{
    scene s = {.what = what, .t = t};
    float now[4];
    head_quat(what, q, s.turned);
    head_quat(what, t, now);
    const float back[4] = {-now[0], -now[1], -now[2], now[3]};
    scene_mul(back, s.turned, s.rel);
    return s;
}
static void scene_colour(const scene *s, const float d[3], float c[3])
{
    float world[3], head[3];
    scene_rot(s->turned, d, world);
    scene_rot(s->rel, d, head);
    seen(s->what, world, head, s->t, c);
}
