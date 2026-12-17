#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Ghost VR's Home screen background (sce_sys/pic0): a tilted wall of the covers of the games players
say work, the same wall as theghostonline.dev/gvr, fading into the app's backdrop on the left where Home
puts its tiles, name and Play button.

  app/tools/gen_home_bg.py [--offline] [--count 36]

Picks the games the way the players' list does (most players first, one picture per game, portrait covers
only) from https://theghostonline.dev/gvr, finds their covers in the app's catalog as the app does
(app/ghost-vr/src/art.js), keeps them in tools/catalog/.cache/home-bg (gitignored), and writes
app/ghost-vr/sce_sys/pic0.dds through engine/out/mkdds from a 3840x2160 picture (BC7, as Home reads it;
Home takes a title's background in only when it is installed) and pic0.png at 1920x1080. With --offline only
the cache is used. Needs engine/out/mkdds: cc -O2 -Iengine/third_party -o engine/out/mkdds engine/mkdds.c -lm
"""
import argparse
import json
import math
import re
import subprocess
import sys
import urllib.request
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / "app" / "ghost-vr"
CACHE = ROOT / "tools" / "catalog" / ".cache" / "home-bg"
SITE = "https://theghostonline.dev/gvr/v1/"
STEAM = "https://shared.steamstatic.com/store_item_assets/steam/apps/"
PS_STORE = "https://image.api.playstation.com/vulcan/"
UA = {"User-Agent": "Mozilla/5.0"}

W, H = 3840, 2160
COVER_W, COVER_H, GAP, RADIUS = 430, 645, 44, 46
COLUMNS = 7
TILT = -8                          # degrees, as the site's wall
OPACITY = 0.66
# Covers left off a Home screen background: fan service and dating sims (they stay on the site's list).
SKIP = {"senrankagurapeachbeachsplash", "focusonyou", "togethervr", "deadoralivextreme3fortune",
        "deadoralivextreme3scarlet", "galgun2", "vrkanojo", "vrbenchmarkkanojo", "koikatsuparty", "dominatrixsimulator"}


def fetch(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=30) as r:
        return r.read()


def norm(name):
    return re.sub(r"[^a-z0-9]", "", (name or "").lower())


def catalog_index():
    """key -> catalog entry (every version), name -> key of a game with art (the entry itself first)."""
    data = json.loads((APP / "src" / "catalog" / "catalog.json").read_text())
    games, names = {}, {}
    for entry in data["games"]:
        for game in [entry] + entry.get("v", []):
            games[game["k"]] = game
            if game.get("a") and game["a"] != "-":
                names.setdefault(norm(game.get("n")), game["k"])
    return games, names


def portrait(game, games):
    """The game's portrait cover as [URL, ...] best first, or None (square or wide covers aren't used)."""
    for _ in range(3):   # '=<key>': a better picture of another version
        a = game.get("a") or ""
        if not a.startswith("="):
            break
        game = games.get(a[1:]) or {}
    a, ids = game.get("a") or "", game.get("i") or {}
    if game.get("t") in ("psvr", "ps5vr") and a.startswith("~") or game.get("t") == "ps5vr":
        cover = a.lstrip("~").split("|")[0]
        if cover and not cover.startswith("#"):
            url = cover if cover.startswith("http") else PS_STORE + cover
            return [f"{url}?w=1000&thumb=false"]
        return None
    if game.get("t") == "psvr" or not ids.get("steam") or a in ("-",) or a.startswith("!"):
        return None
    path = a or "library_600x900.jpg"
    return [STEAM + f"{ids['steam']}/{path.replace('library_600x900.jpg', 'library_600x900_2x.jpg')}",
            STEAM + f"{ids['steam']}/{path}"]


def picked(count, offline):
    """The covers of the games most players say work, one per game, the better known first among games as
    many players confirmed: [(name, image)]."""
    CACHE.mkdir(parents=True, exist_ok=True)
    listing = CACHE / "list.json"
    if offline:
        chosen = json.loads(listing.read_text())
    else:
        works = json.loads(fetch(SITE + "works.json"))["games"]
        names = {r["key"]: r["name"] for r in json.loads(fetch(SITE + "reports.json"))["reports"]}
        games, by_name = catalog_index()
        ranked, seen = [], set()
        for key, players in works.items():
            game = games.get(key) or games.get(by_name.get(norm(names.get(key, "")), ""))
            urls = portrait(game, games) if game and players else None
            name = (game or {}).get("n") or names.get(key, key)
            if urls and norm(name) not in SKIP:   # popularity: Steam's review count, the version with the picture's when it's borrowed
                donor = games.get(game["a"][1:], game) if (game.get("a") or "").startswith("=") else game
                ranked.append({"key": key, "name": name, "urls": urls, "rank": (-players, -max(game.get("p", 0), donor.get("p", 0)), key)})
        ranked.sort(key=lambda item: item.pop("rank"))
        ranked = [item for item in ranked if not (norm(item["name"]) in seen or seen.add(norm(item["name"])))]
        chosen = ranked[:count]
        listing.write_text(json.dumps(chosen, indent=1))
    out = []
    for item in chosen:
        path = CACHE / (re.sub(r"[^\w.-]", "_", item["key"]) + ".img")
        if not path.exists() and not offline:
            for url in item["urls"]:
                try:
                    path.write_bytes(fetch(url))
                    break
                except OSError as error:
                    print(f"{item['name']}: {url}: {error}", file=sys.stderr)
        if path.exists():
            out.append((item["name"], Image.open(path).convert("RGB")))
    return out


def rounded(img, radius):
    mask = Image.new("L", img.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, img.width - 1, img.height - 1), radius, fill=255)
    img = img.convert("RGBA")
    img.putalpha(mask)
    return img


def fit(img, w, h):
    scale = max(w / img.width, h / img.height)
    img = img.resize((math.ceil(img.width * scale), math.ceil(img.height * scale)), Image.LANCZOS)
    left, top = (img.width - w) // 2, (img.height - h) // 2
    return img.crop((left, top, left + w, top + h))


FOCUS = (2980, 1000)   # where the wall shows most: the best-liked games go nearest it


def wall(covers):
    """The columns, straight, then turned; the games most players say work nearest FOCUS. Returns the
    turned wall and where its top left goes on the background."""
    rows = math.ceil(len(covers) / COLUMNS)
    cw, ch = COLUMNS * (COVER_W + GAP) + GAP, rows * (COVER_H + GAP) + COVER_H // 3
    slots = [(GAP + col * (COVER_W + GAP), row * (COVER_H + GAP) + (0 if col % 2 else COVER_H // 3))
             for row in range(rows) for col in range(COLUMNS)]
    t = math.radians(-TILT)   # PIL turns counter-clockwise
    tw = math.ceil(cw * math.cos(t) + ch * math.sin(t))
    th = math.ceil(ch * math.cos(t) + cw * math.sin(t))
    left, top = 3040 - tw // 2, H // 2 - th // 2 - 120   # its middle right of centre, where Home leaves room

    def placed(slot):
        dx, dy = slot[0] + COVER_W / 2 - cw / 2, slot[1] + COVER_H / 2 - ch / 2
        x, y = dx * math.cos(t) + dy * math.sin(t), -dx * math.sin(t) + dy * math.cos(t)
        return math.hypot(left + tw / 2 + x - FOCUS[0], top + th / 2 + y - FOCUS[1])
    layer = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    shadows = Image.new("L", (cw, ch), 0)
    order = sorted(slots, key=placed)
    for (x, y), (_, img) in zip(order, covers):
        ImageDraw.Draw(shadows).rounded_rectangle((x + 10, y + 56, x + COVER_W - 10, y + COVER_H + 40), RADIUS, fill=150)
        layer.alpha_composite(rounded(fit(img, COVER_W, COVER_H), RADIUS), (x, y))
    shade = Image.new("RGBA", (cw, ch), (0, 0, 0, 255))
    shade.putalpha(shadows.filter(ImageFilter.GaussianBlur(38)))
    turned = Image.alpha_composite(shade, layer).rotate(-TILT, resample=Image.BICUBIC, expand=True)
    return turned, (left + (tw - turned.width) // 2, top + (th - turned.height) // 2)


def ramp(size, start, end, horizontal):
    """0 before start, 1 after end, eased."""
    w, h = size
    n = w if horizontal else h
    line = [min(1, max(0, (i - start) / (end - start))) for i in range(n)]
    line = bytes(round(255 * v * v * (3 - 2 * v)) for v in line)
    strip = Image.frombytes("L", (n, 1) if horizontal else (1, n), line)
    return strip.resize(size, Image.NEAREST)


def sheet(name):
    """One of the app's own background sheets (gen_art.py made them), at 4K."""
    return Image.open(APP / "assets" / f"{name}.png").convert("RGBA").resize((W, H), Image.BICUBIC)


