#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Checks the app catalog (tools/catalog/build_catalog.py output): python3 tests/app/test_catalog.py"""
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TYPES = {"psvr", "ps5vr", "openvr", "openxr", "uevr", "refw", "realvr", "mod", "quest", "other"}
STATUS = {"works", "fails", "untested", "parked"}


def main():
    path = ROOT / "app/ghost-vr/src/catalog/catalog.json"
    heads = json.loads(path.read_text())["games"]
    games = heads + [v for g in heads for v in g.get("v", [])]
    errors = []
    for head in heads:
        names = {"psvr": "ps4", "ps5vr": "ps5", "quest": "quest"}
        kinds = [names.get(g["t"], "pc") for g in [head] + head.get("v", [])]
        if len(kinds) != len(set(kinds)):
            errors.append(f"{head['k']}: two versions for one platform")
        if any("v" in v for v in head.get("v", [])):
            errors.append(f"{head['k']}: a version with versions")
    by_key = {g["k"]: g for g in games}
    for game in games:
        seen, ref = set(), game
        while str(ref.get("a", "")).startswith("="):
            if ref["k"] in seen or ref["a"][1:] not in by_key:
                errors.append(f"{game['k']}: borrowed art goes nowhere")
                break
            seen.add(ref["k"])
            ref = by_key[ref["a"][1:]]
    keys = set()
    for game in games:
        where = game.get("k", "?")
        if not game.get("k") or not game.get("n") or game.get("t") not in TYPES:
            errors.append(f"{where}: missing key, name or type")
        if game.get("s", "untested") not in STATUS:
            errors.append(f"{where}: bad status {game.get('s')}")
        if game["k"] in keys:
            errors.append(f"{where}: duplicate key")
        keys.add(game["k"])
        if any(len(mod) != 3 or not mod[0] for mod in game.get("x", [])):
            errors.append(f"{where}: a mod needs a name, author and page")
        if game.get("s") == "parked" and not game.get("w"):
            errors.append(f"{where}: parked without a reason")
        unknown = set(game) - set("kntmswcfqpyiavxl") - {"drm"}   # l: Steam's launch entry (build_catalog --launch)
        if "l" in game and not (isinstance(game["l"], list) and len(game["l"]) == 2 and game["l"][0]):
            errors.append(f"{where}: a launch entry is [program, arguments]")
        if unknown:
            errors.append(f"{where}: unknown fields {unknown}")
        if game["t"] == "psvr" and game.get("i", {}).get("ps4") and not all(
                i.startswith("CUSA") for i in game["i"]["ps4"]):
            errors.append(f"{where}: PS4 ids must be CUSA")
        if game["t"] == "ps5vr":
            ids = game.get("i", {}).get("ps5") or []
            if not all(i.startswith("PPSA") and len(i) == 9 for i in ids):
                errors.append(f"{where}: PS5 ids must be PPSA")
            if ids and game["k"] != f"ps5:{ids[0]}":
                errors.append(f"{where}: key must be the first PS5 id")
            if game.get("a") and not game["a"].startswith("=") and game["a"].count("|") != 1:
                errors.append(f"{where}: PS5 art must be cover|hero")
    by_key = {g["k"]: g for g in games}
    if "eac" not in by_key["steam:438100"].get("f", []):
        errors.append("VRChat must carry eac")
    for key in ("steam:1222730", "steam:555160", "steam:1922010"):
        if "eac" not in by_key[key].get("f", []):
            errors.append(f"{key}: the PC version must carry eac")
    for key in ("ps4:CUSA15080", "ps5:PPSA08255", "ps5:PPSA19611"):
        if "eac" in by_key[key].get("f", []):
            errors.append(f"{key}: a console version must not carry eac")
    text = path.read_text()
    if "demand" in text:
        errors.append("the private demand column leaked into the catalog")
    if len(heads) < 10000:
        errors.append(f"only {len(heads)} games")
    ps5 = [g for g in games if g["t"] == "ps5vr"]
    if len(ps5) < 380 or sum(1 for g in ps5 if g.get("a")) < len(ps5) * 0.9:
        errors.append(f"{len(ps5)} PS VR2 games, {sum(1 for g in ps5 if g.get('a'))} with art")
    ps5_ids = [i for g in ps5 for i in g.get("i", {}).get("ps5", [])]
    if len(ps5_ids) != len(set(ps5_ids)):
        errors.append("a PS5 title id is in two games")
    # 1.0 added the whole Quest store (quest_import.py, ~2.9 MB in all): a guard against runaway growth, the
    # start-up time is measured on the console.
    if path.stat().st_size > 4 * 1024 * 1024:
        errors.append("catalog over 4 MB")
    quest = [g for g in heads if g["t"] == "quest"]
    if len(quest) < 5000:
        errors.append(f"only {len(quest)} Quest games (quest.json missing?)")
    for e in errors[:20]:
        print(e)
    print(f"{len(heads)} games ({len(games)} versions), {len(errors)} problems")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
