#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Ghost VR's logo: a white headset in front of a lens ring.

Drawn, not traced: every part is a distance field turned into a height map, lit by a small studio (a softbox
above, a strip on each side) and tinted by a thin-film coating, the rainbow sheen of a real lens. Nothing comes
from a manufacturer's headset or logo. The parts are layers, so the app can move and tint them on their own:

  ring    the lens: a turned metal ring, its lit groove and the fine rings of a Fresnel lens inside
  visor   the headset: side arms, a white shell with one line of light set into it, the dark seal behind
  flare   the light that crosses the shell once on the splash screen

logo.py <out.png> [size]   draws the app icon for a look
"""
import sys

import numpy as np
from PIL import Image

# The coating, once round: where each colour sits (turns), and the colour
COAT_AT = np.array([0.0, 0.16, 0.33, 0.52, 0.67, 0.79, 0.90, 1.0], np.float32)
COAT = np.array([(70, 212, 255), (70, 118, 255), (142, 92, 255), (250, 74, 168), (255, 104, 98), (255, 178, 92),
                 (104, 236, 196), (70, 212, 255)], np.float32) / 255
PEARL = np.array((250, 251, 255), np.float32) / 255


def step(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def coat(t):
    """The coating's colour at t (turns, wraps)."""
    t = np.asarray(t, np.float32) % 1.0
    return np.stack([np.interp(t, COAT_AT, COAT[:, i]).astype(np.float32) for i in range(3)], -1)


def grid(n, half=0.5):
    """x, y of an n by n tile, -half..half, y down."""
    a = (np.arange(n, dtype=np.float32) + 0.5) / n * 2 * half - half
    return np.meshgrid(a, a)


def blur(a, radius):
    """Three box passes: close to a Gaussian of that radius (px)."""
    r = max(1, int(round(radius)))
    for _ in range(3):
        for axis in (0, 1):
            pad = [(0, 0)] * a.ndim
            pad[axis] = (r + 1, r)
            c = np.cumsum(np.pad(a, pad, mode='edge'), axis=axis, dtype=np.float64)
            hi = np.take(c, range(2 * r + 1, c.shape[axis]), axis=axis)
            lo = np.take(c, range(0, c.shape[axis] - 2 * r - 1), axis=axis)
            a = ((hi - lo) / (2 * r + 1)).astype(np.float32)
    return a


def normals(h, px):
    """Surface normals of a height map; px is one pixel in the height's units."""
    gy, gx = np.gradient(h, px)
    z = 1 / np.sqrt(gx * gx + gy * gy + 1)
    return -gx * z, -gy * z, z


def studio(nx, ny, nz):
    """What a mirror with that normal sees: a wide softbox above, a strip each side, a dim floor."""
    rx, ry = 2 * nz * nx, -2 * nz * ny      # ry up
    rz = 2 * nz * nz - 1
    top = step(0.28, 0.62, ry) * (1 - step(0.93, 1.0, ry)) * step(-0.98, -0.6, rz + 0.2)
    left = step(0.52, 0.7, -rx) * (1 - step(0.86, 0.97, -rx)) * step(-0.75, -0.1, ry + 0.2)
    right = step(0.58, 0.72, rx) * (1 - step(0.84, 0.96, rx)) * step(-0.75, -0.1, ry + 0.2)
    sky = 0.30 + 0.34 * ry
    return np.clip(sky, 0.03, 1) + 0.95 * top + 0.55 * left + 0.4 * right


class Layer:
    """Premultiplied colour and coverage on an n by n tile."""

    def __init__(self, n):
        self.c = np.zeros((n, n, 3), np.float32)
        self.a = np.zeros((n, n), np.float32)

    def over(self, rgb, a):
        rgb = np.broadcast_to(np.asarray(rgb, np.float32), self.c.shape)
        a = np.asarray(a, np.float32)
        k = (1 - a)[..., None]
        self.c = rgb * a[..., None] + self.c * k
        self.a = a + self.a * (1 - a)

    def add(self, rgb, a):
        """Light: brightens, and covers as much as it shines."""
        light = np.asarray(rgb, np.float32) * np.asarray(a, np.float32)[..., None]
        self.c = self.c + light
        self.a = np.clip(np.maximum(self.a, light.max(-1)), 0, 1)

    def put(self, other):
        self.c = other.c + self.c * (1 - other.a)[..., None]
        self.a = other.a + self.a * (1 - other.a)

    def image(self, size=None):
        a = np.clip(self.a, 1e-6, 1)
        rgb = np.clip(self.c / a[..., None], 0, 1)
        out = (np.dstack([rgb, np.clip(self.a, 0, 1)]) * 255 + 0.5).astype(np.uint8)
        if size is None or size == out.shape[0]:
            return Image.fromarray(out, 'RGBA')
        # down in premultiplied space, or the edges take the colour of what's outside
        k = out.shape[0] // size
        assert out.shape[0] == size * k, (out.shape, size)
        c = np.clip(self.c, 0, 1).reshape(size, k, size, k, 3).mean((1, 3))
        al = np.clip(self.a, 0, 1).reshape(size, k, size, k).mean((1, 3))
        rgb = np.clip(c / np.clip(al, 1e-6, 1)[..., None], 0, 1)
        return Image.fromarray((np.dstack([rgb, al]) * 255 + 0.5).astype(np.uint8), 'RGBA')


