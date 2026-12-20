#!/usr/bin/env bash
# An OpenGL game on wineopenxr.dll, on the Mac (test/gl_test.c under Wine, D3D11 by DXVK). Prints GL TEST PASS.
#   GVR_WINE, WINEPREFIX, GVR_DXVK  as tests/oc/run.sh
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
pcvr=$(cd -- "$here/.." && pwd)
ps5xr=${PS5XR_ROOT:-$( [ -d "$pcvr/ps5xr" ] && echo "$pcvr/ps5xr" || echo "$pcvr/../ps5xr" )}
wine_root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
dxvk=${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}
out=${GL_TEST_OUT:-${TMPDIR:-/tmp}/gvr-gl-test}
mkdir -p "$out"
x86_64-w64-mingw32-gcc -O1 -Wall -Wno-unused-function -Wno-cast-function-type -std=gnu11 -I"$here" -I"$here/pe" -I"$here/include" \
    -I"$ps5xr/third_party/openxr/include" -I"${RADV_INCLUDE:-$pcvr/refs/Vulkan-Headers/include}" \
    -o "$out/gl_test.exe" "$here/test/gl_test.c" -lgdi32 -ldxgi -ldxguid -luuid -static-libgcc
cp "$dxvk/d3d11.dll" "$dxvk/d3d10core.dll" "$out/"
cd "$out"
WINEDEBUG=-all WINEDLLOVERRIDES="d3d11,d3d10core=n,b" timeout 120 "$wine_root/bin/wine" gl_test.exe | tr -d '\r'
