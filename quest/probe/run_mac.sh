#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# run.sh on the Mac (Wine 11 under Rosetta, MoltenVK): run_mac.sh PACKAGE APK OUTDIR [SECONDS]
# MOCK=<folder of Venture's mock headset>. EXTERNAL=<folder> is linked into the headset's storage the way
# app data/queststorage.js links the player's folders. ENOUGH=<n> stops at n pictures. OBB="a.obb" adds expansion files,
# LINKS=1 links them in .obb/local as the app does. With OUTDIR on another disk than the prefix (a disk image) Venture
# has no hard links, as on a PS5, and copies them.
set -uo pipefail
package=$(cd "$1" && pwd); apk=$(realpath "$2"); mkdir -p "$3"; out=$(cd "$3" && pwd); seconds=${4:-90}
root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
mock=$(cd "${MOCK:?the mock headset folder}" && pwd)
aapt2=${AAPT2:-$(ls -d /opt/homebrew/share/android-commandlinetools/build-tools/*/aapt2 | tail -1)}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix} WINEDEBUG=${WINEDEBUG:-err+all} WINEDLLOVERRIDES="mscoree,mshtml=;winedbg.exe=d"
rm -rf "$out"/{game,frames,venture.log,wine.log,result.txt}; mkdir -p "$out/game" "$out/frames"
ln "$apk" "$out/game/base.apk" 2>/dev/null || cp "$apk" "$out/game/base.apk"
read -r pkg code version < <("$aapt2" dump badging "$apk" 2>/dev/null | sed -n "s/^package: name='\([^']*\)' versionCode='\([^']*\)' versionName='\([^']*\)'.*/\1 \2 \3/p")
more=""
for obb in ${OBB:-}; do
    name=$(basename "$obb"); ln "$obb" "$out/game/$name" 2>/dev/null || cp "$obb" "$out/game/$name"
    more="$more,{\"kind\":\"obb\",\"name\":\"$name\",\"size\":$(stat -f %z "$obb")}"
    [ -n "${LINKS:-}" ] && mkdir -p "$out/game/.obb/local" && ln -s "../../$name" "$out/game/.obb/local/$name"
done
printf '{"source":"import","package":"%s","version":"%s","versionCode":%s,"files":[{"kind":"apk","name":"base.apk","size":%s}%s]}' \
    "$pkg" "${version:-1}" "${code:-1}" "$(stat -f %z "$apk")" "$more" > "$out/game/plan.json"
win() { printf 'Z:%s' "${1//\//\\}"; }
data="$WINEPREFIX/drive_c/users/$(id -un)/AppData/Local/Venture/data/users/local/$pkg"
if [ -n "${EXTERNAL:-}" ]; then
    mkdir -p "$data/external"
    for dir in "$EXTERNAL"/*/; do dir=${dir%/}; ln -sfn "$dir" "$data/external/$(basename "$dir")"; done
fi
"$root/bin/wine" reg add 'HKLM\Software\Khronos\OpenXR\1' /v ActiveRuntime /d "$(win "$mock/mock_openxr_runtime.json")" /f > /dev/null 2>&1
export VENTURE_XR_RUNTIME=host VENTURE_MOCK_DUMP_DIR VENTURE_MOCK_DUMP_EVERY=${VENTURE_MOCK_DUMP_EVERY:-60}
VENTURE_MOCK_DUMP_DIR=$(win "$out/frames")
cd "$package" || exit 1
timeout -k 5 "$seconds" "$root/bin/wine" venture-runtime.exe --runtime-worker --game "$(win "$out/game")" \
    --log "$(win "$out/game/venture.log")" > "$out/wine.log" 2>&1 &
run=$!
drawn() { find "$out/frames" -name '*.png' | wc -l | tr -d ' '; }
enough=""
while kill -0 $run 2>/dev/null; do
    sleep 1
    if [ -n "${ENOUGH:-}" ] && [ "$(drawn)" -ge "$ENOUGH" ]; then enough=1; "$root/bin/wineserver" -k 2>/dev/null; break; fi
done
wait $run; code=$?
cp "$out/game/venture.log" "$out/venture.log" 2>/dev/null
state="ended by itself ($code)"; [ $code = 124 ] && state="still running after ${seconds}s"; [ -n "$enough" ] && state="running, stopped by the test"
echo "$pkg: $state, $(drawn) pictures" | tee "$out/result.txt"
"$root/bin/wineserver" -k 2>/dev/null || true
