#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# One Quest app through a built Venture package, on Linux: run.sh PACKAGE APK OUTDIR [SECONDS] [WINE]
# Started as a tile starts it (app data/entry.js questArgs) on Wine, with Venture's own mock headset in the place of
# PS5XR (MOCK=<dir with mock_openxr_runtime.json and its DLL>, built from Venture's tests/mock_openxr_runtime) and
# Mesa's software Vulkan. OUTDIR gets venture.log, wine.log and frames/ (what the headset was given).
set -uo pipefail
package=$(realpath "$1"); apk=$(realpath "$2"); mkdir -p "$3"; out=$(realpath "$3"); seconds=${4:-90}; wine=${5:-wine}
mock=$(realpath "${MOCK:?the mock headset folder}")
rm -rf "$out"/{game,frames,venture.log,wine.log,result.txt}; mkdir -p "$out/game" "$out/frames"
ln "$apk" "$out/game/base.apk" 2>/dev/null || cp "$apk" "$out/game/base.apk"
aapt2=${AAPT2:?path to aapt2}
read -r pkg code version < <("$aapt2" dump badging "$apk" 2>/dev/null | sed -n "s/^package: name='\([^']*\)' versionCode='\([^']*\)' versionName='\([^']*\)'.*/\1 \2 \3/p")
files="{\"kind\":\"apk\",\"name\":\"base.apk\",\"size\":$(stat -c %s "$apk")}"
for obb in ${OBB:-}; do ln "$obb" "$out/game/" 2>/dev/null || cp "$obb" "$out/game/"; files+=",{\"kind\":\"obb\",\"name\":\"$(basename "$obb")\",\"size\":$(stat -c %s "$obb")}"; done
echo "{\"source\":\"import\",\"package\":\"$pkg\",\"version\":\"$version\",\"versionCode\":${code:-1},\"files\":[$files]}" > "$out/game/plan.json"
win() { printf 'Z:%s' "${1//\//\\}"; }
export WINEPREFIX=${WINEPREFIX:-$out/prefix} WINEDEBUG=${WINEDEBUG:--all} WINEDLLOVERRIDES="mscoree,mshtml="
export VENTURE_XR_RUNTIME=host   # "mock" would set XR_RUNTIME_JSON, which is ignored here (below)
# Wine's user is an administrator, and the OpenXR loader then takes the runtime from the registry only
"$wine" reg add 'HKLM\Software\Khronos\OpenXR\1' /v ActiveRuntime /d "$(win "$mock/mock_openxr_runtime.json")" /f > /dev/null 2>&1
wineserver -k 2>/dev/null; wineserver -w 2>/dev/null   # that session had no display, and a game joining it has no EGL
export VENTURE_MOCK_DUMP_DIR VENTURE_MOCK_DUMP_EVERY=${VENTURE_MOCK_DUMP_EVERY:-60}; VENTURE_MOCK_DUMP_DIR=$(win "$out/frames")
if [ -n "${LIMIT:-}" ]; then   # the console's 1 TiB address space (limit.c); the package must be a copy for this
  [ -f "$package/ghostvr_jitmap_real.dll" ] || mv "$package/ghostvr_jitmap.dll" "$package/ghostvr_jitmap_real.dll"
  x86_64-w64-mingw32-gcc -O2 -s -shared -o "$package/ghostvr_jitmap.dll" "$(dirname "$0")/limit.c"
fi
cd "$package" || exit 1
xvfb-run -a timeout -k 5 "$seconds" "$wine" venture-runtime.exe --runtime-worker --game "$(win "$out/game")" --log "$(win "$out/game/venture.log")" > "$out/wine.log" 2>&1 &
run=$!
drawn() { find "$out/frames" -name '*.png' | wc -l; }
enough=""
while kill -0 $run 2>/dev/null; do   # ENOUGH=<n>: stop once that many pictures are there
  sleep 2
  if [ -n "${ENOUGH:-}" ] && [ "$(drawn)" -ge "$ENOUGH" ]; then enough=1; wineserver -k 2>/dev/null; break; fi
done
wait $run; code=$?
mv "$out/game/venture.log" "$out/venture.log" 2>/dev/null
state="ended by itself ($code)"; [ $code = 124 ] && state="still running after ${seconds}s"; [ -n "$enough" ] && state="running, stopped by the test"
echo "$pkg: $state, $(drawn) pictures" | tee "$out/result.txt"
wineserver -k 2>/dev/null || true
