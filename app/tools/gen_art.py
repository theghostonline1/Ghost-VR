#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Bake Ghost VR's brand art: the logo (logo.py), the backgrounds (night.py), the wordmark and the status icons.

Everything is drawn once at the render-pixel size the app shows it (the soft backgrounds at half of it). Outputs:

  ghost-vr/assets/*.png         backgrounds, splash pieces, top bar mark, wordmark, lettering, icons
  ghost-vr/art.js               placement and sizes (render px), generated
  ghost-vr/sce_sys/icon0.png    the app icon (512)
  ghost-vr/sce_sys/pic1.png     the splash screen's first frame (1920x1080), and pic1.dds from it (3840x2160 BC7)

The PS5 Home screen's background (pic0) is gen_home_bg.py's. Needs Pillow and numpy, the Unbounded typeface (OFL,
fonts/Unbounded.ttf beside this file: only the wordmark is drawn with it) and engine/out/mkdds:
  cc -O2 -Iengine/third_party -o engine/out/mkdds engine/mkdds.c -lm
"""
import json
import math
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

import logo
import night

HERE = Path(__file__).resolve().parent
APP = HERE.parent / "ghost-vr"
ROOT = APP.parents[1]

RENDER = json.loads((APP / "app.json").read_text())["render"]
SPLASH = 624                    # the splash screen's logo tile
SPLASH_LEFT = (RENDER["width"] - SPLASH) // 2
SPLASH_TOP = 136
HALO = 1248                     # the light behind it, drawn at a third and scaled up
MARK = 72                       # the top bar's mark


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


def display(px_size, weight):
    f = ImageFont.truetype(str(HERE / "fonts" / "Unbounded.ttf"), px_size)
    f.set_variation_by_axes([weight])
    return f


def wordmark(cap, s=6):
    """GHOST in a light weight and VR in a heavy one, `cap` render px tall: white masks, cropped to their ink, with
    where VR starts. A second VR mask fades out to the right, so two tints over each other make a gradient."""
    _, high, _, low = display(1000, 800).getbbox("H", anchor="ls")
    size = round(cap * s * 1000 / (low - high))
    light, heavy = display(size, 400), display(size, 800)
    track = 0.045 * size
    probe = ImageDraw.Draw(Image.new("L", (1, 1)))

    def word(text, f):
        w = sum(probe.textlength(ch, font=f) + track for ch in text)
        m = Image.new("L", (math.ceil(w) + 4 * s, size * 2), 0)
        d, x = ImageDraw.Draw(m), 2 * s
        for ch in text:
            d.text((x, size * 1.4), ch, font=f, fill=255, anchor="ls")
            x += probe.textlength(ch, font=f) + track
        return m
    ghost, vr = (word(t, f) for t, f in (("GHOST", light), ("VR", heavy)))
    # the round letters reach past the H above and below: both words are cut where the tallest ink ends, with a pixel to spare
    inks = [m.getbbox() for m in (ghost, vr)]
    top, bottom = min(b[1] for b in inks) - s, max(b[3] for b in inks) + s
    out = {}
    for name, m in (("ghost", ghost), ("vr", vr)):
        l, _, r, _ = m.getbbox()
        m = m.crop((l - s, top, r + s, bottom))
        out[name] = m.resize((math.ceil(m.width / s), math.ceil(m.height / s)), Image.Resampling.BOX)
    a = np.asarray(out["vr"], np.float32)
    out["fade"] = Image.fromarray((a * np.linspace(1, 0, a.shape[1])[None, :] + 0.5).astype(np.uint8))
    return out, out["ghost"].width + round(cap * 0.62)


def splash_word(cap):
    """The splash screen's wordmark in one picture: GHOST in pearl, VR in the coating's colours."""
    parts, left = wordmark(cap)
    w, h = left + parts["vr"].width, parts["ghost"].height
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    white = Image.new("RGBA", parts["ghost"].size, (243, 246, 253, 255))
    white.putalpha(parts["ghost"])
    img.paste(white, (0, 0))
    vw = parts["vr"].width
    x = np.linspace(0.02, 0.60, vw, dtype=np.float32)
    col = logo.coat(x) * 0.80 + 0.20
    rgb = np.repeat((col * 255).astype(np.uint8)[None], h, 0)
    vr = Image.fromarray(np.dstack([rgb, np.asarray(parts["vr"])]), "RGBA")
    img.paste(vr, (left, 0))
    return img


def main():
    assets, sce = APP / "assets", APP / "sce_sys"

    grounds = night.build()
    for name, img in grounds.items():
        img.save(assets / f"{name}.png", optimize=True)

    n = SPLASH * 3
    layers = {"splash-ring": logo.ring(n), "splash-visor": logo.visor(n), "splash-flare": logo.flare(n)}
    ring, visor = layers["splash-ring"], layers["splash-visor"]
    ring.over((0.0, 0.004, 0.02), logo.shadow(visor.a, n, 0.018, 0.022, 0.80) * np.clip(ring.a, 0, 1))
    for name, layer in layers.items():
        layer.image(SPLASH).save(assets / f"{name}.png", optimize=True)
    del layers, ring, visor
    logo.halo(HALO // 3 + 1).save(assets / "splash-halo.png", optimize=True)
    word = splash_word(52)
    word.save(assets / "splash-word.png", optimize=True)

    for name, img in logo.mark(MARK).items():
        img.save(assets / f"{name}.png", optimize=True)
    parts, left = wordmark(19)
    for name, m in (("word-ghost", parts["ghost"]), ("word-vr", parts["vr"]), ("word-vr-fade", parts["fade"])):
        mask_png(m).save(assets / f"{name}.png", optimize=True)

    for name, fn in (("vr2", icon_vr2), ("ps5", icon_ps5), ("question", icon_question), ("video", icon_video)):
        mask_png(fn(36)).save(assets / "i" / f"{name}.png")
        mask_png(fn(60)).save(assets / "ib" / f"{name}.png")
    logotype("PS4", 48).save(assets / "logo-ps4.png")
    logotype("PS5", 48).save(assets / "logo-ps5.png")
    logotype("PS VR", 48).save(assets / "logo-psvr.png")
    logotype("PS VR2", 48).save(assets / "logo-psvr2.png")

    size = lambda img: [img.width, img.height]
    (APP / "art.js").write_text(
        "// Generated by app/tools/gen_art.py - do not edit. Render px at the "
        f"{RENDER['width']}x{RENDER['height']} render.\n"
        f"export const SPLASH = {json.dumps({'left': SPLASH_LEFT, 'top': SPLASH_TOP, 'size': SPLASH, 'halo': HALO, 'word': size(word)})};\n"
        f"export const MARK = {MARK};\n"
        f"export const WORD_PARTS = {json.dumps({'ghost': size(parts['ghost']), 'vr': size(parts['vr']), 'vrLeft': left})};\n"
        "export const BUTTON = 33;\n")

    logo.icon(512, ss=4).convert("RGB").save(sce / "icon0.png", optimize=True)
    # The console shows pic1 while the app loads; the app's first frame is the same picture.
    first = night.compose(grounds)
    first.save(sce / "pic1.png", optimize=True)
    big = Path("/tmp") / "ghostvr-pic1-4k.png"
    first.resize((3840, 2160), Image.Resampling.BICUBIC).save(big)
    subprocess.run([str(ROOT / "engine" / "out" / "mkdds"), str(big), str(sce / "pic1.dds")], check=True)
    big.unlink()


if __name__ == "__main__":
    main()
