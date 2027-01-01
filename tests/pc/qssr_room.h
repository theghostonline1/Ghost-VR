/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * qssr_room.h: a room to look at, for QSSR in the headset runtime (test_qssr_stage.c): textured walls at several distances
 * and a disc that flies through it. Any ray's colour and place are known exactly, so are every pixel's motion and the
 * picture that a game with endless samples would draw. */
#ifndef QSSR_ROOM_H
#define QSSR_ROOM_H
#include <math.h>
#include <stdint.h>
#include <stdlib.h>

typedef struct { double p[3], q[4]; } room_eye;                 /* place and turn (x y z w) */
typedef struct { double at[3], c[3]; int thing, wall; } room_spot; /* what a ray meets: where, its colour (display values), which */

static double room_disc[2] = {-0.6, 0.9}, room_disc_was = -0.6; /* the disc's middle at 2.2 m, and its x a frame before */
#define ROOM_DISC_Z -2.2
#define ROOM_DISC_R 0.35

static void room_turn(const double q[4], const double v[3], double o[3], int back)
{
    const double x = back ? -q[0] : q[0], y = back ? -q[1] : q[1], z = back ? -q[2] : q[2], w = q[3];
    const double t[3] = {2 * (y * v[2] - z * v[1]), 2 * (z * v[0] - x * v[2]), 2 * (x * v[1] - y * v[0])};
    o[0] = v[0] + w * t[0] + y * t[2] - z * t[1], o[1] = v[1] + w * t[1] + z * t[0] - x * t[2], o[2] = v[2] + w * t[2] + x * t[1] - y * t[0];
}
static double room_hash(int x, int y, int k)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)k * 2147483647u;
    h = (h ^ h >> 13) * 1274126177u;
    return (double)((h ^ h >> 16) & 0xFFFF) / 65535;
}
static double room_noise(double x, double y, int k)
{
    const int i = (int)floor(x), j = (int)floor(y);
    double u = x - i, v = y - j;
    u = u * u * (3 - 2 * u), v = v * v * (3 - 2 * v);
    return (room_hash(i, j, k) * (1 - u) + room_hash(i + 1, j, k) * u) * (1 - v) + (room_hash(i, j + 1, k) * (1 - u) + room_hash(i + 1, j + 1, k) * u) * v;
}
/* A wall's paint at u, v metres: soft shades, grain and tiles, as finely as a pixel that covers fu x fv metres of it can
 * show (a game's textures are filtered; the edges of its things are not). */
