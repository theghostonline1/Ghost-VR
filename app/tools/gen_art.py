#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Bake Ghost VR's brand art.

Ghost VR is Ghost Play's sibling: the same theghostonline.dev ghost, with "VR" cut through the
body where Ghost Play has its play triangle, on a plate in the colours of the VR types the app
shows (PS VR blue, OpenVR green, OpenXR teal, UEVR orange, REFramework red, R.E.A.L. VR pink,
other amber). Everything is drawn once at the render-pixel size the app shows it. Outputs:

  ghost-vr/assets/*.png         splash plate, ghost, corner mask, small mark
  ghost-vr/art.js               splash placement and sizes (render px), generated
  ghost-vr/sce_sys/*.png        icon0 (512), pic0 and pic1 (1920x1080)

  gen_art.py [--plate spectrum|bands|mesh] [--preview <png>]

--preview draws every plate style side by side as the home screen shows tiles, for picking one.
Run with a Python that has Pillow, e.g. the ps5-react venv:
  <ps5-react>/.venv/bin/python app/tools/gen_art.py
"""
import argparse
import json
import math
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

HERE = Path(__file__).resolve().parent
APP = HERE.parent / "ghost-vr"
SS = 8  # supersampling: drawn large, box-filtered down

BG = (13, 12, 22)
INK = (244, 242, 250)
SOFT = (206, 202, 224)
GHOST_TOP = (252, 251, 255)
GHOST_BOTTOM = (233, 230, 248)
SHADOW = (20, 12, 50)
TILE_RADIUS = 15 / 64

# The VR types, in the order the app lists them (src/theme.js holds the same values).
TYPES = [
    ("psvr", (61, 125, 255)),
    ("openvr", (43, 212, 107)),
    ("openxr", (24, 198, 208)),
    ("uevr", (255, 138, 31)),
    ("refw", (240, 72, 72)),
    ("realvr", (240, 71, 154)),
    ("other", (245, 184, 46)),
]
BRAND = (132, 102, 255)

RENDER = json.loads((APP / "app.json").read_text())["render"] if (APP / "app.json").exists() else {
    "width": 1920, "height": 1080}
SPLASH_PLATE = 216
SPLASH_LEFT = (RENDER["width"] - SPLASH_PLATE) // 2
SPLASH_TOP = 354
SMALL_MARK = 48


def down(img, size):
    return img.resize(size, Image.Resampling.BOX)


def rounded_mask(size, radius):
    m = Image.new("L", size, 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, size[0] - 1, size[1] - 1), radius=radius, fill=255)
    return m


def lerp(a, b, k):
    return tuple(round(x + (y - x) * k) for x, y in zip(a, b))


def ramp(stops, t):
    """Colour at t (0..1) along evenly spaced stops."""
    t = min(max(t, 0.0), 1.0) * (len(stops) - 1)
    i = min(int(t), len(stops) - 2)
    return lerp(stops[i], stops[i + 1], t - i)


# Hue order reads as one sweep: pink, red, orange, amber, green, teal, blue.
SWEEP = [dict(TYPES)[k] for k in ("realvr", "refw", "uevr", "other", "openvr", "openxr", "psvr")]


def plate_spectrum(s):
    """A smooth diagonal sweep through the type colours, top left to bottom right."""
    small = 256
    img = Image.new("RGB", (small, small))
    px = img.load()
    for y in range(small):
        for x in range(small):
            px[x, y] = ramp(SWEEP, (x + y) / (2 * (small - 1)))
    return img.resize((s, s), Image.Resampling.BICUBIC).convert("RGBA")


def plate_bands(s):
    """Seven diagonal bands, one per type, with soft seams."""
    small = 512
    img = Image.new("RGB", (small, small))
    px = img.load()
    n = len(SWEEP)
    for y in range(small):
        for x in range(small):
            t = (x + y) / (2 * (small - 1)) * n
            i = min(int(t), n - 1)
            f = t - i
            c = SWEEP[i]
            if f > 0.88 and i + 1 < n:  # a short blend into the next band
                c = lerp(c, SWEEP[i + 1], (f - 0.88) / 0.12)
            px[x, y] = c
    return img.resize((s, s), Image.Resampling.BICUBIC).convert("RGBA")


def plate_mesh(s):
    """A deep violet plate lit by glows in the type colours from every side."""
    img = Image.new("RGBA", (s, s), (30, 18, 78, 255))
    t = dict(TYPES)
    for (cx, cy), rgb, r in (((0.05, 0.0), t["psvr"], 0.62), ((0.95, 0.02), t["realvr"], 0.58),
                             ((1.0, 0.62), t["refw"], 0.42), ((0.9, 1.0), t["uevr"], 0.55),
                             ((0.42, 1.05), t["other"], 0.36), ((0.0, 0.95), t["openvr"], 0.55),
                             ((0.0, 0.48), t["openxr"], 0.4)):
        g = Image.new("L", (s, s), 0)
        rr = r * s
        ImageDraw.Draw(g).ellipse((cx * s - rr, cy * s - rr, cx * s + rr, cy * s + rr), fill=255)
        g = g.filter(ImageFilter.GaussianBlur(rr * 0.5))
        layer = Image.new("RGBA", (s, s), rgb + (255,))
        layer.putalpha(g)
        img = Image.alpha_composite(img, layer)
    return img


PLATES = {"spectrum": plate_spectrum, "bands": plate_bands, "mesh": plate_mesh}


def plate_layer(s, style, radius_k=TILE_RADIUS):
    body = PLATES[style](s)
    # Soft light from the upper left, as Ghost Play's plate.
    light = Image.new("L", (s, s), 0)
    ImageDraw.Draw(light).ellipse((-0.25 * s, -0.55 * s, 0.85 * s, 0.45 * s), fill=46)
    light = light.filter(ImageFilter.GaussianBlur(s * 0.12))
    body = Image.composite(Image.new("RGBA", (s, s), (255, 255, 255, 255)), body, light)
    mask = rounded_mask((s, s), round(s * radius_k)) if radius_k else Image.new("L", (s, s), 255)
    body.putalpha(mask)
    return body, mask


# theghostonline.dev's ghost in its 64-unit tile: a domed head over a zig-zag hem.
GHOST_HEAD = (32, 31, 16)
GHOST_HEM = [(48, 52.5), (42.67, 48.5), (37.33, 52.5), (32, 48.5), (26.67, 52.5), (21.33, 48.5), (16, 52.5)]
VR_CY = 34.0 / 64  # the letters sit where Ghost Play's play triangle sits
VR_H = 0.205       # cap height as a share of the tile


def font(weight, px):
    return ImageFont.truetype(str(APP / "assets" / f"Inter-{weight}.ttf"), px)


def vr_mask(s):
    """"VR" in Inter Bold, centred on the ghost's face, as a coverage mask."""
    m = Image.new("L", (s, s), 0)
    d = ImageDraw.Draw(m)
    size = round(s * VR_H / 0.727)  # Inter's cap height is about 0.727 em
    f = font("Bold", size)
    track = -0.02 * size
    widths = [d.textlength(ch, font=f) for ch in "VR"]
    total = sum(widths) + track
    x = s / 2 - total / 2
    top, bottom = f.getbbox("V")[1], f.getbbox("V")[3]
    y = s * VR_CY - (top + bottom) / 2
    for ch, w in zip("VR", widths):
        d.text((x, y), ch, font=f, fill=255)
        x += w + track
    return m


def ghost_mask(s):
    k = s / 64
    cx, cy, r = GHOST_HEAD
    head = [(cx + r * math.cos(a), cy + r * math.sin(a)) for a in (math.pi + math.pi * i / 96 for i in range(97))]
    m = Image.new("L", (s, s), 0)
    ImageDraw.Draw(m).polygon([(x * k, y * k) for x, y in head + GHOST_HEM], fill=255)
    return ImageChops.subtract(m, vr_mask(s))


def vertical(size, top, bottom):
    w, h = size
    col = Image.new("RGBA", (1, h))
    for y in range(h):
        col.putpixel((0, y), lerp(top, bottom, y / max(1, h - 1)) + (255,))
    return col.resize((w, h))


def shape_layer(s, mask, shadow=True):
    out = Image.new("RGBA", (s, s), SHADOW + (0,))
    if shadow:
        sh = mask.filter(ImageFilter.GaussianBlur(s * 0.022))
        out.putalpha(ImageChops.offset(sh, 0, round(s * 0.016)).point(lambda v: int(v * 0.45)))
    fill = vertical((s, s), GHOST_TOP, GHOST_BOTTOM)
    fill.putalpha(mask)
    return Image.alpha_composite(out, fill)


def mark(size, style, ghost=True, radius_k=TILE_RADIUS):
    s = size * SS
    body, _ = plate_layer(s, style, radius_k)
    if ghost:
        body = Image.alpha_composite(body, shape_layer(s, ghost_mask(s)))
    return down(body, (size, size))


def glow(size, center, radius, rgb, alpha):
    g = Image.new("L", size, 0)
    cx, cy = center
    ImageDraw.Draw(g).ellipse((cx - radius, cy - radius, cx + radius, cy + radius), fill=round(255 * alpha))
    g = g.filter(ImageFilter.GaussianBlur(radius * 0.45))
    layer = Image.new("RGBA", size, rgb + (255,))
    layer.putalpha(g)
    return layer


def snap_box(alpha):
    l, t, r, b = alpha.getbbox()
    return l, t, r, b


# --- the PlayStation-style lettering ---------------------------------------------------------
# Letters built like the PS4 logo: one stroke 1/6 of the cap height wide, square ends, corners
# rounded on a one-stroke centreline radius, the P's stem only below its bowl, P and S tucked into
# each other. Paths are in stroke units on a 6-unit cap height: ("L", x0, y0, x1, y1) is a straight
# run, ("A", cx, cy, r, start, end) an arc (degrees clockwise from 3 o'clock, PIL's convention),
# ("O", x, y) a round joint.

def _p_paths(x, width=6.3, leg=False):
    paths = [("L", x, 0.5, x + width, 0.5), ("A", x + width, 1.75, 1.25, 270, 450),
             ("L", x + width, 3.0, x + 1.5, 3.0), ("A", x + 1.5, 4.0, 1.0, 180, 270), ("L", x + 0.5, 4.0, x + 0.5, 6.2)]
    if leg:
        paths.append(("L", x + width - 1.4, 3.0, x + width + 1.3, 6.4))
    return paths


GLYPHS = {
    "P": (lambda x: _p_paths(x), 7.0),
    "R": (lambda x: _p_paths(x, 5.3, leg=True), 8.4),
    "S": (lambda x: [("L", x, 5.5, x + 3.5, 5.5), ("A", x + 3.5, 4.5, 1.0, 0, 90), ("L", x + 4.5, 4.5, x + 4.5, 1.5),
                     ("A", x + 5.5, 1.5, 1.0, 180, 270), ("L", x + 5.5, 0.5, x + 9.0, 0.5)], 8.5),
    "4": (lambda x: [("L", x + 7.0, 0.5, x + 7.0, 6.2), ("L", x + 7.0, 0.5, x + 0.5, 4.5), ("L", x + 0.5, 4.5, x + 8.5, 4.5),
                     ("O", x + 7.0, 0.5), ("O", x + 0.5, 4.5)], 9.5),
    "5": (lambda x: [("L", x + 2.2, 0.5, x + 8.4, 0.5), ("L", x + 2.2, 0.5, x + 2.2, 2.85), ("L", x + 2.2, 2.85, x + 6.4, 2.85),
                     ("A", x + 6.4, 4.175, 1.325, 270, 450), ("L", x + 6.4, 5.5, x + 1.2, 5.5), ("O", x + 2.2, 0.5),
                     ("O", x + 2.2, 2.85)], 9.3),
    "V": (lambda x: [("L", x + 0.4, -0.5, x + 3.4, 5.5), ("L", x + 3.4, 5.5, x + 6.4, -0.5), ("O", x + 3.4, 5.5)], 7.6),
    "2": (lambda x: [("L", x, 0.5, x + 5.0, 0.5), ("A", x + 5.0, 1.75, 1.25, 270, 450), ("L", x + 5.0, 3.0, x + 1.5, 3.0),
                     ("A", x + 1.5, 4.0, 1.0, 180, 270), ("L", x + 0.5, 4.0, x + 0.5, 4.5), ("A", x + 1.5, 4.5, 1.0, 90, 180),
                     ("L", x + 1.5, 5.5, x + 7.2, 5.5)], 8.2),
    " ": (lambda x: [], 2.6),
}


def _draw_paths(d, paths, k):
    for p in paths:
        if p[0] == "L":
            _, x0, y0, x1, y1 = p
            dx, dy = x1 - x0, y1 - y0
            n = math.hypot(dx, dy) or 1
            ox, oy = -dy / n * 0.5, dx / n * 0.5
            d.polygon([((x0 + ox) * k, (y0 + oy) * k), ((x1 + ox) * k, (y1 + oy) * k),
                       ((x1 - ox) * k, (y1 - oy) * k), ((x0 - ox) * k, (y0 - oy) * k)], fill=255)
        elif p[0] == "A":
            _, cx, cy, r, a0, a1 = p
            R = (r + 0.5) * k
            d.arc((cx * k - R, cy * k - R, cx * k + R, cy * k + R), a0, a1, fill=255, width=round(k))
        elif p[0] == "O":
            _, x, y = p
            d.ellipse(((x - 0.5) * k, (y - 0.5) * k, (x + 0.5) * k, (y + 0.5) * k), fill=255)


def logotype(text, height):
    """White PlayStation-style lettering, `height` render px tall (the cap height), as a tintable mask."""
    s = 8
    k = height * s / 6
    x, paths = 0.0, []
    for ch in text:
        build, advance = GLYPHS[ch]
        paths += build(x)
        x += advance
    m = Image.new("L", (round((x + 2) * k), round(6 * k)), 0)
    _draw_paths(ImageDraw.Draw(m), paths, k)
    m = m.crop((0, 0, m.getbbox()[2], m.height))  # the cap band squares the V's tops and the stems
    m = m.resize((max(1, round(m.width / s)), height), Image.Resampling.BOX)
    out = Image.new("RGBA", m.size, (255, 255, 255, 0))
    out.putalpha(m)
    return out


# --- status icons (white masks on a 24-unit grid, the app tints them) -------------------------

def _icon_canvas(size):
    s = size * 8
    return Image.new("L", (s, s), 0), s / 24


def _controller(d, u, cx, cy, scale=1.0):
    """A DualSense from the front, filled: the body and its two grips."""
    k = u * scale
    d.rounded_rectangle((cx - 5.2 * k, cy - 3.0 * k, cx + 5.2 * k, cy + 1.6 * k), radius=2.2 * k, fill=255)
    for side in (-1, 1):
        gx = cx + side * 3.4 * k
        d.ellipse((gx - 2.1 * k, cy - 2.2 * k, gx + 2.1 * k, cy + 4.6 * k), fill=255)


def icon_vr2(size):
    """The PS VR2 headset from the side: the crescent head band arching over the egg-shaped front
    scope, which carries two cameras."""
    m, u = _icon_canvas(size)
    band = Image.new("L", m.size, 0)
    bd = ImageDraw.Draw(band)
    bd.ellipse((7.0 * u, 3.0 * u, 23.4 * u, 15.6 * u), fill=255)
    bd.ellipse((7.6 * u, 6.0 * u, 23.0 * u, 19.0 * u), fill=0)
    bd.rectangle((0, 12.4 * u, 24 * u, 24 * u), fill=0)                  # only the arch
    bd.polygon([(21.6 * u, 9.0 * u), (23.6 * u, 9.2 * u), (23.0 * u, 14.6 * u)], fill=255)  # the tail down
    m = ImageChops.lighter(m, band)
    scope = Image.new("L", m.size, 0)
    ImageDraw.Draw(scope).ellipse((1.2 * u, 9.4 * u, 15.2 * u, 19.4 * u), fill=255)
    scope = scope.rotate(-8, center=(8 * u, 14 * u), resample=Image.Resampling.BICUBIC)
    m = ImageChops.lighter(m, scope)
    d = ImageDraw.Draw(m)
    d.ellipse((9.4 * u, 10.8 * u, 11.6 * u, 13.0 * u), fill=0)            # cameras
    d.ellipse((4.2 * u, 16.0 * u, 5.9 * u, 17.7 * u), fill=0)
    return m.resize((size, size), Image.Resampling.BOX)


def icon_ps5(size):
    """A standing PS5 with a DualSense in front of it, cut free by a thin gap."""
    m, u = _icon_canvas(size)
    d = ImageDraw.Draw(m)
    d.polygon([(2.6 * u, 1.4 * u), (4.0 * u, 1.7 * u), (4.2 * u, 22.0 * u), (2.8 * u, 22.3 * u)], fill=255)
    d.polygon([(5.0 * u, 1.7 * u), (11.0 * u, 1.0 * u), (11.9 * u, 7.0 * u), (12.1 * u, 14.0 * u),
               (11.7 * u, 21.2 * u), (5.2 * u, 22.3 * u)], fill=255)
    pad = Image.new("L", m.size, 0)
    _controller(ImageDraw.Draw(pad), u, 16.8 * u, 17.4 * u, 1.0)
    gap = pad.filter(ImageFilter.MaxFilter(2 * round(1.1 * u) + 1))
    m = ImageChops.lighter(ImageChops.subtract(m, gap), pad)
    return m.resize((size, size), Image.Resampling.BOX)


def icon_question(size):
    m, u = _icon_canvas(size)
    d = ImageDraw.Draw(m)
    w = 2.6 * u
    d.arc((7 * u, 3.5 * u, 17 * u, 13.5 * u), 180, 400, fill=255, width=round(w))
    d.line([(14.6 * u, 12.3 * u), (12 * u, 14.6 * u), (12 * u, 16.2 * u)], fill=255, width=round(w))
    d.ellipse((10.6 * u, 18.4 * u, 13.4 * u, 21.2 * u), fill=255)
    return m.resize((size, size), Image.Resampling.BOX)


def icon_video(size):
    """A video camera from the side: a rounded body and the lens hood opening to the right, with a gap
    between them, and the record dot cut out of the body."""
    m, u = _icon_canvas(size)
    d = ImageDraw.Draw(m)
    d.rounded_rectangle((1.6 * u, 6.0 * u, 15.6 * u, 18.0 * u), radius=2.6 * u, fill=255)
    d.polygon([(17.2 * u, 10.6 * u), (22.6 * u, 6.8 * u), (22.6 * u, 17.2 * u), (17.2 * u, 13.4 * u)], fill=255)
    d.ellipse((4.2 * u, 8.6 * u, 7.4 * u, 11.8 * u), fill=0)
    return m.resize((size, size), Image.Resampling.BOX)


def mask_png(mask):
    out = Image.new("RGBA", mask.size, (255, 255, 255, 0))
    out.putalpha(mask)
    return out


def wordmark_parts(px_size):
    """The wordmark in pieces the app colours itself: "Ghost" in white, and "VR" as two white masks,
    one solid and one fading out to the right, so two tints over each other make a gradient."""
    s = 4
    f = font("Bold", px_size * s)
    probe = ImageDraw.Draw(Image.new("L", (1, 1)))
    ghost_w = probe.textlength("Ghost ", font=f)
    asc, desc = f.getmetrics()
    h = asc + desc

    def mask(text, x):
        w = round(probe.textlength(text, font=f)) + 2 * s
        m = Image.new("L", (w, h), 0)
        ImageDraw.Draw(m).text((0, 0), text, font=f, fill=255)
        return m

    ghost = mask("Ghost", 0)
    vr = mask("VR", 0)
    ramp_img = Image.new("L", vr.size)
    for x in range(vr.width):
        v = round(255 * (1 - x / max(1, vr.width - 1)))
        for y in range(vr.height):
            ramp_img.putpixel((x, y), v)
    fade = ImageChops.multiply(vr, ramp_img)

    def png(m):
        m = m.resize((round(m.width / s), round(m.height / s)), Image.Resampling.BOX)
        out = Image.new("RGBA", m.size, (255, 255, 255, 0))
        out.putalpha(m)
        return out

    images = {"word-ghost": png(ghost), "word-vr": png(vr), "word-vr-fade": png(fade)}
    layout = {"ghost": list(images["word-ghost"].size), "vr": list(images["word-vr"].size), "vrLeft": round(ghost_w / s)}
    return {"images": images, "layout": layout}


def grid_floor(width=1920, height=460):
    """A VR room's floor: a perspective grid of white lines that fades toward the horizon. The app
    tints it with the focused game's colour (tint), so one bake serves every type."""
    s = 2
    w, h = width * s, height * s
    img = Image.new("L", (w, h), 0)
    d = ImageDraw.Draw(img)
    horizon = -h * 0.35          # vanishing point above the image, so the lines fan out
    cx = w / 2
    line = max(1, round(1.4 * s))
    for i in range(-26, 27):     # rays from the vanishing point
        x_bottom = cx + i * w / 15
        d.line([(cx + (x_bottom - cx) * (0 - horizon) / (h - horizon), 0), (x_bottom, h)], fill=255, width=line)
    z = 1.0
    while z < 40:                # rows closer together toward the horizon
        y = horizon + (h - horizon) / z
        if 0 <= y <= h:
            d.line([(0, y), (w, y)], fill=255, width=line)
        z *= 1.32
    img = img.resize((width, height), Image.Resampling.BOX)
    fade = Image.new("L", (1, height))
    for y in range(height):
        t = y / (height - 1)
        fade.putpixel((0, y), round(255 * (t ** 1.6)))
    alpha = ImageChops.multiply(img, fade.resize((width, height)))
    out = Image.new("RGBA", (width, height), (255, 255, 255, 0))
    out.putalpha(alpha)
    return out


def preview(path):
    """Every plate style as the home screen shows tiles, on the console's dark home colour."""
    styles = list(PLATES)
    sheet = Image.new("RGBA", (180 + 300 * len(styles), 470), (24, 24, 30, 255))
    d = ImageDraw.Draw(sheet)
    f = font("SemiBold", 26)
    for i, style in enumerate(styles):
        x = 90 + i * 300
        icon = mark(256, style, radius_k=0)
        icon.putalpha(ImageChops.multiply(icon.getchannel("A"), rounded_mask((256, 256), 30)))
        sheet.alpha_composite(icon, (x, 60))
        small = mark(96, style, radius_k=0)
        small.putalpha(ImageChops.multiply(small.getchannel("A"), rounded_mask((96, 96), 12)))
        sheet.alpha_composite(small, (x + 80, 330))
        label = f"{chr(65 + i)}  {style}"
        d.text((x + 128 - d.textlength(label, font=f) / 2, 14), label, font=f, fill=SOFT)
    sheet.convert("RGB").save(path)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--plate", default="spectrum", choices=list(PLATES))
    parser.add_argument("--preview", type=Path, help="write the plate styles side by side and stop")
    args = parser.parse_args()
    if args.preview:
        preview(args.preview)
        return
    style = args.plate
    assets, sce = APP / "assets", APP / "sce_sys"
    sce.mkdir(exist_ok=True)

    s = SPLASH_PLATE * SS
    body, cover = plate_layer(s, style)
    down(body, (SPLASH_PLATE,) * 2).save(assets / "splash-plate.png")
    ghost = down(shape_layer(s, ghost_mask(s)), (SPLASH_PLATE,) * 2)
    box = snap_box(ghost.getchannel("A"))
    ghost.crop(box).save(assets / "splash-ghost.png")
    corners = Image.new("RGBA", (SPLASH_PLATE,) * 2, BG + (255,))
    corners.putalpha(ImageChops.invert(down(cover, (SPLASH_PLATE,) * 2)))
    corners.save(assets / "splash-corners.png")
    mark(SMALL_MARK, style).save(assets / "mark-small.png")

    grid_floor().save(assets / "grid-floor.png")
    for name, fn in (("vr2", icon_vr2), ("ps5", icon_ps5), ("question", icon_question), ("video", icon_video)):
        mask_png(fn(36)).save(assets / "i" / f"{name}.png")
        mask_png(fn(60)).save(assets / "ib" / f"{name}.png")
    logotype("PS4", 48).save(assets / "logo-ps4.png")
    logotype("PS5", 48).save(assets / "logo-ps5.png")
    logotype("PS VR", 48).save(assets / "logo-psvr.png")
    logotype("PS VR2", 48).save(assets / "logo-psvr2.png")
    parts = wordmark_parts(30)
    for name, img in parts["images"].items():
        img.save(assets / f"{name}.png")
    ghost_layer = down(shape_layer(SMALL_MARK * SS, ghost_mask(SMALL_MARK * SS)), (SMALL_MARK, SMALL_MARK))
    ghost_layer.save(assets / "mark-ghost.png")

    (APP / "art.js").write_text(
        "// Generated by app/tools/gen_art.py - do not edit. Render px at the "
        f"{RENDER['width']}x{RENDER['height']} render.\n"
        f"export const SPLASH = {{plate: {{left: {SPLASH_LEFT}, top: {SPLASH_TOP}, size: {SPLASH_PLATE}}}, "
        f"ghost: {{left: {box[0]}, top: {box[1]}, width: {box[2] - box[0]}, height: {box[3] - box[1]}}}}};\n"
        f"export const SMALL_MARK = {SMALL_MARK};\n"
        f"export const WORD_PARTS = {json.dumps(parts['layout'])};\n"
        "export const BUTTON = 33;\n")

    icon0 = mark(512, style, radius_k=0)
    icon0.convert("RGB").save(sce / "icon0.png")
    W, H = 1920, 1080
    pic0 = Image.new("RGBA", (W, H), BG + (255,))
    for (x, y), name in (((1180, 380), "psvr"), ((1560, 640), "uevr"), ((1380, 220), "realvr"), ((1520, 860), "openvr")):
        pic0 = Image.alpha_composite(pic0, glow((W, H), (x, y), 420, dict(TYPES)[name], 0.16))
    pic0.alpha_composite(mark(420, style), (1380 - 210, 470 - 210))
    pic0.convert("RGB").save(sce / "pic0.png")
    pic1 = Image.new("RGBA", (W, H), BG + (255,))
    pic1.alpha_composite(Image.open(assets / "splash-plate.png"), (SPLASH_LEFT, SPLASH_TOP))
    pic1.convert("RGB").save(sce / "pic1.png")
    print("plate", style, "splash ghost box", box)


if __name__ == "__main__":
    main()
