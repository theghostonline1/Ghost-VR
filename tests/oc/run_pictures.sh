#!/usr/bin/env bash
# The pictures and calls that ended The Thrill of the Fight in OpenComposite (/gvr 617, 618, 629): pictures_client.cpp
# under Wine, 64- and 32-bit, each mode in its own process. The menu modes are menu_client.cpp's (679). Same parts as run.sh, which calls this.
#
#   tests/oc/run_pictures.sh [openvr_api.dll [openvr_api32.dll]]
#   OC_PICTURES="skybox model"   only these modes
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pc=$(cd -- "$here/../../pc" && pwd)
dll=${1:-$pc/opencomposite/out/openvr_api.dll}
dll32=${2:-$pc/opencomposite/out/openvr_api32.dll}
src=${OC_SRC:-$pc/refs/OpenComposite}
[ -f "$src/OpenVRHeaders/openvr-1.0.10.h" ] || src=$HOME/Developer/NuvioPS5/ghostvr/pc/refs/OpenComposite
wine=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}/bin
dxvk=${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix} WINEDEBUG=${WINEDEBUG:--all}
out=${OC_PICTURES_OUT:-${TMPDIR:-/tmp}/gvr-oc-pictures}
rm -rf "$out"; mkdir -p "$out/inc"
mkdir -p "$out/inc25"
cp "$src/OpenVRHeaders/openvr-1.0.10.h" "$out/inc/openvr.h"; cp "$src/OpenVRHeaders/openvr-2.5.1.h" "$out/inc25/openvr.h"
win() { echo "Z:$(echo "$1" | tr / '\\')"; }