static double room_fades(double cells) { return cells < 0.5 ? 1 : cells > 1.25 ? 0 : (1.25 - cells) / 0.75; }
static double room_grain(double u, double v, double fu, double fv, double f, int k)
{
    const double much = room_fades(fu * f) * room_fades(fv * f);
    return much > 0 ? 0.5 + (room_noise(u * f, v * f, k) - 0.5) * much : 0.5;
}
static double room_side(double x, double wide, int *other) /* how much of the cell beside it a pixel at x sees too */
{
    const double f = x - floor(x), half = fmin(fmax(wide, 1e-6), 1) / 2;
    *other = f > 0.5 ? 1 : -1;
    const double in = f > 0.5 ? 1 - f : f; /* to the edge */
    return in < half ? 0.5 - in / (2 * half) : 0;
}
static void room_paint(double u, double v, double fu, double fv, int k, double c[3])
{
    const double soft = room_noise(u * 1.3, v * 1.3, k), grain = room_grain(u, v, fu, fv, 17, k + 9) * 0.6 + room_grain(u, v, fu, fv, 41, k + 5) * 0.4;
    int iu, iv;
    const double x = u * 5, y = v * 5, su = room_side(x, fu * 5, &iu), sv = room_side(y, fv * 5, &iv);
    double tile = 0;
    for (int i = 0; i < 4; i++)
        tile += (room_hash((int)floor(x) + (i & 1 ? iu : 0), (int)floor(y) + (i & 2 ? iv : 0), k + 3) < 0.35 ? 0.35 : 0) * (i & 1 ? su : 1 - su) * (i & 2 ? sv : 1 - sv);
    const double line = fabs(v * 20 - floor(v * 20) - 0.5), wide = fmax(fv * 20, 1e-6), much = room_fades(wide * 2);
    const double fine = -0.2 * (0.24 + (fmin(fmax((0.12 - line) / wide + 0.5, 0), 1) - 0.24) * much);
    for (int i = 0; i < 3; i++)
        c[i] = 0.18 + 0.3 * soft + 0.25 * grain * (i == 1 ? 1 : 0.8) + tile * (i == k % 3 ? 1 : 0.35) + fine;
    for (int i = 0; i < 3; i++)
        c[i] = c[i] < 0.02 ? 0.02 : c[i] > 0.98 ? 0.98 : c[i];
}
/* where a ray (tangents right, up) meets a wall's plane, along two of the room's axes: how much a pixel of px x py covers */
static void room_covers(const room_eye *e, double x, double y, double px, double py, int axis, double at, int a, int b, double f[2])
{
    double p[3][2];
    for (int i = 0; i < 3; i++) {
        const double local[3] = {x + (i == 1 ? px : 0), y + (i == 2 ? py : 0), -1};
        double d[3];
        room_turn(e->q, local, d, 0);
        const double t = (at - e->p[axis]) / d[axis];
        p[i][0] = e->p[a] + d[a] * t, p[i][1] = e->p[b] + d[b] * t;
    }
    for (int i = 0; i < 2; i++)
        f[i] = fmin(hypot(p[1][i] - p[0][i], p[2][i] - p[0][i]), 10);
}
/* tangents: right, up; and a pixel's size */
static room_spot room_look(const room_eye *e, double x, double y, double px, double py)
{
    double f[2];
    const double local[3] = {x, y, -1};
    double d[3], best = 1e9;
    room_spot s = {{0, 0, 0}, {0, 0, 0}, 0, 0};
    room_turn(e->q, local, d, 0);
    static const struct { int axis; double at; } wall[6] = {{2, -6}, {2, 6}, {1, 0}, {1, 3.1}, {0, -3}, {0, 3.5}};
    int hit = 0;
    for (int i = 0; i < 6; i++) {
        const double t = (wall[i].at - e->p[wall[i].axis]) / d[wall[i].axis];
        if (t > 1e-6 && t < best)
            best = t, hit = i;
    }
    for (int i = 0; i < 3; i++)
        s.at[i] = e->p[i] + d[i] * best;
    const double z = (ROOM_DISC_Z - e->p[2]) / d[2], u = e->p[0] + d[0] * z - room_disc[0], v = e->p[1] + d[1] * z - room_disc[1];
    if (z > 1e-6 && z < best && u * u + v * v < ROOM_DISC_R * ROOM_DISC_R) {
        for (int i = 0; i < 3; i++)
            s.at[i] = e->p[i] + d[i] * z;
        s.thing = 1;
        room_covers(e, x, y, px, py, 2, ROOM_DISC_Z, 0, 1, f);
        room_paint(u * 2, v * 2, f[0] * 2, f[1] * 2, 77, s.c);
        s.c[0] = 0.4 + 0.6 * s.c[0];
        return s;
    }
    const int a = wall[hit].axis;
    s.wall = hit;
    room_covers(e, x, y, px, py, a, wall[hit].at, a == 0 ? 2 : 0, a == 1 ? 2 : 1, f);
    room_paint(s.at[a == 0 ? 2 : 0], s.at[a == 1 ? 2 : 1], f[0], f[1], hit + 1, s.c);
    return s;
}
/* where a place in the room is in an eye's view, tangents right and up; 0: behind it */
static int room_see(const room_eye *e, const double at[3], double out[2])
{
    const double v[3] = {at[0] - e->p[0], at[1] - e->p[1], at[2] - e->p[2]};
    double l[3];
    room_turn(e->q, v, l, 1);
    if (l[2] > -1e-6)
        return 0;
    out[0] = l[0] / -l[2], out[1] = l[1] / -l[2];
    return 1;
}
static double room_light(double c) { return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }
static double room_shown(double c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1 / 2.4) - 0.055; }
/* a pixel's whole area: n x n samples over it, added up as light */
static void room_area(const room_eye *e, double x0, double y0, double dx, double dy, int n, double c[3])
{
    double sum[3] = {0, 0, 0};
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            const room_spot s = room_look(e, x0 + (i + 0.5) / n * dx, y0 + (j + 0.5) / n * dy, dx, dy);
            for (int k = 0; k < 3; k++)
                sum[k] += room_light(s.c[k]);
        }
    for (int k = 0; k < 3; k++)
        c[k] = room_shown(sum[k] / (n * n));
}
#endif
