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
elif mode == "asks":
    # OpenComposite's own log (run_pictures.sh gives each mode its LOCALAPPDATA, beside the stub's log)
    import os
    log = os.path.join(os.path.dirname(sys.argv[3]), "OpenComposite", "logs", "opencomposite.log")
    oc = open(log, errors="replace").read() if os.path.exists(log) else ""
    for eye, want in (("left", "0.000 to 0.500 across"), ("right", "0.500 to 1.000 across")):
        got = re.findall(r"The %s eye gets ([^(]*)\(" % eye, oc)
        check(len(got) == 1 and want in got[0], "the %s eye's half of the texture is in the log" % eye, got[0] if got else "none")
    eyes = re.findall(r"The (left|right) eye sees ([\d.]+) degrees left, ([\d.]+) right.*?the middle is ([\d.]+) degrees (\w+)", oc)
    want = [("left", "61.5", "43.4", "24.1", "left"), ("right", "43.4", "61.5", "24.1", "right")]
    check(eyes == want, "each eye's edges and how far its middle is from straight ahead", "; ".join(" ".join(e) for e in eyes) or "none")
    asked = re.findall(r"The game asked, in (\d+) pictures: (.*)", oc)
    first = asked[0][1] if asked else ""
    check(asked and asked[0][0] == "300" and all(s in first for s in (
        "render size 1,", "projection matrix 600, projection edges 1, eye to head 600", "WaitGetPoses 300, last poses 0,",
        "predicted 300 (20.0 ms ahead)", "a controller's places 300", "tracking space standing")),
        "what the game asked, after 300 pictures", first or "none")
    check(len(asked) == 1, "and only once while that stays the same", "%d lines" % len(asked))
    check(oc.count("The game asks for a controller's tip") == 1, "the named place it asks for, once", "")
    head = re.findall(r"The head is (.*)", oc)
    check(head == ["0.10 m right, 1.60 m up and 0.30 m back from the middle of the standing space, turned 30 degrees left"],
          "where the head is in the game's space, once (GVR_STUB_HEAD)", "; ".join(head) or "none")
    # what the game reads from its hands (Borderlands 2 VR 699): a Touch controller's grip turned 20.6 degrees down, from a
    # head turned 30 degrees left; which hand it is, by the profile's own device order
    push = re.findall(r"The game reads device (\d+)'s stick pushed: (.*)", oc)
    check(push == [("2", "-0.76 right, 0.00 up (its button not pressed)")], "a held stick is told once", "; ".join(" ".join(p) for p in push) or "none")
    pull = re.findall(r"Trigger pulled: the hand the game gets for device (\d+) points (\S+) right (\S+) up", oc)
    check(pull == [("2", "+30", "-21")], "a pulled trigger tells the game's own hand, not again within two seconds", "; ".join(" ".join(p) for p in pull) or "none")
    how = re.findall(r"Trigger pulled: .*ahead of it, rolled (\S+) right \(([^)]*)\)", oc)
    check(len(how) == 1 and abs(float(how[0][0])) < 1 and how[0][1] == "read with GetControllerState",
          "with the hand's roll and how the game read the trigger", "; ".join(" ".join(h) for h in how) or "none")
    # the place it asks for by the name the right hand reports for itself, as SteamVR's Unity plugin does (Gorilla Tag 703
    # got 'Unknown component tip - returning a fake identity component' for it): SteamVR's tip on a Quest 2 controller
    place = re.findall(r"The game asks render model '([^']*)' for its (\w+): ([^,]*), gets (.*)", oc)
    check(place[-1:] == [("oculus_quest2_controller_right", "tip", "the right hand", "its place (-1.7 right -2.5 up +2.5 back cm, turned -37 up)")],
          "the controller's tip by its own render model name is the right hand's once the hands are there", "; ".join(" | ".join(p) for p in place) or "none")
    check(len(place) <= 2 and all(p[2] == "no hand of ours" for p in place[:-1]),
          "told once before the hands came and once after", "; ".join(p[2] for p in place))
    known = sorted(re.findall(r"The game asks device (\d+) for property (\d+): (.*)", oc))
    check(known == [(d, p, v) for d, side in (("1", "Left"), ("2", "Right")) for p, v in (("1001", "Oculus Quest (%s Controller)" % side), ("3002", "2"))],
          "what the game was told the controllers are, once",
          "; ".join(" ".join(k) for k in known) or "none")
elif mode == "placed":
    import os
    log = os.path.join(os.path.dirname(sys.argv[3]), "OpenComposite", "logs", "opencomposite.log")
    oc = open(log, errors="replace").read() if os.path.exists(log) else ""
    at = {}
    for chain, where in re.findall(r"quad \d+ of \d+, swapchain (\S+): in the (.*)", stub):
        at.setdefault(chain, where.strip())
    places = sorted(at.values())
    belongs = re.search(r"CLIENT the hand one belongs at (.*)", client)
    for what, want in (("the head one moves with the head, 2.5 m ahead and 0.3 m down", "view space at 0.00 -0.30 -2.50"),
                       ("the seated one is in the seated universe the game named", "local space at 0.00 0.00 -1.50"),
                       ("the hand one is 0.1 m ahead of the hand's pose, as the game reads it",
                        "stage space at " + (belongs.group(1).strip() if belongs else "(the hand has no pose)"))):
        check(want in places, what, "; ".join(places) or "nothing")
    check(not any("-1.01" in p for p in places), "none stands at the default, 1.01 m in front of the space's middle", "; ".join(places))
    hand = re.search(r"CLIENT right hand is device (\d+)", client)
    for what, want in (("the head one's place is in the log", "Overlay 'head': placed on the head: 2.50 m ahead, 0.00 right, -0.30 up "
                        "(2.52 m from it), moving with it"),
                       ("the seated one's, with the game's universe and how far it is from the head",
                        "Overlay 'seated': placed in the seated space at 0.00 0.00 -1.50, the game's views are in the standing space, "
                        "2.19 m from the head"),
                       ("the hand one's", "Overlay 'hand': placed on device %s: 0.10 m ahead, 0.00 right, 0.00 up (0.10 m from it), "
                        "moving with it" % (hand.group(1) if hand else "?"))):
        check(want in oc, what, (re.findall(r"Overlay '%s': placed .*" % want.split("'")[1], oc) or ["nothing"])[0])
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