build() { # arch dll dxvk folder, registry key
    local arch=$1 d=$2 dx=$3 key=$4 at=$out/$1 kill=
    [ "$arch" = i686 ] && kill=-Wl,--kill-at
    mkdir -p "$at/second"
    cp "$d" "$at/openvr_api.dll"; cp "$d" "$at/second/openvr_api.dll"; cp "$dx/d3d11.dll" "$dx/d3d10core.dll" "$at/"
    { echo "LIBRARY openvr_api.dll"; echo EXPORTS
      $arch-w64-mingw32-objdump -p "$at/openvr_api.dll" \
          | awk '/\[Ordinal\/Name Pointer\] Table/{t=1;next} t==1&&/\[/{print $NF} t==1&&/^$/{t=2}'; } > "$at/openvr_api.def"
    $arch-w64-mingw32-dlltool -d "$at/openvr_api.def" -l "$at/libopenvr_api.dll.a"
    $arch-w64-mingw32-g++ -O2 -std=c++17 -shared -static $kill -Wall -Wno-unused-function -o "$at/gvr_stub_openxr.dll" "$here/stub_openxr.cpp" \
        -I"$src/libs/openxr-sdk/include" -I"$src/libs/openxr-sdk/src/common" -ld3d11 -ldxgi
    $arch-w64-mingw32-g++ -O1 -std=c++17 -static -Wall -o "$at/pictures.exe" "$here/pictures_client.cpp" -I"$out/inc" "$at/libopenvr_api.dll.a" -ld3d11
    $arch-w64-mingw32-g++ -O1 -std=c++17 -static -Wall -o "$at/menu.exe" "$here/menu_client.cpp" -I"$out/inc25" "$at/libopenvr_api.dll.a" -ld3d11
    printf '{ "file_format_version": "1.0.0", "runtime": { "name": "Ghost VR stub", "library_path": "gvr_stub_openxr.dll" } }\n' > "$at/runtime.json"
    "$wine/wine" reg add "$key" /v ActiveRuntime /d "$(win "$at/runtime.json")" /f > /dev/null 2>&1
}
one() { # arch mode: the client with its own log folder, then what the runtime saw
    local at=$out/$1 mode=$2 run=$out/$1/$2 rc=0 exe=pictures.exe r=/user/hand/right/input
    mkdir -p "$run"
    case $mode in
        window|still) export GVR_STUB_FRAMES=1 ;;
        # the hand points at 0.7, 0.3 of a window 2.8 m wide, 2.2 m away; the first pull is the click, the second the game's
        # PS VR2's tangents from a console log (Borderlands 2 VR 690)
        # and its hands: the right stick held to the left as in 699's log, then two pulls within two seconds
        asks) export GVR_STUB_FOV=1.8418,0.9472,1.3290,1.3290 GVR_STUB_HEAD=0.1,1.6,0.3,30 GVR_STUB_PROFILE=1
              export GVR_STUB_PRESS="$r/thumbstick/x=-0.76@600-1100,$r/trigger/value@1300-1500,$r/trigger/value@1700-1900" ;;
        # the head 1.6 m above the middle of the space (Gal*Gun 2 692, overlays on the head, a hand and the seated universe)
        placed) export GVR_STUB_HEAD=0,1.6,0,0 GVR_STUB_PROFILE=1 ;;
        menu*) exe=menu.exe; export GVR_STUB_FRAMES=1 GVR_STUB_PROFILE=1 GVR_STUB_AIM=0.2,-0.3,-0.1,0.56,0.315,-2.2
               export GVR_STUB_PRESS="$r/trigger/value@3500-3900,$r/trigger/value@8000-8500" ;;
    esac
    (cd "$at" && GVR_STUB_QUADS=1 GVR_STUB_LOG=$(win "$run/stub.log") WINEDLLOVERRIDES="d3d11,d3d10core=n,b" \
        timeout 120 "$wine/wine" cmd /c "set LOCALAPPDATA=$(win "$run")&& $exe $mode" > "$run/client.txt" 2> "$run/wine.txt") || rc=$?
    { echo "== $mode, $1 (exit $rc)"
      grep -E "^CHECK|^CLIENT|^texture" "$run/client.txt" || { echo "no client output"; tail -5 "$run/wine.txt"; }
      grep -ahE "Hit DX|Abort!|oovr_abort|\[once\]|drawn into|[Ww]indow|Cannot create|copy of this DLL" "$run/OpenComposite/logs/opencomposite.log" 2>/dev/null | cut -c1-220 | sed 's/^/  oc: /' | head -12
      python3 -I "$here/pictures_check.py" "$mode" "$run/client.txt" "$run/stub.log" || rc=1
      grep -q "^CLIENT PASS" "$run/client.txt" && [ $rc = 0 ] && echo "RESULT pass" || echo "RESULT fail"
    } > "$run/result.txt" 2>&1
}
export GVR_STUB_REATTACH=${GVR_STUB_REATTACH:-1} # PS5XR takes a second attach: no session restart for the inputs
modes=${OC_PICTURES:-skybox formats eyes model none copies state alpha placed window still asks menu menu-legacy menu-actions}
archs=x86_64
build x86_64 "$dll" "$dxvk" 'HKLM\Software\Khronos\OpenXR\1'
if [ -f "$dll32" ] && [ -f "$(dirname "$dxvk")/x32/d3d11.dll" ]; then
    build i686 "$dll32" "$(dirname "$dxvk")/x32" 'HKLM\Software\Wow6432Node\Khronos\OpenXR\1'; archs="x86_64 i686"
else
    echo "32-bit: skipped (no $dll32 or no DXVK x32)"
fi
export -f one win; export out here wine
all() { for a in $archs; do for m in $modes; do echo "$a $m"; done; done; }
all | { grep -v " menu" || true; } | xargs -P 3 -L 1 bash -c '[ -z "$0" ] || [ "$0" = bash ] || one "$0" "$1"'
all | { grep " menu" || true; } | while read -r a m; do one "$a" "$m" < /dev/null; done # one at a time: there is one mouse
"$wine/wineserver" -k 2> /dev/null || true
for a in $archs; do for m in $modes; do cat "$out/$a/$m/result.txt"; done; done
if [ -n "$(grep -L "^RESULT pass" "$out"/*/*/result.txt)" ]; then echo "PICTURES FAIL (files in $out)"; exit 1; fi
echo "PICTURES PASS ($archs: $modes)"
