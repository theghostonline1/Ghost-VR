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
elif mode == "eyes":
    for view, want in (("0", "bc0000"), ("1", "00bc00")):
        seen = re.findall(r"view %s .*centre pixel rgba (\w\w) (\w\w) (\w\w)" % view, stub)
        got = "".join(seen[-1]) if seen else "nothing"
        check(same(got, want), "eye %s" % view, got)
sys.exit(1 if bad else 0)
