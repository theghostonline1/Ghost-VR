#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# The upscaler DLL (pc/upscale) under the Mac's Wine, on the Mac's GPU: run.sh <out dir>. A game that draws a scene through it
# as OptiScaler would, a mock headset runtime, and stand-ins for the AI back ends (stand_in.c), whole and in parts, when a
# back end can't be made, stops working, or takes seconds, with both eyes in one context or two, and side by side.
# With the real packages beside it (GVR_OPTI: OptiScaler 0.9.5 unpacked), AMD's own FSR 3.1 and the whole chain from a DLSS
# call too. The compiled shaders in the headers are held to their sources.
set -uo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
out=$1
wine=${WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine/bin/wine}
opti=${GVR_OPTI:-$HOME/Developer/ext-ref/vrfeat/opti095pkg}
status=0
python3 - "$here" "$root/pc/upscale" <<'PY' || status=1
import hashlib, sys
here, up = sys.argv[1:]
ok = True
for head, names, again in ((up + '/up_shaders.h', [up + '/shaders/' + n + '.hlsl' for n in ('common', 'take', 'wide', 'cells')], 'pc/upscale/shaders/build.sh'),
                           (here + '/shaders_dxbc.h', [here + '/' + n + '.hlsl' for n in ('scene', 'stand')], 'tests/win/build.sh <out> shaders')):
    if hashlib.sha256(b''.join(open(n, 'rb').read() for n in names)).hexdigest() not in open(head).readline():
        print('FAIL %s is older than its sources: %s' % (head, again)); ok = False
sys.exit(not ok)
PY
if [ ! -x "$wine" ] || ! command -v x86_64-w64-mingw32-gcc > /dev/null; then
    echo "upscale: skipped (no Wine or mingw)"; exit $status
fi
mkdir -p "$out/pictures"
bash "$here/build.sh" "$out" || { echo "upscale: build FAILED"; exit 1; }
export WINEPREFIX=${GVR_UPSCALE_PREFIX:-$HOME/.local/opt/wine-11.0_1/prefix-upscale} WINEDEBUG=-all WINEDLLOVERRIDES="winemenubuilder.exe=d"
[ -d "$WINEPREFIX" ] || "$wine" wineboot -u > /dev/null 2>&1
cd "$out" || exit 1
# one <scenario> <folder> [VAR=value ...]
one() {
    local s=$1 d=$2 name="$1-$2${3:+-${3#*=}}"; shift 2
    if env "$@" X=1 "$wine" test_upscale.exe "$d\\amd_fidelityfx_upscaler_dx12.dll" "$s" "pictures/$name" > "$name.log" 2> "$name.err" &&
        ! grep -q '^FAIL' "$name.log"; then echo "upscale $name: ok ($(grep -c '^ok' "$name.log"))"
    else echo "upscale $name: FAILED"; grep '^FAIL' "$name.log" | head -8; tail -3 "$name.err"; return 1; fi
}
# together, what no clock is held to: several <scenario folder VAR=value> at a time
together() {
    local pids=() p
    for p in "$@"; do one $p & pids+=($!); done
    for p in "${pids[@]}"; do wait "$p" || status=1; done
}
one light light || status=1
one slow stand STAND_FSR4=slow || status=1
together "part stand" "eyes stand STAND_FSR4=tint" "pair stand STAND_FSR4=tint"
together "places stand STAND_FSR4=tint" "fail stand STAND_FSR4=nocreate" "fail stand STAND_FSR4=nodispatch"
if [ -f "$opti/amd_fidelityfx_upscaler_dx12.dll" ]; then
    mkdir -p real/fsr3 && cp light/*.dll real/ && cp "$opti/amd_fidelityfx_upscaler_dx12.dll" real/fsr3/gvr_fsr3.dll
    together "whole real" "part real GVR_UPSCALE_PARTS=1"
    # the whole chain: a game's DLSS call, OptiScaler as dxgi.dll with the app's own settings (app/ghost-vr upscaling.js), our DLL
    mkdir -p chain/up/fsr4 && cp test_upscale.exe wineopenxr.dll chain/ && cp light/*.dll chain/up/ && cp stand/fsr4/gvr_fsr4.dll chain/up/fsr4/ && cp "$opti/OptiScaler.dll" chain/dxgi.dll
    cp "$opti/fakenvapi.dll" "$opti/fakenvapi.ini" chain/
    node --input-type=module -e "import {readFileSync} from 'node:fs'; const s = readFileSync('$root/app/ghost-vr/src/data/upscaling.js', 'utf8'); const SHARED = process.argv[1];
        process.stdout.write(new Function('SHARED', 'return ' + /export const optiIni = (.*?\\.join\\('.r.n'\\));/s.exec(s)[1])(SHARED)());" "$out/chain/up" > chain/OptiScaler.ini
    if ( cd chain && WINEDLLOVERRIDES="winemenubuilder.exe=d;dxgi=n,b" "$wine" test_upscale.exe 'up\amd_fidelityfx_upscaler_dx12.dll' opti "$out/pictures/opti" > ../opti.log 2> ../opti.err ) && ! grep -q '^FAIL' opti.log; then
        echo "upscale through OptiScaler: ok ($(grep -c '^ok' opti.log))"
    else echo "upscale through OptiScaler: FAILED"; grep '^FAIL' opti.log | head -8; tail -3 opti.err; status=1; fi
else echo "upscale with AMD's FSR 3.1 and OptiScaler: skipped (no $opti)"; fi
[ $status = 0 ] && echo "upscale: all ok"
exit $status
