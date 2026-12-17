#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Ghost VR's backgrounds: night seen through a coated lens.

A great lens stands off the right of the screen: its fine rings cross the whole picture, and light runs over its
coating in long slow sweeps. The same place is behind every screen, in pieces the app puts together (ui/backdrop.jsx):

  bg-night   the place itself, unlit: opaque, the bottom layer
  bg-coat    the coating in its own colours, for when no game has the light (Settings, the splash screen, dialogs)
  bg-near    one light's share of the sweeps, white for the app to tint: low left, with a game's VR type colour
  bg-far     the other light's share: high right, with the colour of the game's art
  bg-veil    the night again with the top right cut away, laid over a game's art so the art melts into the place

bg-night is drawn at the screen's size, the others at half of it: they're soft, and the app's engine scales them.
"""
import numpy as np
from PIL import Image

from logo import coat, step

W, H = 1920, 1080
LENS = (1500.0, 400.0)      # the lens's middle
rng = np.random.default_rng(20261217)


def field(k):
    a = (np.arange(W // k, dtype=np.float32) + 0.5) * k
    b = (np.arange(H // k, dtype=np.float32) + 0.5) * k
    return np.meshgrid(a, b)


def noise(shape, cells, octaves=4, seed=1):
    """Smooth cloud noise, 0..1, `cells` across."""
    g = np.random.default_rng(seed)
    h, w = shape
    out, amp, total = np.zeros(shape, np.float32), 1.0, 0.0
    for o in range(octaves):
        cx = int(cells * 2 ** o)
        small = Image.fromarray(g.random((max(2, round(cx * h / w)) + 1, cx + 1), np.float32))
        out += amp * np.asarray(small.resize((w, h), Image.Resampling.BICUBIC))
        total += amp
        amp *= 0.5
    return np.clip(out / total, 0, 1)


def polar(x, y):
    dx, dy = x - LENS[0], y - LENS[1]
    return np.hypot(dx, dy), np.arctan2(dy, dx) / (2 * np.pi)


def rings(r, width=1.1, fade=True):
    """The lens's fine rings, a little wider apart further out; every fifth is stronger."""
    out = np.zeros_like(r)
    radius, gap, i = 150.0, 26.0, 0
    while radius < 2100:
        strong = 1.0 if i % 5 == 0 else 0.42
        out = np.maximum(out, strong * np.exp(-((r - radius) / width) ** 2))
        radius += gap
        gap *= 1.045
        i += 1
    return out


def sweeps(x, y, seed=3):
    """Light over the coating: wide streaks that follow the lens's curve, bent by slow noise."""
    r, t = polar(x, y)
    bend = noise(x.shape, 3, 3, seed)
    u = r / 1000 + 0.55 * (bend - 0.5)
    s = 0.5 + 0.5 * np.sin(2 * np.pi * (u * 1.9 + 0.12))
    s2 = 0.5 + 0.5 * np.sin(2 * np.pi * (u * 4.3 + 0.3 + 0.5 * np.sin(2 * np.pi * t)))
    return (s ** 2.4 * 0.75 + s2 ** 5 * 0.42) * step(120, 620, r) + 0.20 * step(620, 120, r)


