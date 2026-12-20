#!/usr/bin/env bash
# A game that starts VR, ends it and starts it again: wineopenxr.dll freed in between (test/unload_test.c, under Wine, D3D11
# by DXVK), 64- and 32-bit.
#   GVR_WINE, WINEPREFIX, GVR_DXVK  as tests/oc/run.sh
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
pcvr=$(cd -- "$here/.." && pwd)
ps5xr=${PS5XR_ROOT:-$( [ -d "$pcvr/ps5xr" ] && echo "$pcvr/ps5xr" || echo "$pcvr/../ps5xr" )}
wine_root=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}
dxvk=${GVR_DXVK:-$HOME/.local/opt/dxvk-macOS-1.10.3/dxvk-macOS-async-v1.10.3-20230507-repack/x64}
export WINEPREFIX=${WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix}
out=${UNLOAD_TEST_OUT:-${TMPDIR:-/tmp}/gvr-unload-test}
for arch in x86_64:x64 i686:x32; do
    dir=$out/${arch#*:}
    mkdir -p "$dir"
    cc=("${arch%:*}-w64-mingw32-gcc" -O1 -Wall -Wno-unused-function -Wno-cast-function-type -std=gnu11 -I"$here" -I"$here/pe" -I"$here/include"
        -I"$ps5xr/third_party/openxr/include" -I"${RADV_INCLUDE:-$pcvr/refs/Vulkan-Headers/include}")
    "${cc[@]}" -DRUNTIME -shared -o "$dir/unload_rt.dll" "$here/test/unload_test.c" -ldxgi -ldxguid -luuid -static-libgcc -Wl,--enable-stdcall-fixup,--kill-at
    "${cc[@]}" -o "$dir/unload_test.exe" "$here/test/unload_test.c" -ld3d11 -ldxguid -luuid -static-libgcc
    cp "$(dirname "$dxvk")/${arch#*:}/d3d11.dll" "$(dirname "$dxvk")/${arch#*:}/d3d10core.dll" "$dir/"
    (cd "$dir" && WINEDEBUG=-all DXVK_LOG_LEVEL=none WINEDLLOVERRIDES="d3d11,d3d10core=n,b" timeout 120 "$wine_root/bin/wine" unload_test.exe 2>/dev/null | tr -d '\r')
done
