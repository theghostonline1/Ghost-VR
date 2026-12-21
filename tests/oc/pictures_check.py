#!/usr/bin/env python3
"""What the stub runtime saw of pictures_client.cpp's pictures (run_pictures.sh): pictures_check.py MODE CLIENT.txt STUB.log"""
import re
import sys

mode, client, stub = sys.argv[1], open(sys.argv[2], errors="replace").read(), open(sys.argv[3], errors="replace").read()
BC = "ff0000 00ff00 0000ff 848284"          # 5:6:5 grey 16,32,16
SEEN = {"bc1-srgb": BC, "bc1": BC, "bc1-typeless": BC, "bc2": BC, "bc3-srgb": BC, "b5g6r5": BC,
        "rgba16f": "ff0000 00ff00 0000ff bcbcbc", "rgba16": "ff0000 00ff00 0000ff bcbcbc",  # linear light: half is 188
        "rgba8": "ff0000 00ff00 0000ff 7f7f7f", "rgba8-srgb": "ff0000 00ff00 0000ff 7f7f7f"}
bad = 0


def same(got, want):
    parts = lambda t: [int(p[i:i + 2], 16) for p in t.split() for i in (0, 2, 4)]
    try:
        g, w = parts(got), parts(want)
    except ValueError:
        return False
    return len(g) == len(w) and all(abs(a - b) <= 2 for a, b in zip(g, w))


def check(ok, what, detail):
    global bad
    print("CHECK %s %s: %s" % ("ok  " if ok else "FAIL", what, detail))
    bad += not ok


def n_ok(told, first, last):
    return last >= first and first < len(told)


quads = []  # one entry a swapchain, in the order they were first shown
for chain, seen in re.findall(r"quad \d+ of \d+, swapchain (\S+): quarters(.*?) \(", stub):
    if chain not in [c for c, _ in quads]:
        quads.append((chain, seen.strip()))
quads = [q for _, q in quads]
if mode == "skybox":
    # a skybox goes out upside down (SetSkyboxOverride's bounds), an overlay the right way up
    for what, want in (("the skybox's picture", "0000ff 848284 ff0000 00ff00"), ("the overlay's picture", BC)):
        got = quads.pop(0) if quads else "nothing"
        check(same(got, want), what, got)
elif mode == "formats":
    names = re.findall(r"^SHOWN (\S+)", client, re.M)
    check(len(names) == len(SEEN) == len(quads), "every format was shown", "%d asked for, %d seen" % (len(names), len(quads)))
    for name, got in zip(names, quads):
        check(same(got, SEEN[name]), name, got)
elif mode == "alpha":
    # the order the swapchains were first sent in, with each one's colour scale (hidden, half, plain made in that order)
    sent = []
    for chain, scale in re.findall(r"quad \d+ of \d+, swapchain (\S+): scale (.*)", stub):
        if chain not in [c for c, _ in sent]:
            sent.append((chain, scale.strip()))
    layers = re.findall(r"quad \d+ of (\d+), swapchain", stub)
    check(len(sent) == 4 and sent[0][1] == "0.50 0.25 0.50 0.50" and sent[1][1] == "none", "the half one scaled by its colour times "
          "its alpha, the plain one as is, the hidden one only after its alpha came back", "; ".join(s for _, s in sent) or "nothing")
    check(bool(layers) and layers[0] == "4", "the hidden one isn't sent while its alpha is 0", "first frames had %s layers" % (layers[0] if layers else "no"))
    placed = {}
    for chain, size in re.findall(r"quad \d+ of \d+, swapchain (\S+): size (.*)", stub):
        placed.setdefault(chain, size.strip())
    third = placed.get(sent[2][0]) if len(sent) > 2 else None
    check(third == "1.00 x 1.00, turn 0.00 0.71 0.00 0.71", "the turned one is sent turned a quarter, 1 m wide", third or "nothing")
    check(placed.get(sent[1][0]) == "1.00 x 1.00, turn 0.00 0.00 0.00 1.00" if len(sent) > 1 else False, "the plain one faces the player",
          placed.get(sent[1][0], "nothing") if len(sent) > 1 else "nothing")