RING_R = 0.345        # the metal ring's middle
RING_W = 0.027        # and half its width


def ring(n, fine=1.0):
    """The lens. `fine` (0..1) is how much of the small detail to draw: less for small sizes."""
    x, y = grid(n)
    px = 1 / n
    aa = 1.2 * px
    r = np.sqrt(x * x + y * y)
    turn = np.arctan2(y, x) / (2 * np.pi)
    col = coat(turn + 0.565)
    out = Layer(n)

    # inside: deep glass, darker to the middle, then the Fresnel rings lit by the coating
    disc = step(aa, -aa, r - RING_R)
    depth = step(0.0, RING_R, r)
    out.over(np.array((0.022, 0.032, 0.085)) + depth[..., None] ** 2 * np.array((0.04, 0.06, 0.16)), disc * 0.94)
    if fine > 0:
        wave = 0.5 + 0.5 * np.cos(2 * np.pi * r / 0.0125)
        lines = wave ** 5 * step(0.09, 0.30, r) * step(RING_R - 0.028, RING_R - 0.05, r)
        # a turned surface only shines along two opposite sweeps of light
        sweep = np.abs(np.cos(2 * np.pi * (turn + 0.13))) ** 7 + 0.55 * np.abs(np.cos(2 * np.pi * (turn - 0.14))) ** 18
        out.add(coat(turn + r * 1.5 + 0.1), lines * (0.10 + 0.75 * sweep) * 0.62 * fine)
        out.add(coat(turn + r * 1.1 + 0.1), sweep * step(0.04, 0.33, r) * disc * 0.10 * fine)

    # the lit groove on the ring's inner edge
    groove = np.exp(-((r - (RING_R - RING_W - 0.006)) / 0.0075) ** 2)
    out.add(col, groove * 1.0)
    out.add(col, np.exp(-((r - (RING_R - RING_W)) / 0.034) ** 2) * disc * 0.42)

    # the metal: a round profile with a step cut in it
    d = np.abs(r - RING_R) - RING_W
    q = np.clip((r - RING_R) / RING_W, -1, 1)
    h = RING_W * 0.95 * np.sqrt(np.clip(1 - q * q, 0, 1)) - 0.006 * step(0.10, 0.02, np.abs(q + 0.34)) * fine
    nx, ny, nz = normals(h, px)
    light = studio(nx, ny, nz)[..., None]
    metal = (np.array((0.50, 0.55, 0.70)) * 0.55 + col * 0.55) * light + 0.40 * light ** 3 * 0.55
    out.over(np.clip(metal, 0, 1.0), step(aa, -aa, d))
    out.over((0.01, 0.015, 0.04), np.exp(-((r - (RING_R + RING_W)) / (1.6 * px)) ** 2) * 0.35)
    return out


VW, VH = 0.425, 0.178   # the visor's half width and height


def visor_sdf(x, y, grow=0.0):
    """The front shell, by its distance (inside is negative): a wide rounded box, a touch narrower below, its
    edges bowed like something worn round a face, with the cut for the nose."""
    y = y + 0.085 * x * x * 2.2 - 0.012
    w = VW - 0.030 * step(-0.05, VH, y)
    qx, qy = np.abs(x) - (w - 0.135), np.abs(y) - (VH - 0.135)
    d = np.sqrt(np.maximum(qx, 0) ** 2 + np.maximum(qy, 0) ** 2) + np.minimum(np.maximum(qx, qy), 0) - 0.135
    nose = np.sqrt((x / 1.25) ** 2 + (y - VH - 0.052) ** 2) - 0.098
    k = 0.045                                   # smooth cut
    t = np.clip(0.5 - 0.5 * (d + nose) / k, 0, 1)
    d = d * (1 - t) - nose * t + k * t * (1 - t)
    return d - grow


GROOVE = 0.040         # how far in from the shell's edge its light line runs


