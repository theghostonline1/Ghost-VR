#!/usr/bin/env python3
# Checks the frames the Quest 3 stand-in showed (GV_Q3_DUMP_DIR, both eyes side
# by side in one PPM) against server_mac's test pattern, which tints the left
# eye red and the right eye blue. Each eye, across its width, must carry its own tint: a
# wrong source rect for view 1 shows red (left half again) or both tints
# (the whole side-by-side picture squeezed into one eye), and both eyes must
# show about as much detail (an eye reading past the picture repeats its edge).
# --patches: the frames come from tests/xr_pattern (through PS5XR and the remote
# backend), which also draws five colour patches across the top of each eye:
# black, white, red, green, blue. Each must show within 12 levels per channel
# over a good part of its area: a wrong range shows black as grey and white as
# light grey, a wrong matrix shifts the primaries.
# --allow-lobby N (with --patches): up to N frames with no patch at all in either
# eye count as the client's lobby (a server restart passes through it), not as
# wrong; every other frame must pass, and at least two must.
#   check_shown_eyes.py [--patches] [--allow-lobby N] FRAME.ppm [...]
import sys

PATCHES = {"black": (0, 0, 0), "white": (255, 255, 255), "red": (255, 0, 0), "green": (0, 255, 0), "blue": (0, 0, 255)}


def patch_counts(w, h, px, x0, x1, tol=12):
    # pixels within tol of each patch colour in the top half of one eye (every 2nd pixel)
    counts = dict.fromkeys(PATCHES, 0)
    near = {k: [0] * 3 for k in PATCHES}
    for y in range(0, h // 2, 2):
        row = y * w * 3
        for x in range(x0, x1, 2):
            o = row + x * 3
            r, g, b = px[o], px[o + 1], px[o + 2]
            for k, (pr, pg, pb) in PATCHES.items():
                if abs(r - pr) <= tol and abs(g - pg) <= tol and abs(b - pb) <= tol:
                    counts[k] += 1
                    break
    return counts


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    # P6 <w> <h> <max>\n<rgb...>
    parts = []
    i = 0
    while len(parts) < 4:
        while data[i:i + 1].isspace():
            i += 1
        j = i
        while not data[j:j + 1].isspace():
            j += 1
        parts.append(data[i:j])
        i = j
    i += 1
    assert parts[0] == b"P6", path
    return int(parts[1]), int(parts[2]), data[i:]


def tint(w, h, px, x0, x1):
    # mean R - B over the middle third of the rows, sampled every 7th pixel
    r = b = n = 0
    for y in range(h // 3, 2 * h // 3, 7):
        row = y * w * 3
        for x in range(x0, x1, 7):
            o = row + x * 3
            r += px[o]
            b += px[o + 2]
            n += 1
    return (r - b) / n


def detail(w, h, px, x0, x1):
    # mean |change| of green from one pixel to the next along rows: a picture
    # stretched from its edge column has none across
    d = n = 0
    for y in range(h // 3, 2 * h // 3, 11):
        row = y * w * 3
        for x in range(x0, x1 - 1, 3):
            o = row + x * 3 + 1
            d += abs(px[o] - px[o + 3])
            n += 1
    return d / n


args = sys.argv[1:]
patches = "--patches" in args
args = [a for a in args if a != "--patches"]
lobby_allowed = 0
if "--allow-lobby" in args:
    i = args.index("--allow-lobby")
    lobby_allowed = int(args[i + 1])
    del args[i : i + 2]
ok = True
lobby = passed = 0
for path in args:
    w, h, px = read_ppm(path)
    eye = w // 2
    # three bands across each eye: a squeezed or shifted picture puts the other
    # eye's tint (or the edge of the picture) in one of them
    bands = [(0.15, 0.30), (0.42, 0.58), (0.70, 0.85)]
    left = [tint(w, h, px, int(eye * a), int(eye * b)) for a, b in bands]
    right = [tint(w, h, px, eye + int(eye * a), eye + int(eye * b)) for a, b in bands]
    dl = detail(w, h, px, eye // 8, 7 * eye // 8)
    dr = detail(w, h, px, eye + eye // 8, eye + 7 * eye // 8)
    good = min(left) > 10 and max(right) < -10 and min(dl, dr) > 0.5 * max(dl, dr)
    if patches and lobby < lobby_allowed and not good:
        cl, cr = patch_counts(w, h, px, 0, eye), patch_counts(w, h, px, eye, w)
        if all(cl[k] < 200 and cr[k] < 200 for k in ("black", "red", "green", "blue")):
            lobby += 1
            print(f"{path.split('/')[-1]}: no pattern in either eye: the lobby ({lobby} of {lobby_allowed} allowed)")
            continue
    ok = ok and good
    fmt = lambda v: " ".join(f"{x:+.0f}" for x in v)
    print(f"{path.split('/')[-1]}: left eye R-B {fmt(left)}, right eye R-B {fmt(right)}, detail {dl:.1f} / {dr:.1f}: {'ok' if good else 'WRONG'}")
    if patches:
        for name, (a, b) in (("left", (0, eye)), ("right", (eye, w))):
            c = patch_counts(w, h, px, a, b)
            # a 160 px patch shows about 200 px across here; sampled every 2nd pixel: ~10000
            pok = all(v >= 2000 for v in c.values())
            ok = ok and pok
            print(f"  {name} eye patches (pixels within 12 levels): " + ", ".join(f"{k} {v}" for k, v in c.items()) + f": {'ok' if pok else 'WRONG'}")
            good = good and pok
    passed += good
sys.exit(0 if ok and args and passed >= 2 else 1)
