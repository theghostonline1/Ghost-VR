#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Writes core/vrmenu_font.h: the headset menu's letters (core/vrmenu.h) as 4-bit coverage, from the app's own Inter
(SIL Open Font License 1.1, app/ghost-vr/assets). Needs Pillow. Run it again only when a face, a size or a sign changes."""
import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / 'app/ghost-vr/assets'
FACES = [('text', 'Inter-SemiBold.ttf', 27), ('small', 'Inter-Medium.ttf', 21)]
CHARS = [chr(c) for c in range(32, 127)] + ['\u00b0']  # then the signs, in vrmenu.h's VRM_SIGN_* order
SIGNS = ['cross', 'circle', 'left', 'right']


def sign(kind, size):
    """A controller's sign, drawn 8 times too big and scaled down."""
    k, s = 8, size
    im = Image.new('L', (s * k, s * k), 0)
    d = ImageDraw.Draw(im)
    a, b, w = s * k * 0.20, s * k * 0.80, int(s * k * 0.11)
    if kind == 'cross':
        d.line((a, a, b, b), fill=255, width=w)
        d.line((a, b, b, a), fill=255, width=w)
    elif kind == 'circle':
        d.ellipse((a * 0.8, a * 0.8, s * k - a * 0.8, s * k - a * 0.8), outline=255, width=w)
    else:
        x0, x1 = (b * 0.85, a * 1.5) if kind == 'left' else (a * 1.5, b * 0.85)
        d.line((x0, a, x1, s * k / 2, x0, b), fill=255, width=w, joint='curve')
    return im.resize((s, s), Image.LANCZOS)


def face(name, file, size):
    font = ImageFont.truetype(str(ASSETS / file), size)
    up, down = font.getmetrics()
    glyphs, data = [], []
    for ch in CHARS + SIGNS:
        if ch in SIGNS:
            im, left, top, adv = sign(ch, size - 4), 1, up - size + 5, size - 2
        else:
            adv = font.getlength(ch)
            x0, y0, x1, y1 = font.getbbox(ch)
            im = Image.new('L', (max(1, math.ceil(x1 - x0) + 2), max(1, y1 - y0)), 0)
            if ch != ' ':
                ImageDraw.Draw(im).text((1 - x0, -y0), ch, font=font, fill=255)
            left, top = x0 - 1, y0
        w, h = im.size
        box = im.getbbox() or (0, 0, 0, 0)  # nothing around it kept
        im = im.crop(box)
        at = len(data)
        pix = [min(15, (v + 8) // 17) for v in im.tobytes()] if box[2] else []
        pix += [0] * (len(pix) & 1)
        data += [pix[i] | pix[i + 1] << 4 for i in range(0, len(pix), 2)]
        glyphs.append((at, im.size[0] if box[2] else 0, im.size[1] if box[2] else 0, left + box[0], top + box[1], round(adv * 16)))
        assert 0 <= top + box[1] < 64 and -8 <= left + box[0] < 64, ch
    rows = '\n'.join('    ' + ''.join(f'{v},' for v in data[i:i + 32]) for i in range(0, len(data), 32))
    table = '\n'.join('    ' + ' '.join('{%d, %d, %d, %d, %d, %d},' % g for g in glyphs[i:i + 5]) for i in range(0, len(glyphs), 5))
    return (f'static const uint8_t vrm_{name}_data[] = {{\n{rows}\n}};\nstatic const vrm_glyph vrm_{name}_glyphs[] = {{\n{table}\n}};\n'
            f'static const vrm_face vrm_{name}{'_face' if name == 'text' else ''} = {{vrm_{name}_glyphs, vrm_{name}_data, {up}, {up + down}}};\n')


out = f'''/* SPDX-License-Identifier: OFL-1.1
 * Made by tools/menu_font.py: the headset menu's letters (core/vrmenu.h), from Inter, Copyright 2016 The Inter Project
 * Authors (https://github.com/rsms/inter), SIL Open Font License 1.1. Characters 32 to 126, the degree sign, then the
 * signs cross, circle, left, right. 4 bits of coverage a pixel, the low half first. */
#pragma once
#include <stdint.h>
typedef struct {{ uint16_t at; uint8_t w, h; int8_t x, y; uint16_t adv; }} vrm_glyph; /* adv in sixteenths */
typedef struct {{ const vrm_glyph *g; const uint8_t *px; int up, line; }} vrm_face;
enum {{ VRM_GLYPHS = {len(CHARS) + len(SIGNS)} }};
''' + '\n'.join(face(*f) for f in FACES)
(ROOT / 'core/vrmenu_font.h').write_text(out)
print(f'core/vrmenu_font.h: {len(out)} bytes')
