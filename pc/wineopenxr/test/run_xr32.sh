#!/usr/bin/env bash
# The 32-bit wineopenxr.dll's conversion on the Mac (test/xr32_test.c under Wine's WoW64). Prints XR32 TEST PASS.
#   GVR_WINE  Wine's Resources/wine folder (as tests/oc/run.sh)
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
pcvr=$(cd -- "$here/.." && pwd)
ps5xr=${PS5XR_ROOT:-$( [ -d "$pcvr/ps5xr" ] && echo "$pcvr/ps5xr" || echo "$pcvr/../ps5xr" )}
wine_root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}
out=${XR32_TEST_OUT:-${TMPDIR:-/tmp}/gvr-xr32-test}
mkdir -p "$out"
i686-w64-mingw32-gcc -O1 -Wall -Wno-unused-function -std=gnu11 -I"$here" -I"$here/pe" -I"$here/include" \
    -I"$ps5xr/third_party/openxr/include" -I"${RADV_INCLUDE:-$pcvr/refs/Vulkan-Headers/include}" \
    -o "$out/xr32_test.exe" "$here/test/xr32_test.c" -ldxgi -ldxguid -luuid -static-libgcc
cd "$out"
WINEDEBUG=-all timeout 120 "$wine_root/bin/wine" xr32_test.exe | tr -d '\r'
