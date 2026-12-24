#!/usr/bin/env bash
# Our REFramework plugin (pc/refw/gvr_window.c) under Wine on the Mac, with Wine's own D3D12 over MoltenVK and a real
# swap chain, played the way REFramework plays it (test_gvr_window.c; a stand-in wineopenxr.dll answers gvrWindow).
#
#   tests/refw/run.sh            exit 77 when there is no D3D12 swap chain here
#
#   GVR_WINE      Wine's Resources/wine folder   default: ~/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine
#   WINEPREFIX    default: ~/.local/opt/wine-11.0_1/prefix
#   REFW_TEST_OUT build/run folder               default: $TMPDIR/gvr-refw-test
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
wine_root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}
out=${REFW_TEST_OUT:-${TMPDIR:-/tmp}/gvr-refw-test}
mkdir -p "$out"
rm -f "$out"/*.dll "$out"/*.exe
bash "$root/pc/refw/build.sh" "$out"
cc=x86_64-w64-mingw32-gcc
$cc -O1 -std=gnu11 -Wall -Werror -shared -o "$out/wineopenxr.dll" "$here/stub_wineopenxr.c" -Wl,--kill-at
$cc -O1 -std=gnu11 -Wall -Werror -DWIDL_C_INLINE_WRAPPERS -I"$root/core" -o "$out/test_gvr_window.exe" "$here/test_gvr_window.c" \
    -ld3d12 -ldxgi -ldxguid -luuid -static-libgcc
cd "$out"
WINEDEBUG=-all MVK_CONFIG_LOG_LEVEL=0 "$wine_root/bin/wine" test_gvr_window.exe gvr_window.dll 2>&1 | grep -v '^\[mvk\|^	' | tr -d '\r'
exit "${PIPESTATUS[0]}"