elif mode == "eyes":
    for view, want in (("0", "bc0000"), ("1", "00bc00")):
        seen = re.findall(r"view %s .*centre pixel rgba (\w\w) (\w\w) (\w\w)" % view, stub)
        got = "".join(seen[-1]) if seen else "nothing"
        check(same(got, want), "eye %s" % view, got)
elif mode in ("window", "still"):
    told = [(int(ms), what) for ms, what in re.findall(r"at (\d+) ms: (\w+)", stub)]
    kinds = [what for _, what in told]
    first = kinds.index("window") if "window" in kinds else len(kinds)
    last = len(kinds) - 1 - kinds[::-1].index("window") if "window" in kinds else -1
    if mode == "still":
        check("window" not in kinds, "nothing is shown for a window that draws nothing", "%d frames" % kinds.count("window"))
    else:
        n, ms = last - first + 1, told[last][0] - told[first][0] if n_ok(told, first, last) else 0
        check(n >= 100, "the window is in the headset while the game is silent", "%d frames in %d ms" % (max(n, 0), ms))
        check(n > 0 and first and told[first][0] - told[first - 1][0] < 2500, "it comes within 2.5 s",
              "%d ms after the game's last frame" % (told[first][0] - told[first - 1][0] if n > 0 and first else -1))
        check(set(kinds[first:last + 1]) == {"window"} if n > 0 else False, "no frame of the game's in between", "")
        check(n > 0 and len(kinds) - 1 - last >= 115, "the game's own frames come back", "%d" % (len(kinds) - 1 - last))
        seen = [q.split()[0] for q in re.findall(r"window: quarters(.*?) \(", stub)]
        order = [c for i, c in enumerate(seen) if i == 0 or c != seen[i - 1]]
        check(order[-4:] == ["00ff00", "0000ff", "ffff00", "ff00ff"][-len(order[-4:]):] and len(order) >= 4, "the movie's colours, in order", " ".join(order) or "none")
        place = re.findall(r"window ([\d.]+) x ([\d.]+) m at (\S+) (\S+) (\S+), flags (\d+)", stub)
        ok = bool(place) and len(set(place)) == 1 and abs(float(place[0][0]) / float(place[0][1]) - 640 / 360) < .02 and place[0][5] == "0"
        check(ok, "one place, the window's own shape, not see-through", " ".join(place[0]) if place else "none")
elif mode.startswith("menu"):
    kinds = re.findall(r"at \d+ ms: (\w+)", stub)
    n = kinds.count("window")
    check(n >= 100, "the menu is in the headset before the game's first frame", "%d frames" % n)
    check(n > 0 and kinds[:n] == ["window"] * n, "and nothing else until then", " ".join(sorted(set(kinds[:n]))) or "no frame at all")
    check(kinds[n:].count("game") >= 140, "then the game's own frames, and only those", "%d of %d" % (kinds[n:].count("game"), len(kinds) - n))
    seen = re.findall(r"window: quarters(.*?) \(", stub)
    check(bool(seen) and all(same(q, SEEN["rgba8"]) for q in seen), "the menu's colours", seen[-1].strip() if seen else "none")
    place = re.findall(r"window ([\d.]+) x ([\d.]+) m at (\S+) (\S+) (\S+), flags (\d+)", stub)
    near = lambda got, want: all(abs(float(a) - b) <= .011 for a, b in zip(got, want))
    check(len(set(place)) == 1 and near(place[0], (2.8, 1.575, 0, 0, -2.2, 0)), "in front of the player, in one place", " ".join(place[0]) if place else "none")
    dots = sorted(set(re.findall(r"dot ([\d.]+) m at (\S+) (\S+) (\S+), flags (\d+)", stub)))
    check(bool(dots) and all(near(d[1:], (.56, .315, -2.19, 6)) for d in dots), "the pointer's dot is where the hand points", " / ".join(" ".join(d) for d in dots) or "none")
    check("refused, already attached" not in stub, "no action set was refused", "")
sys.exit(1 if bad else 0)
