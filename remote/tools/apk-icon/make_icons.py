#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Ghost VR Wireless's launcher icon, in the Ghost apps' template (Ghost Stream's
ps5stream/app/tools/gen_art.py: its rose to violet plate, the theghostonline.dev ghost,
a glyph cut through the body), with a wireless glyph: a dot under three arcs.

  make_icons.py OUT [--preview PNG]

Writes OUT/mipmap-{m,h,xh,xxh,xxxh}dpi/ic_wivrn_launcher.png (48 to 192 px), the names
WiVRn's Gradle build packs. Needs Pillow.
"""
import argparse
import math
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

SS = 8
GHOST_TOP = (252, 251, 255)
GHOST_BOTTOM = (233, 230, 248)
SHADOW = (20, 12, 50)
TILE_RADIUS = 15 / 64
ROSE = (255, 77, 125)
VIOLET = (122, 77, 255)
DENSITIES = {"mipmap-mdpi": 48, "mipmap-hdpi": 72, "mipmap-xhdpi": 96, "mipmap-xxhdpi": 144, "mipmap-xxxhdpi": 192}

# theghostonline.dev's ghost in its 64-unit tile: a domed head over a zig-zag hem (as gen_art.py).
GHOST_HEAD = (32, 31, 16)
GHOST_HEM = [(48, 52.5), (42.67, 48.5), (37.33, 52.5), (32, 48.5), (26.67, 52.5), (21.33, 48.5), (16, 52.5)]


def lerp(a, b, k):
    return tuple(round(x + (y - x) * k) for x, y in zip(a, b))


def glow_layer(s, cx, cy, r, rgb, alpha=1.0):
    g = Image.new("L", (s, s), 0)
    rr = r * s
    ImageDraw.Draw(g).ellipse((cx * s - rr, cy * s - rr, cx * s + rr, cy * s + rr), fill=round(255 * alpha))
    g = g.filter(ImageFilter.GaussianBlur(rr * 0.5))
    layer = Image.new("RGBA", (s, s), rgb + (255,))
    layer.putalpha(g)
    return layer


def plate(s):
    """Ghost Stream's plate: rose top left through violet to deep indigo bottom right."""
    small = 256
    img = Image.new("RGB", (small, small))
    px = img.load()
    stops = [(255, 120, 150), ROSE, (178, 70, 220), VIOLET, (64, 38, 178)]
    for y in range(small):
        for x in range(small):
            t = (x * 0.9 + y * 1.1) / (2 * (small - 1)) * (len(stops) - 1)
            i = min(int(t), len(stops) - 2)
            px[x, y] = lerp(stops[i], stops[i + 1], min(1.0, t - i))
    img = img.resize((s, s), Image.Resampling.BICUBIC).convert("RGBA")
    img = Image.alpha_composite(img, glow_layer(s, 0.18, 0.12, 0.42, (255, 170, 190), 0.55))
    light = Image.new("L", (s, s), 0)
    ImageDraw.Draw(light).ellipse((-0.25 * s, -0.55 * s, 0.85 * s, 0.45 * s), fill=46)
    light = light.filter(ImageFilter.GaussianBlur(s * 0.12))
    img = Image.composite(Image.new("RGBA", (s, s), (255, 255, 255, 255)), img, light)
    mask = Image.new("L", (s, s), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, s - 1, s - 1), radius=round(s * TILE_RADIUS), fill=255)
    img.putalpha(mask)
    return img


def glyph_wireless(d, k):
    """Wireless: a dot under three arcs opening upwards."""
    cx, cy = 32, 42.5
    r = 2.9
    d.ellipse(((cx - r) * k, (cy - r) * k, (cx + r) * k, (cy + r) * k), fill=255)
    t = 2.5
    for radius in (7.4, 12.6, 17.8):
        box = ((cx - radius) * k, (cy - radius) * k, (cx + radius) * k, (cy + radius) * k)
        d.arc(box, 225, 315, fill=255, width=round(t * k))


def ghost_mask(s):
    k = s / 64
    cx, cy, r = GHOST_HEAD
    head = [(cx + r * math.cos(a), cy + r * math.sin(a)) for a in (math.pi + math.pi * i / 96 for i in range(97))]
    m = Image.new("L", (s, s), 0)
    ImageDraw.Draw(m).polygon([(x * k, y * k) for x, y in head + GHOST_HEM], fill=255)
    g = Image.new("L", (s, s), 0)
    glyph_wireless(ImageDraw.Draw(g), k)
    return ImageChops.subtract(m, g)


def vertical(size, top, bottom):
    w, h = size
    col = Image.new("RGBA", (1, h))
    for y in range(h):
        col.putpixel((0, y), lerp(top, bottom, y / max(1, h - 1)) + (255,))
    return col.resize((w, h))


def icon(size):
    s = size * SS
    body = plate(s)
    mask = ghost_mask(s)
    out = Image.new("RGBA", (s, s), SHADOW + (0,))
    sh = mask.filter(ImageFilter.GaussianBlur(s * 0.022))
    out.putalpha(ImageChops.offset(sh, 0, round(s * 0.016)).point(lambda v: int(v * 0.45)))
    fill = vertical((s, s), GHOST_TOP, GHOST_BOTTOM)
    fill.putalpha(mask)
    body = Image.alpha_composite(body, Image.alpha_composite(out, fill))
    return body.resize((size, size), Image.Resampling.BOX)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--preview")
    a = ap.parse_args()
    for d, px in DENSITIES.items():
        p = Path(a.out) / d / "ic_wivrn_launcher.png"
        p.parent.mkdir(parents=True, exist_ok=True)
        icon(px).save(p)
    if a.preview:
        icon(512).save(a.preview)
    print("make_icons: " + ", ".join(DENSITIES))


if __name__ == "__main__":
    main()
