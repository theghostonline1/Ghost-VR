#!/usr/bin/env bash
# SteamVR's button inputs (held, single, long, double, toggles, constants) through our openvr_api.dll, pressed by the
# stand-in runtime: inputs_client.cpp under Wine. Same parts as run.sh, which calls this.
#
#   tests/oc/run_inputs.sh [openvr_api.dll]
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pc=$(cd -- "$here/../../pc" && pwd)
dll=${1:-$pc/opencomposite/out/openvr_api.dll}
src=${OC_SRC:-$pc/refs/OpenComposite}
[ -f "$src/OpenVRHeaders/openvr-2.5.1.h" ] || src=$HOME/Developer/NuvioPS5/ghostvr/pc/refs/OpenComposite
wine=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}/bin
dxvk=${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix} WINEDEBUG=${WINEDEBUG:--all}
out=${OC_INPUTS_OUT:-${TMPDIR:-/tmp}/gvr-oc-inputs}
rm -rf "$out"; mkdir -p "$out/inc"
win() { echo "Z:$(echo "$1" | tr / '\\')"; }
cp "$src/OpenVRHeaders/openvr-2.5.1.h" "$out/inc/openvr.h"
cp "$dll" "$out/openvr_api.dll"; cp "$dxvk/d3d11.dll" "$dxvk/d3d10core.dll" "$out/"
{ echo "LIBRARY openvr_api.dll"; echo EXPORTS
  x86_64-w64-mingw32-objdump -p "$out/openvr_api.dll" \
      | awk '/\[Ordinal\/Name Pointer\] Table/{t=1;next} t==1&&/\[/{print $NF} t==1&&/^$/{t=2}'; } > "$out/openvr_api.def"
x86_64-w64-mingw32-dlltool -d "$out/openvr_api.def" -l "$out/libopenvr_api.dll.a"
x86_64-w64-mingw32-g++ -O2 -std=c++17 -shared -static -Wall -Wno-unused-function -o "$out/gvr_stub_openxr.dll" "$here/stub_openxr.cpp" \
    -I"$src/libs/openxr-sdk/include" -I"$src/libs/openxr-sdk/src/common" -ld3d11 -ldxgi
x86_64-w64-mingw32-g++ -O1 -std=c++17 -static -Wall -o "$out/inputs.exe" "$here/inputs_client.cpp" -I"$out/inc" "$out/libopenvr_api.dll.a" -ld3d11
printf '{ "file_format_version": "1.0.0", "runtime": { "name": "Ghost VR stub", "library_path": "gvr_stub_openxr.dll" } }\n' > "$out/runtime.json"
"$wine/wine" reg add 'HKLM\Software\Khronos\OpenXR\1' /v ActiveRuntime /d "$(win "$out/runtime.json")" /f > /dev/null 2>&1
r=/user/hand/right/input l=/user/hand/left/input
export GVR_STUB_PROFILE=1 GVR_STUB_REATTACH=1 GVR_STUB_LOG=$(win "$out/stub.log")
export GVR_STUB_PRESS="$r/trigger/value@500-1500,$r/squeeze/value@1700-1900,$r/a/click@2000-2800,$l/y/click@3000-3100,$l/y/click@3250-3400,$l/thumbstick/click@4000-4100,$l/thumbstick/click@4400-4500,$l/squeeze/value@5000-6700,$r/b/click@7000-7300,$l/y/click@8000-8100,$l/trigger/value=0.8@8800-9100,$l/trigger/value=0.6@9300-9600"
rc=0
(cd "$out" && WINEDLLOVERRIDES="d3d11,d3d10core=n,b" timeout 120 "$wine/wine" cmd /c "set LOCALAPPDATA=$(win "$out")&& inputs.exe" \
    > client.txt 2> wine.txt) || rc=$?
"$wine/wineserver" -k 2> /dev/null || true
echo "== SteamVR button inputs (exit $rc)"
grep -E "^CHECK|^CLIENT" "$out/client.txt" || { echo "no client output"; tail -5 "$out/wine.txt"; }
if grep -q "vibration refused" "$out/stub.log"; then echo "CHECK FAIL the runtime refused a vibration: $(grep -m1 "vibration refused" "$out/stub.log")"; rc=1
elif [ "$(grep -c "vibration taken" "$out/stub.log")" = 9 ] && grep -q "taken.*-121000" "$out/stub.log"; then echo "CHECK ok   the runtime took all nine"
else echo "CHECK FAIL not every vibration reached the runtime"; rc=1; fi
# Where the game has its hands when a trigger is pulled, for a game that reads them through its actions (Gorilla Tag 703,
# "offsets are wrong": 699's line only came from GetControllerState): the right one at 500 ms, the left one at 8800 and not
# again at 9300 (two seconds a hand). Every pose sits at the origin: a Touch controller's grip turned 20.6 degrees down.
pulls=$(grep -o "Trigger pulled: .*" "$out/OpenComposite/logs/opencomposite.log" 2> /dev/null | tr -d '\r' | sed 's/ahead of it.*(/ahead of it (/' || true)
want="Trigger pulled: the hand the game gets for device 2 points -0 right -21 up from where the head looks, +0.01 right -0.03 up +0.10 ahead of it (read through its actions)
Trigger pulled: the hand the game gets for device 1 points -0 right -21 up from where the head looks, -0.01 right -0.03 up +0.10 ahead of it (read through its actions)"
if [ "$pulls" = "$want" ]; then echo "CHECK ok   a pulled trigger read through the game's actions tells its hand"
else echo "CHECK FAIL a pulled trigger read through the game's actions tells its hand: ${pulls:-none}"; rc=1; fi
if grep -q "^CLIENT PASS" "$out/client.txt" && [ $rc = 0 ]; then echo "INPUTS PASS"; else echo "INPUTS FAIL (files in $out)"; exit 1; fi