def visor_light(n, fine=1.0):
    """The light line in the shell, as coverage: the part of the headset that takes the app's colours."""
    x, y = grid(n)
    d = visor_sdf(x, y, -GROOVE)
    half = 0.0034 if fine > 0 else 0.0075
    return np.exp(-(d / half) ** 2), np.exp(-(d / (half * 3.6)) ** 2) * step(0.02, -0.03, visor_sdf(x, y))


def visor(n, fine=1.0, light=True):
    """The headset: white all over its front, like the shell of a PS VR2 (nothing of Sony's is copied), a dark seal
    behind it and one line of light set into it. light=False leaves the line out."""
    x, y = grid(n)
    px = 1 / n
    aa = 1.2 * px
    out = Layer(n)
    body = visor_sdf(x, y)
    colour = coat(0.02 + 0.60 * (x / (2 * VW) + 0.5) + 0.10 * y)

    # the arms, going back round the head on each side
    for side in (-1, 1):
        u = side * x
        back = np.clip((u - 0.40) / 0.085, 0, 1)
        mid = y + 0.006 - 0.010 * back
        arm = np.maximum(np.abs(mid) - (0.060 - 0.020 * back), np.abs(u - 0.43) - 0.048)
        v_ = np.clip(mid / 0.060, -1, 1)
        glow_ = 0.42 + 0.75 * step(0.2, -0.75, v_) * step(-1.0, -0.80, v_) + 0.10 * (1 - v_)
        out.over(np.array((0.40, 0.44, 0.58)) * (glow_ * (1 - 0.70 * back))[..., None], step(aa, -aa, arm))
        out.over((0.01, 0.012, 0.03), np.exp(-((u - 0.447) / 0.0022) ** 2) * step(aa, -aa, arm) * 0.7 * fine)

    # the seal between the face and the shell: a dark lip showing under the edge
    seal = visor_sdf(x, y - 0.013, 0.007)
    out.over(np.array((0.030, 0.034, 0.060)) + 0.10 * step(-0.02, 0.004, seal)[..., None] * step(-0.1, 0.16, y)[..., None], step(aa, -aa, seal))

    # the shell: one white sheet, curved round the head, its edge turned over
    rim = np.clip(-body / 0.055, 0, 1)
    h = 0.050 * np.sqrt(np.clip(1 - (1 - rim) ** 2, 0, 1)) - 0.34 * x * x - 0.50 * (y + 0.04) ** 2
    if fine > 0:
        # a brow across the top and two cheeks below it, either side of the nose
        h = h + 0.0048 * step(-0.030, -0.058, y + 0.30 * x * x) * step(VW - 0.03, VW - 0.14, np.abs(x))
        h = h + 0.0060 * np.exp(-(((np.abs(x) - 0.235) / 0.085) ** 2 + ((y - 0.060) / 0.050) ** 2))
        g = visor_sdf(x, y, -GROOVE)
        h = h - 0.0042 * np.exp(-(g / 0.0055) ** 2) + 0.0030 * step(0.004, -0.010, g)
    nx, ny, nz = normals(h, px)
    key = np.clip(nx * -0.34 + ny * -0.62 + nz * 0.71, 0, 1)                       # a soft light above, to the left
    fill = np.clip(nx * 0.50 + ny * 0.10 + nz * 0.60, 0, 1)
    shade = 0.36 + 0.78 * key ** 1.5 + 0.12 * fill
    shade = shade - 0.15 * step(0.03, VH + 0.03, y) - 0.07 * step(0.30, VW, np.abs(x))
    shade = np.clip(shade, 0, 1.0)
    cool = np.array((0.52, 0.60, 0.86), np.float32)
    white = PEARL * shade[..., None] + cool * (0.36 * np.clip(0.88 - shade, 0, 1))[..., None]
    turned = step(0.55, 0.95, 1 - nz) * step(aa, -aa, body)
    white = white * (1 - 0.30 * turned[..., None]) + (coat(np.arctan2(y, x) / (2 * np.pi) + 0.565) if light else 0.6) * (0.26 * turned)[..., None]   # the ring's light on the turned edge
    out.over(np.clip(white, 0, 1), step(aa, -aa, body))
    bow = y + 0.30 * x * x
    sheen = step(-0.150, -0.120, bow) * step(-0.020, -0.105, bow) * step(VW - 0.05, VW - 0.17, np.abs(x)) * step(-0.030, -0.050, body)
    out.over((1, 1, 1), sheen * 0.75)

    if light:
        line, spill = visor_light(n, fine)
        out.over(colour * 0.92, spill * 0.34)
        out.over(np.clip(colour * 1.02 + 0.06, 0, 1), line)
    return out


