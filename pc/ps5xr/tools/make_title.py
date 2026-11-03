#!/usr/bin/env python3
"""Write a title's sce_sys: param.json (a PS VR2 game title) and icon0.png.

  make_title.py <sce_sys dir> <TITLE_ID> "<name>" [label]

param.json carries the VR identity PS5VR proved on FW 13.60: game category,
attribute 0x62000000, attribute3 0x4080c40 (0x400 PS VR2 app, 0x800 VR-only,
0x80040 120 Hz, 0x4000000 hand tracking).
"""
import json, struct, sys, zlib, os

def png(path, w, h, pixel):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for x in range(w):
            raw.extend(pixel(x, y))
    def chunk(t, d):
        c = struct.pack('>I', len(d)) + t + d
        return c + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    data = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
    data += chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + chunk(b'IEND', b'')
    open(path, 'wb').write(data)

# 5x7 pixel font for the label
FONT = {
 'A':"01110100011000111111100011000110001",'B':"11110100011000111110100011000111110",'C':"01110100011000010000100001000101110",
 'D':"11110100011000110001100011000111110",'E':"11111100001000011110100001000011111",'F':"11111100001000011110100001000010000",
 'G':"01110100011000010111100011000101111",'H':"10001100011000111111100011000110001",'I':"01110001000010000100001000010001110",
 'K':"10001100101010011000101001001010001",'L':"10000100001000010000100001000011111",'M':"10001110111010110101100011000110001",
 'N':"10001110011010110011100011000110001",'O':"01110100011000110001100011000101110",'P':"11110100011000111110100001000010000",
 'R':"11110100011000111110101001001010001",'S':"01111100001000001110000010000111110",'T':"11111001000010000100001000010000100",
 'U':"10001100011000110001100011000101110",'V':"10001100011000110001100010101000100",'X':"10001100010101000100010101000110001",
 'Y':"10001100010101000100001000010000100",'2':"01110100010000100110010001000011111",'5':"11111100001111000001000011000101110",
 '0':"01110100011001110101110011000101110",' ':"0"*35,'-':"00000000000000011111000000000000000",
}

def main():
    out, tid, name = sys.argv[1], sys.argv[2], sys.argv[3]
    label = (sys.argv[4] if len(sys.argv) > 4 else name).upper()
    os.makedirs(out, exist_ok=True)
    param = {
        "ageLevel": {"default": 0}, "applicationCategoryType": 0, "applicationDrmType": "free",
        "attribute": 0x62000000, "attribute2": 0, "attribute3": 0x4080c40,
        "conceptId": tid[4:], "contentBadgeType": 1,
        "contentId": "UP9000-%s_00-%s" % (tid, (name.upper().replace(' ', '') + "0" * 16)[:16]),
        "contentVersion": "01.000.000", "downloadDataSize": 256,
        "gameIntent": {"permittedIntents": [{"intentType": "launchActivity"}]},
        "localizedParameters": {"defaultLanguage": "en-US", "en-US": {"titleName": name}},
        "masterVersion": "01.00",
        "pubtools": {"creationDate": "2026-10-09 00:00:00", "loudnessSnd0": "-28.00", "toolVersion": "2.00"},
        "requiredSystemSoftwareVersion": "0x0000000000000000", "sdkVersion": "0x0000000000000000",
        "titleId": tid, "versionFileUri": "",
    }
    json.dump(param, open(os.path.join(out, "param.json"), "w"), indent=2)
    W = 512
    lines = [l for l in label.split('|')]
    scale = 9
    def pixel(x, y):
        # deep violet to PS blue gradient, label in white, "PCVR" badge feel
        t = y / W
        r, g, b = int(20 + 10 * t), int(30 + 60 * t), int(90 + 120 * t)
        for li, text in enumerate(lines):
            tw = len(text) * 6 * scale
            ox = (W - tw) // 2
            oy = W // 2 - (len(lines) * 9 * scale) // 2 + li * 9 * scale
            if oy <= y < oy + 7 * scale and ox <= x < ox + tw:
                ci = (x - ox) // (6 * scale)
                cx = ((x - ox) % (6 * scale)) // scale
                cy = (y - oy) // scale
                ch = FONT.get(text[ci], FONT[' '])
                if cx < 5 and ch[cy * 5 + cx] == '1':
                    return (255, 255, 255)
        return (r, g, b)
    png(os.path.join(out, "icon0.png"), W, W, pixel)

main()
