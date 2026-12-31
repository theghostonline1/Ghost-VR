#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's vpkpatch (engine/gv_vpkpatch.c): files a Titanfall 2 VR mod makes from the player's own archives (Respawn's VPK 2.3
# with LZHAM chunks, bsdiff patches, one new archive of its own). samples/vpkpatch/standin.tar.xz is a made-up game with no file
# of Titanfall 2's in it; theirs.sha256 is what the mod's own asset_patcher.exe (1.0.33, under Wine) made of it.
# Another copy of the game, a damaged archive and a way out of the folder are refused, and leave nothing behind.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-vpkpatch.XXXXXX")
trap 'rm -rf "$work"' EXIT
GV_TOOL_OUT="$work/gv-tool" "$repo/engine/build_tool.sh" mac >/dev/null
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; exit 1; fi; }
make() { printf 'GVT1\nvpkpatch\ngame=%s\npatches=%s\nout=%s\n\n' "$1" "$2" "$3" | "$work/gv-tool" 2>&1 || true; }
fresh() { rm -rf "$work/t" "$work/out"; mkdir "$work/t"; tar -C "$work/t" -xJf "$here/samples/vpkpatch/standin.tar.xz"; }
files() { [ -e "$1" ] && find "$1" -type f | wc -l | tr -d ' ' || echo 0; }

fresh
said=$(make "$work/t/game" "$work/t/patches" "$work/out")
check "made: $(printf '%s' "$said" | tail -1)" 'printf "%s" "$said" | grep -q "^ok .*\"files\":9"'
check "byte for byte as the mod's own patcher" '(cd "$work/out" && shasum -a 256 -c --quiet "$here/samples/vpkpatch/theirs.sha256") && [ "$(files "$work/out")" = 9 ]'

fresh
mv "$work/t/game/vpk" "$work/v"; mkdir "$work/t/game/vpk"
for f in "$work"/v/*; do n=${f##*/}; mv "$f" "$work/t/game/vpk/${n/#english/french}"; done
said=$(make "$work/t/game" "$work/t/patches" "$work/out")
check "a copy in another language alone" 'printf "%s" "$said" | grep -q "^ok .*\"files\":9"'
rm -rf "$work/v"

fresh
printf 'XXXXXXXX' | dd of="$work/t/game/vpk/client_mp_common.bsp.pak000_000.vpk" bs=1 seek=4000 conv=notrunc 2>/dev/null
said=$(make "$work/t/game" "$work/t/patches" "$work/out")
check "a damaged archive is refused: $(printf '%s' "$said" | tail -1)" '! printf "%s" "$said" | grep -q "^ok"'

fresh
rm "$work"/t/game/vpk/*client_frontend*
said=$(make "$work/t/game" "$work/t/patches" "$work/out")
check "a missing archive is refused: $(printf '%s' "$said" | tail -1)" '! printf "%s" "$said" | grep -q "^ok"'

fresh
python3 -I - "$work/t/patches/manifest.json" <<'P'
import json, sys
m = json.load(open(sys.argv[1])); m['files'][0]['output'] = '../../escaped.txt' if 'output' in m['files'][0] else m['files'][0].get('output')
json.dump(m, open(sys.argv[1], 'w'))
P
said=$(make "$work/t/game" "$work/t/patches" "$work/out")
check "a way out of the folder is refused: $(printf '%s' "$said" | tail -1)" '! printf "%s" "$said" | grep -q "^ok" && [ ! -e "$work/escaped.txt" ] && [ ! -e "$work/../escaped.txt" ]'
echo "vpkpatch: all passed"
