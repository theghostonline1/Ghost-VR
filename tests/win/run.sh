#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# The upscaler DLL (pc/upscale) under the Mac's Wine, on the Mac's GPU: run.sh <out dir>. A game that draws a scene through it
# as OptiScaler would, a mock headset runtime, and stand-ins for the AI back ends (stand_in.c), whole and in parts, when a
# back end can't be made, stops working, or takes seconds, with both eyes in one context or two, and side by side; and QSSR's
# half of it on a made-up console. The same for DirectX 11 games (gvr_xess.c), on DXVK's Mac build (GVR_DXVK, as tests/oc/run.sh).
# With the real packages beside it (GVR_OPTI: OptiScaler 0.9.5 unpacked), AMD's own FSR 3.1 and the whole chain from a DLSS
# call too. The compiled shaders in the headers are held to their sources.
set -uo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
out=$1
wine=${WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine/bin/wine}
opti=${GVR_OPTI:-$HOME/Developer/ext-ref/vrfeat/opti095pkg}
dxvk=${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}
status=0
python3 - "$here" "$root/pc/upscale" <<'PY' || status=1
import hashlib, sys
here, up = sys.argv[1:]
ok = True
for head, names, again in ((up + '/up_shaders.h', [up + '/shaders/' + n + '.hlsl' for n in ('common', 'take', 'wide', 'cells')], 'pc/upscale/shaders/build.sh'),
                           (up + '/qssr_shaders.h', [up + '/shaders/' + n + '.hlsl' for n in ('qssr', 'qssr_in', 'qssr_out')], 'pc/upscale/shaders/build.sh'),
                           (up + '/qssr_vk.h', [up + '/shaders/qssr_vk.comp'], 'pc/upscale/shaders/build.sh'),
                           (here + '/shaders_dxbc.h', [here + '/' + n + '.hlsl' for n in ('scene', 'stand', 'qssr_stand')], 'tests/win/build.sh <out> shaders')):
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
# QSSR's Windows half (gvr_qssr.c) on a made-up console (mock_qssr.h): its pictures, its sizes, and everything that can be missing
together "qssr console" "qssrsizes console" "qssrfit console"
together "qssrdepth console MOCK_QSSR=depth" "qssrfail console MOCK_QSSR=nolib"
together "qssrfail console MOCK_QSSR=nomake" "qssrfail console MOCK_QSSR=nodraw" "qssrfail console MOCK_QSSR=nodoor"
together "qssrfail console MOCK_QSSR=table" "qssrfail console MOCK_QSSR=address"
# eleven <scenario> <folder> [VAR=value]: the DirectX 11 game
eleven() {
    local s=$1 d=$2 name="dx11-$1${3:+-${3#*=}}"; shift 2
    if ( cd "$d" && env "$@" X=1 WINEDLLOVERRIDES="winemenubuilder.exe=d;dxgi=$([ -f dxgi.dll ] && echo n,)b;d3d11,d3d10core=n,b" "$wine" test_xess.exe 'up\qssr\gvr_xess.dll' "$s" "$out/pictures/$name" ) > "$name.log" 2> "$name.err" &&
        ! grep -q '^FAIL' "$name.log"; then echo "upscale $name: ok ($(grep -c '^ok' "$name.log"))"
    else echo "upscale $name: FAILED"; grep '^FAIL' "$name.log" | head -8; tail -3 "$name.err"; return 1; fi
}
settings() { # the app's own settings for OptiScaler (app/ghost-vr upscaling.js), with its shared files in $1: settings <folder> [true: QSSR for DirectX 11]
    node --input-type=module -e "import {readFileSync} from 'node:fs'; const s = readFileSync('$root/app/ghost-vr/src/data/upscaling.js', 'utf8'); const SHARED = process.argv[1];
        process.stdout.write(new Function('SHARED', 'return ' + /export const optiIni = (.*?\.join\('.r.n'\));/s.exec(s)[1])(SHARED)(${2:-false}));" "$1"
}
if [ -f "$dxvk/d3d11.dll" ]; then
    cp "$dxvk/d3d11.dll" "$dxvk/d3d10core.dll" dx11/
    for pair in "draw sizes" "sent=sent fail=nolib" "fail=nomake fail=nodraw"; do
        pids=()
        for s in $pair; do eleven "${s%=*}" dx11 $([ "$s" = "${s%=*}" ] || echo "MOCK_QSSR=${s#*=}") & pids+=($!); done
        for p in "${pids[@]}"; do wait "$p" || status=1; done
    done
    if [ -f "$opti/OptiScaler.dll" ]; then # a DLSS call, OptiScaler, our DLL where it looks for Intel's; and AMD's FSR when it can't
        for how in "" MOCK_QSSR=nolib; do
            d=chain11${how:+-nolib}; mkdir -p "$d" && cp -R dx11/. "$d/" && cp "$opti/OptiScaler.dll" "$d/dxgi.dll" && cp "$opti/fakenvapi.dll" "$opti/fakenvapi.ini" "$d/"
            settings "$out/$d/up" true > "$d/OptiScaler.ini"
            eleven opti "$d" $how || status=1
        done
    fi
else echo "upscale for DirectX 11: skipped (no $dxvk)"; fi
if [ -f "$opti/amd_fidelityfx_upscaler_dx12.dll" ]; then
    mkdir -p real/fsr3 && cp light/*.dll real/ && cp "$opti/amd_fidelityfx_upscaler_dx12.dll" real/fsr3/gvr_fsr3.dll
    together "whole real" "part real GVR_UPSCALE_PARTS=1"
    # the whole chain: a game's DLSS call, OptiScaler as dxgi.dll with the app's own settings (app/ghost-vr upscaling.js), our DLL
    mkdir -p chain/up/fsr4 && cp test_upscale.exe wineopenxr.dll chain/ && cp light/*.dll chain/up/ && cp stand/fsr4/gvr_fsr4.dll chain/up/fsr4/ && cp "$opti/OptiScaler.dll" chain/dxgi.dll
    cp "$opti/fakenvapi.dll" "$opti/fakenvapi.ini" chain/
    settings "$out/chain/up" > chain/OptiScaler.ini
    if ( cd chain && WINEDLLOVERRIDES="winemenubuilder.exe=d;dxgi=n,b" "$wine" test_upscale.exe 'up\amd_fidelityfx_upscaler_dx12.dll' opti "$out/pictures/opti" > ../opti.log 2> ../opti.err ) && ! grep -q '^FAIL' opti.log; then
        echo "upscale through OptiScaler: ok ($(grep -c '^ok' opti.log))"
    else echo "upscale through OptiScaler: FAILED"; grep '^FAIL' opti.log | head -8; tail -3 opti.err; status=1; fi
else echo "upscale with AMD's FSR 3.1 and OptiScaler: skipped (no $opti)"; fi
[ $status = 0 ] && echo "upscale: all ok"
exit $status