def faded(img, mask):
    img.putalpha(ImageChops.multiply(img.getchannel("A"), mask))
    return img


def compose(covers):
    pic = Image.alpha_composite(sheet("bg-night"), sheet("bg-coat"))
    turned, at = wall(covers)
    layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    layer.paste(turned, at)   # an empty layer: taken as it is, alpha too
    fade = ImageChops.multiply(ramp((W, H), 1180, 2480, True), ramp((W, H), 2080, 1250, False))
    pic = Image.alpha_composite(pic, faded(layer, fade.point(lambda v: round(v * OPACITY))))
    # the lens's light lies over the covers too, thinner
    pic = Image.alpha_composite(pic, faded(sheet("bg-coat"), Image.new("L", (W, H), 95))).convert("RGB")
    # a little noise, so the dark gradients don't band once BC7 has them
    noise = Image.effect_noise((W, H), 2.2)
    return ImageChops.add(pic, Image.merge("RGB", (noise,) * 3), 1, -128)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--offline", action="store_true")
    ap.add_argument("--count", type=int, default=42)   # 7 columns of 6
    ap.add_argument("--out", default=str(APP / "sce_sys"))
    ap.add_argument("--cache", default=str(CACHE))
    a = ap.parse_args()
    globals()["CACHE"] = Path(a.cache)
    covers = picked(a.count, a.offline)
    if len(covers) < COLUMNS * 3:
        raise SystemExit(f"only {len(covers)} covers: not enough for the wall")
    out, full = Path(a.out), CACHE / "pic0-4k.png"
    pic = compose(covers)
    pic.save(full)   # what the DDS is made from; sce_sys keeps a 1080p PNG, as gen_art.py made it
    pic.resize((W // 2, H // 2), Image.LANCZOS).save(out / "pic0.png", optimize=True)
    mkdds = ROOT / "engine" / "out" / "mkdds"
    subprocess.run([str(mkdds), str(full), str(out / "pic0.dds")], check=True)
    print(f"pic0: {len(covers)} covers: {', '.join(name for name, _ in covers)}")


if __name__ == "__main__":
    main()
