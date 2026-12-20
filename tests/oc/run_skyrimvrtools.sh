#!/usr/bin/env bash
# Skyrim VR Tools (skyrimvrtools.dll, an SKSEVR plugin other mods are built on) with our openvr_api.dll, on the Mac
# under Wine: skyrimvrtools_client.cpp loads the real mod as SKSEVR does and runs frames as Skyrim VR does.
#
#   SKYRIMVRTOOLS=<skyrimvrtools.dll> tests/oc/run_skyrimvrtools.sh [openvr_api.dll]
#
#   SKYRIMVRTOOLS   the mod's DLL (github.com/SkyrimAlternativeDevelopers/SkyrimVRTools releases); not in this repo
#   OC_SRC, GVR_WINE, WINEPREFIX, GVR_DXVK   as in run.sh
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pc=$(cd -- "$here/../../pc" && pwd)
dll=${1:-$pc/opencomposite/out/openvr_api.dll}
src=${OC_SRC:-$pc/refs/OpenComposite}
wine_root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
dxvk=${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}
: "${SKYRIMVRTOOLS:?the path of skyrimvrtools.dll}"
out=$(mktemp -d "${TMPDIR:-/tmp}/gvr-svt.XXXXXX")
trap 'rm -rf "$out"' EXIT
cxx=x86_64-w64-mingw32-g++
cp "$SKYRIMVRTOOLS" "$out/skyrimvrtools.dll"
cp "$dll" "$out/openvr_api.dll"; cp "$dxvk/d3d11.dll" "$dxvk/d3d10core.dll" "$out/"
cp "$src/OpenVRHeaders/openvr-1.0.16.h" "$out/openvr.h" # the OpenVR of Skyrim VR and of the mod: IVRSystem_019, IVRCompositor_022
$cxx -O2 -std=c++17 -shared -static -Wno-unused-function -o "$out/gvr_stub_openxr.dll" "$here/stub_openxr.cpp" \
    -I"$src/libs/openxr-sdk/include" -I"$src/libs/openxr-sdk/src/common" -ld3d11 -ldxgi
{ echo "LIBRARY openvr_api.dll"; echo EXPORTS
  x86_64-w64-mingw32-objdump -p "$out/openvr_api.dll" | awk '/\[Ordinal\/Name Pointer\] Table/{t=1;next} t==1&&/\[/{print $NF} t==1&&/^$/{t=2}'
} > "$out/openvr_api.def"
x86_64-w64-mingw32-dlltool -d "$out/openvr_api.def" -l "$out/libopenvr_api.dll.a"
$cxx -O1 -std=c++17 -static -Wall -Wl,--image-base,0x140000000 -Wl,--disable-dynamicbase -o "$out/client.exe" "$here/skyrimvrtools_client.cpp" -I"$out" "$out/libopenvr_api.dll.a" -ld3d11
echo '{ "file_format_version": "1.0.0", "runtime": { "name": "Ghost VR stub", "library_path": "gvr_stub_openxr.dll" } }' > "$out/runtime.json"
cd "$out"
export WINEDEBUG=${WINEDEBUG:--all}
"$wine_root/bin/wine" reg add 'HKLM\Software\Khronos\OpenXR\1' /v ActiveRuntime /d "Z:$(echo "$out/runtime.json" | tr / '\\')" /f > /dev/null 2>&1
oclog="$WINEPREFIX/drive_c/users/$(id -un)/AppData/Local/OpenComposite/logs/opencomposite.log"
t=/user/hand/right/input/a/click
for ((ms = 200; ms < 60000; ms += 400)); do presses="${presses:+$presses,}$t@$ms-$((ms + 200))"; done
fail=0
for way in reattach restart; do # as in run.sh: the inputs on the running session (PS5XR), and OpenComposite's own restart
    rm -f "$oclog"
    GVR_STUB_PRESS="$presses" GVR_STUB_PROFILE=1 GVR_STUB_WINEOPENXR=1 GVR_STUB_REATTACH=$([ $way = reattach ] && echo 1 || echo 0) \
        GVR_STUB_LOG="Z:$out/stub.log" WINEDLLOVERRIDES="d3d11,d3d10core=n,b" \
        timeout 120 "$wine_root/bin/wine" client.exe > client.txt 2> wine.txt || true
    "$wine_root/bin/wineserver" -k 2> /dev/null || true
    echo "== Skyrim VR Tools, $way"
    tr -d '\r' < client.txt | grep -E "^CHECK|^CLIENT" || { echo "no client output"; tail -20 wine.txt; }
    grep -q "^CLIENT PASS" client.txt || fail=1
    if grep -q "oovr_abort_raw_va" "$oclog" 2> /dev/null; then echo "CHECK FAIL OpenComposite aborted"; tail -5 "$oclog"; fail=1; fi
done
[ $fail = 0 ] && echo "SKYRIMVRTOOLS PASS" || echo "SKYRIMVRTOOLS FAIL"
exit $fail
