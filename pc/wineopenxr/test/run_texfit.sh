#!/usr/bin/env bash
# pe/texfit.h on a real Direct3D 11 (DXVK under the Mac's Wine), 64- and 32-bit: test/texfit_test.c.
#   GVR_WINE, WINEPREFIX, GVR_DXVK  as tests/oc/run.sh
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
wine_root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
dxvk=${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}
out=${TEXFIT_TEST_OUT:-${TMPDIR:-/tmp}/gvr-texfit-test}
for arch in x86_64:x64 i686:x32; do
    dir=$out/${arch#*:}
    mkdir -p "$dir"
    "${arch%:*}-w64-mingw32-gcc" -O1 -Wall -Wno-missing-braces -std=gnu11 -I"$here/pe" -o "$dir/texfit_test.exe" \
        "$here/test/texfit_test.c" -ld3d11 -ld3dcompiler -ldxguid -luuid -static-libgcc
    cp "$(dirname "$dxvk")/${arch#*:}/d3d11.dll" "$(dirname "$dxvk")/${arch#*:}/d3d10core.dll" "$dir/"
    (cd "$dir" && WINEDEBUG=-all DXVK_LOG_LEVEL=none WINEDLLOVERRIDES="d3d11,d3d10core=n,b" timeout 120 "$wine_root/bin/wine" texfit_test.exe 2>/dev/null | tr -d '\r')
done
