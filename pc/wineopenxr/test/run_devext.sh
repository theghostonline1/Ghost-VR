#!/usr/bin/env bash
# A game's Vulkan device the GPU refuses (test/devext_test.c, Gorilla Tag /gvr 704): wineopenxr.c built in, under Wine.
#   GVR_WINE, WINEPREFIX  as tests/oc/run.sh
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
pcvr=$(cd -- "$here/.." && pwd)
ps5xr=${PS5XR_ROOT:-$( [ -d "$pcvr/ps5xr" ] && echo "$pcvr/ps5xr" || echo "$pcvr/../ps5xr" )}
wine_root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}
out=${DEVEXT_TEST_OUT:-${TMPDIR:-/tmp}/gvr-devext-test}
mkdir -p "$out"
x86_64-w64-mingw32-gcc -O1 -Wall -Wno-unused-function -std=gnu11 -I"$here" -I"$here/pe" -I"$here/include" \
    -I"$ps5xr/third_party/openxr/include" -I"${RADV_INCLUDE:-$pcvr/refs/Vulkan-Headers/include}" \
    -o "$out/devext_test.exe" "$here/test/devext_test.c" -ldxgi -ldxguid -luuid -static-libgcc
cd "$out"
WINEDEBUG=-all timeout 120 "$wine_root/bin/wine" devext_test.exe | tr -d '\r'
