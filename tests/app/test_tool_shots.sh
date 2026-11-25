#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's shots and shot (a report's screenshots): a capture tree as the PS5 files it, with a real PS5 HDR
# screenshot (JPEG XR, GVR_SHOT_JXR, else one made with JxrEncApp), a PNG and a JPEG under the game's title, and
# one under another title. shots lists the game's three with a small JPEG each; shot makes each a JPEG to send
# (base64, under 700 KB, 1600 wide at most) and refuses another title's screenshot or a path out of the tree.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-shots.XXXXXX")
trap 'rm -rf "$work"' EXIT
"$repo/engine/build_tool.sh" mac >/dev/null && cp "$repo/engine/out/gv-tool" "$work/gv-tool"
game=$work/av/photo/NPXS40087/CUSA12392/04e
other=$work/av/photo/NPXS40087/CUSA99999/001
mkdir -p "$game" "$other"
python3 -I - "$work" <<'PY'
import struct, sys, zlib
w = sys.argv[1]
def png(path, width, height):
    rows = b''.join(b'\0' + bytes(v for x in range(width) for v in (x * 255 // width, y * 255 // height, 128))
                    for y in range(height))
    chunk = lambda kind, data: struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
                           + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))
png(w + '/av/photo/NPXS40087/CUSA12392/04e/20261124_101010_00000002.png', 1920, 1080)
png(w + '/av/photo/NPXS40087/CUSA99999/001/20261124_101010_00000009.png', 64, 36)
png(w + '/src.png', 2400, 1350)
PY
sips -s format jpeg "$work/src.png" --out "$game/20261124_101011_00000003.jpg" >/dev/null
jxr=${GVR_SHOT_JXR:-$HOME/Developer/NuvioPS5/reddit-media/20261011_135514_00578764.jxr}
if [ -f "$jxr" ]; then cp "$jxr" "$game/20261124_101012_00000004.jxr"
else sips -s format bmp "$work/src.png" --out "$work/src.bmp" >/dev/null; JxrEncApp -i "$work/src.bmp" -o "$game/20261124_101012_00000004.jxr" >/dev/null; fi
touch "$game/20261124_101013_00000005.webm" "$game/not-a-screenshot.jpg"
ask() { printf 'GVT1\n%s\n%s\n\n' "$1" "$2" | "$work/gv-tool"; }
failed=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }
answer=$(ask shots "$(printf 'titles=CUSA12392\nout=%s\nlist=%s\nroot=%s' "$work/thumbs" "$work/list.json" "$work/av")")
check "the game's three screenshots, each with a small JPEG ($answer)" '[ "$answer" = "ok {\"count\":3,\"thumbnails\":3}" ]'
check "the list names them, not the clip, the odd name or the other title's" \
  'python3 -I -c "import json,sys; l=json.load(open(sys.argv[1])); n=sorted(x[\"name\"] for x in l); sys.exit(n != [\"20261124_101010_00000002.png\",\"20261124_101011_00000003.jpg\",\"20261124_101012_00000004.jxr\"] or any(not x[\"thumb\"] for x in l))" "$work/list.json"'
check "thumbnails are JPEGs 384 wide" 'for f in "$work"/thumbs/*.jpg; do [ "$(sips -g pixelWidth "$f" | awk "/pixelWidth/{print \$2}")" = 384 ] || exit 1; done'
for f in 20261124_101010_00000002.png 20261124_101011_00000003.jpg 20261124_101012_00000004.jxr; do
  answer=$(ask shot "$(printf 'path=%s\ntitles=CUSA12392\nout=%s\nroot=%s' "$game/$f" "$work/$f.b64" "$work/av")")
  base64 -D -i "$work/$f.b64" -o "$work/$f.sent.jpg" 2>/dev/null || base64 -d "$work/$f.b64" > "$work/$f.sent.jpg"
  width=$(sips -g pixelWidth "$work/$f.sent.jpg" 2>/dev/null | awk '/pixelWidth/{print $2}')
  size=$(stat -f %z "$work/$f.sent.jpg")
  check "shot $f: a JPEG of ${width:-?} px, $size bytes ($answer)" \
    '[ -n "$width" ] && [ "$width" -le 1600 ] && [ "$width" -ge 960 ] && [ "$size" -le 716800 ] && head -c 3 "$work/$f.sent.jpg" | xxd -p | grep -q "^ffd8ff"'
done
answer=$(ask shot "$(printf 'path=%s\ntitles=CUSA12392\nout=%s\nroot=%s' "$other/20261124_101010_00000009.png" "$work/x.b64" "$work/av")" || true)
check "another title's screenshot refused" '[[ "$answer" == *"not a screenshot of this game"* ]] && [ ! -e "$work/x.b64" ]'
answer=$(ask shot "$(printf 'path=%s\ntitles=CUSA12392\nout=%s\nroot=%s' "$game/../../CUSA99999/001/20261124_101010_00000009.png" "$work/y.b64" "$work/av")" || true)
check "a path out of the game's folder refused" '[[ "$answer" == *"not a screenshot of this game"* ]] && [ ! -e "$work/y.b64" ]'
[ "$failed" = 0 ] && echo "shots: all passed" || { echo "shots: $failed failed"; exit 1; }