def bloom(x, y, cx, cy, rx, ry, power=1.0):
    return np.exp(-(((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2)) ** power


def near_light(x, y):
    """Low left, along the bottom."""
    r, t = polar(x, y)
    place = bloom(x, y, 60, 1120, 1120, 560)
    return place * (0.34 + 0.95 * sweeps(x, y, 3)) + rings(r, 1.7) * (place ** 0.6) * 0.40


def far_light(x, y):
    """High right, round the lens."""
    r, t = polar(x, y)
    place = bloom(x, y, 1640, 120, 900, 560)
    return place * (0.36 + 0.95 * sweeps(x, y, 7)) + rings(r, 1.7) * (place ** 0.6) * 0.42


def dither(a, seed=9):
    """Float 0..1 to 8 bits with a triangle of noise, so long dark ramps show no steps."""
    g = np.random.default_rng(seed)
    n = g.random(a.shape, np.float32) - g.random(a.shape, np.float32)
    return np.clip(a * 255 + 0.5 + n * 0.9, 0, 255).astype(np.uint8)


def night(k=1):
    x, y = field(k)
    r, t = polar(x, y)
    shape = x.shape
    low = np.array((0.016, 0.022, 0.050), np.float32)
    high = np.array((0.052, 0.072, 0.150), np.float32)
    lift = np.clip(0.18 + 0.75 * bloom(x, y, 1560, 250, 1150, 780) + 0.22 * bloom(x, y, 100, 1080, 900, 460), 0, 1)
    c = low + (high - low) * lift[..., None]
    cloud = noise(shape, 4, 5, 11)
    c = c * (0.72 + 0.56 * cloud[..., None])
    s = sweeps(x, y, 5)
    c = c + np.array((0.020, 0.030, 0.066), np.float32) * (s * (0.30 + 0.7 * lift))[..., None]
    # the rings, catching light on two sides of the lens
    caught = 0.22 + 0.78 * np.abs(np.cos(2 * np.pi * (t + 0.09))) ** 5
    c = c + np.array((0.17, 0.22, 0.36), np.float32) * (rings(r, 1.0 * (1.5 if k > 1 else 1)) * caught * (0.16 + 0.84 * lift) * 0.34)[..., None]
    # dust: a few hundred far points, none near the text's edge
    g = np.random.default_rng(21)
    dust = np.zeros(shape, np.float32)
    for _ in range(420):
        px_, py_ = g.random() * W, g.random() ** 1.3 * H
        size, bright = 0.7 + 1.1 * g.random() ** 4, 0.10 + 0.55 * g.random() ** 5
        bright *= 0.35 + 0.65 * min(1.0, px_ / 900)
        if py_ < 116:
            continue   # the top bar: a point beside a tab's name reads as a full stop
        ix, iy = int(px_ / k), int(py_ / k)
        x0, x1, y0, y1 = max(0, ix - 4), min(shape[1], ix + 5), max(0, iy - 4), min(shape[0], iy + 5)
        dust[y0:y1, x0:x1] = np.maximum(dust[y0:y1, x0:x1], bright * np.exp(-((x[y0:y1, x0:x1] - px_) ** 2 + (y[y0:y1, x0:x1] - py_) ** 2) / (size * size * k)))
    c = c + np.array((0.75, 0.85, 1.0), np.float32) * dust[..., None]
    return np.clip(c, 0, 1)


def picture(rgb):
    return Image.fromarray(dither(rgb), 'RGB')


def tinted(alpha, seed=9):
    out = np.full(alpha.shape + (4,), 255, np.uint8)
    out[..., 3] = dither(np.clip(alpha, 0, 1), seed)
    return Image.fromarray(out, 'RGBA')


def coating(k=2):
    """Both lights in the coating's own colours."""
    x, y = field(k)
    r, t = polar(x, y)
    a = np.clip(near_light(x, y) * 0.46 + far_light(x, y) * 0.60, 0, 0.9)
    c = coat(0.13 + (x / W) * 0.40 - (y / H) * 0.20 + 0.10 * noise(x.shape, 3, 3, 31))   # cyan low left, violet, magenta high right
    out = np.dstack([c, a])
    return Image.fromarray(dither(out, 10), 'RGBA')


def veil_alpha(x, y):
    """How much night lies over a game's art: all of it on the left and below, none at the top right."""
    left = 1 - step(560, 1400, x + 0.10 * y)
    below = step(470, 850, y + 0.10 * (W - x) * 0.35)
    top = 0.55 * (1 - step(0, 190, y))                 # under the top bar
    a = 1 - (1 - left) * (1 - below) * (1 - top)
    return np.clip(a, 0, 1)


def veil(k=2):
    x, y = field(k)
    c = night(k)
    return Image.fromarray(dither(np.dstack([c, veil_alpha(x, y)]), 12), 'RGBA')


def build():
    x, y = field(2)
    return {
        'bg-night': picture(night()),
        'bg-coat': coating(),
        'bg-near': tinted(np.clip(near_light(x, y) * 0.54, 0, 0.8), 13),
        'bg-far': tinted(np.clip(far_light(x, y) * 0.50, 0, 0.8), 14),
        'bg-veil': veil(),
    }


def compose(parts, near=None, far=None, art=None):
    """What the app shows, for a look here: the house colours, or a game's two and its art."""
    size = (W, H)
    up = lambda im: im.resize(size, Image.Resampling.BILINEAR)
    out = parts['bg-night'].convert('RGBA')
    if art is not None:
        out = art.resize(size).convert('RGBA')
        out.alpha_composite(up(parts['bg-veil']))
    if near is None:
        out.alpha_composite(up(parts['bg-coat']))
    else:
        for name, rgb in (('bg-near', near), ('bg-far', far)):
            m = up(parts[name])
            layer = Image.new('RGBA', size, tuple(rgb) + (255,))
            layer.putalpha(m.getchannel('A'))
            out.alpha_composite(layer)
    return out.convert('RGB')


if __name__ == '__main__':
    import sys
    parts = build()
    for name, im in parts.items():
        im.save(f'{sys.argv[1]}/{name}.png')
    a, b = compose(parts), compose(parts, (255, 138, 31), (70, 130, 255))
    sheet = Image.new('RGB', (1920, 540))
    sheet.paste(a.resize((960, 540), Image.Resampling.LANCZOS), (0, 0))
    sheet.paste(b.resize((960, 540), Image.Resampling.LANCZOS), (960, 0))
    sheet.save(f'{sys.argv[1]}/night-sheet.png')