def flare(n):
    """One bright band across the shell, for the splash screen's light."""
    x, y = grid(n)
    out = Layer(n)
    glass = visor_sdf(x, y, -0.004)
    inside = step(1.2 / n, -1.2 / n, glass)
    t = x * 0.92 + y * 0.6
    out.add((1, 1, 1), inside * (np.exp(-((t + 0.03) / 0.055) ** 2) * 0.85 + np.exp(-((t - 0.13) / 0.018) ** 2) * 0.5))
    return out


def shadow(a, n, dy, radius, strength):
    """A soft dark shape under a layer."""
    s = blur(np.roll(a, int(dy * n), axis=0), radius * n)
    return s * strength


def emblem(n, fine=1.0):
    """The whole logo on nothing."""
    out = ring(n, fine)
    v = visor(n, fine)
    out.over((0.0, 0.004, 0.02), shadow(v.a, n, 0.018, 0.022, 0.80) * np.clip(out.a, 0, 1))
    out.put(v)
    return out


def plate(n):
    """The icon's ground: night glass with the coating's light coming round from behind the ring."""
    x, y = grid(n)
    r = np.sqrt(x * x + y * y)
    turn = np.arctan2(y, x) / (2 * np.pi)
    out = Layer(n)
    base = np.array((0.016, 0.022, 0.060)) + (np.exp(-(r / 0.52) ** 2) ** 1.5)[..., None] * np.array((0.045, 0.065, 0.20))
    out.over(base, np.ones_like(r))
    col = coat(turn + 0.565)
    warm = np.clip(col[..., 0] - col[..., 2], 0, 1)[..., None]     # amber turns brown on black: keep it close to the ring
    out.add(col, np.exp(-((r - RING_R) / 0.085) ** 2) * 0.62)
    out.add(col * (1 - warm) + np.array((0.42, 0.10, 0.52)) * warm, np.exp(-((r - RING_R) / 0.24) ** 2) * 0.24)
    # wide, thin rings out to the corners, as light spreads in a lens
    for rr, w, k in ((0.452, 0.0016, 0.30), (0.498, 0.0012, 0.22), (0.552, 0.0012, 0.16), (0.612, 0.0012, 0.12)):
        out.add(coat(turn + rr * 2), np.exp(-((r - rr) / w) ** 2) * k * (0.35 + 0.65 * np.abs(np.cos(np.pi * (turn * 2 + rr * 3)))))
    out.a[:] = 1
    return out


def icon(size, fine=1.0, ss=3):
    n = size * ss
    p = plate(n)
    p.put(emblem(n, fine))
    p.a[:] = 1
    return p.image(size)


def mark(size, ss=12):
    """The top bar's logo in pieces, so it takes the focused game's colours: the white headset as it is, and the
    ring with its lens and the headset's light line as white masks the app tints."""
    n = size * ss
    x, y = grid(n)
    r = np.sqrt(x * x + y * y)
    head = visor(n, 0.0, light=False)
    line, _ = visor_light(n, 0.0)

    def mask(a):
        m = Layer(n)
        m.a = a.astype(np.float32)
        m.c = np.repeat(m.a[..., None], 3, -1)
        return m.image(size)
    lens = step(0.004, -0.004, r - (RING_R - 0.034)) * (0.34 + 0.46 * step(0.05, RING_R, r))
    band = step(0.004, -0.004, np.abs(r - RING_R) - 0.034)
    return {'mark-visor': head.image(size), 'mark-ring': mask(np.clip(lens + band, 0, 1)),
            'mark-ring-fade': mask(np.clip(lens + band, 0, 1) * step(0.42, -0.42, x * 0.7 + y * 0.7)), 'mark-line': mask(line)}


def halo(size):
    """The light the ring throws behind itself, for the splash screen; drawn larger by the app."""
    x, y = grid(size, 1.0)
    r = np.sqrt(x * x + y * y)
    col = coat(np.arctan2(y, x) / (2 * np.pi) + 0.565)
    a = np.exp(-((r - RING_R) / 0.13) ** 2) * 0.55 + np.exp(-(r / 0.50) ** 2) * 0.22
    a = a * step(1.0, 0.72, r)
    g = np.random.default_rng(4)
    a = np.clip(a + (g.random(a.shape, np.float32) - 0.5) / 160 * (a > 0.004), 0, 1)
    return Image.fromarray((np.dstack([col, a]) * 255 + 0.5).astype(np.uint8), 'RGBA')


if __name__ == '__main__':
    icon(int(sys.argv[2]) if len(sys.argv) > 2 else 512).convert('RGB').save(sys.argv[1])
