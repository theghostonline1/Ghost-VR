#!/usr/bin/env bash
# A fault the game's own handler catches (test/fault_test.c, G-Rebels 712): wineopenxr.c built in, under Wine, 64-bit.
#   GVR_WINE, WINEPREFIX  as tests/oc/run.sh
#   WOX_OLD=<commit>      builds the test over that commit's wineopenxr.c instead (to see it fail before the change)
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
pcvr=$(cd -- "$here/.." && pwd)
root=$(cd -- "$pcvr/.." && pwd)
ps5xr=${PS5XR_ROOT:-$( [ -d "$pcvr/ps5xr" ] && echo "$pcvr/ps5xr" || echo "$pcvr/../ps5xr" )}
wine_root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}
out=${FAULT_TEST_OUT:-${TMPDIR:-/tmp}/gvr-fault-test}
mkdir -p "$out"
src=()
if [ -n "${WOX_OLD:-}" ]; then
    rm -rf "$out/old" && mkdir -p "$out/old/pe"
    for f in $(git -C "$root" ls-tree --name-only "$WOX_OLD" pc/wineopenxr/pe/); do
        git -C "$root" show "$WOX_OLD:$f" >"$out/old/pe/$(basename "$f")"
    done
    git -C "$root" show "$WOX_OLD:pc/wineopenxr/bridge_abi.h" >"$out/old/bridge_abi.h"
    src=(-I"$out/old" -I"$out/old/pe" "-DWOX_SOURCE=\"$out/old/pe/wineopenxr.c\"")
fi
x86_64-w64-mingw32-gcc -O1 -Wall -Wno-unused-function -std=gnu11 "${src[@]}" -I"$here" -I"$here/pe" -I"$here/include" \
    -I"$root/core" -I"$ps5xr/third_party/openxr/include" -I"${RADV_INCLUDE:-$pcvr/refs/Vulkan-Headers/include}" \
    -o "$out/fault_test.exe" "$here/test/fault_test.c" -ldxgi -ldxguid -luuid -static-libgcc
cd "$out"
WINEDEBUG=-all timeout 120 "$wine_root/bin/wine" fault_test.exe | tr -d '\r'
