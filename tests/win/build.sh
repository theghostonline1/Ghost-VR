#!/usr/bin/env bash
# The upscaler's test for Windows or Wine (tests/win/test_upscale.c), its mock runtime and its stand-in upscalers, laid out as
# a game folder: build.sh <out dir>. `shaders` as the second word makes shaders_dxbc.h anew (vkd3d-compiler).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
out=$1
mkdir -p "$out"
if [ "${2:-}" = shaders ]; then
    compiler=${VKD3D_COMPILER:-$(command -v vkd3d-compiler || echo "$HOME/Developer/ext-ref/vkd3d/vkd3d-2.2/build/vkd3d-compiler")}
    for s in scene stand qssr_stand; do
        "$compiler" -x hlsl -b dxbc-tpf -p cs_5_0 -e main -o "$out/$s.dxbc" "$here/$s.hlsl"
    done
    python3 - "$out" "$here" > "$here/shaders_dxbc.h" <<'PY'
import hashlib, sys
here = sys.argv[2]
h = hashlib.sha256(b''.join(open('%s/%s.hlsl' % (here, s), 'rb').read() for s in ('scene', 'stand', 'qssr_stand')))
print('/* Made by build.sh from scene.hlsl, stand.hlsl and qssr_stand.hlsl: do not edit. Sources: sha256 %s */' % h.hexdigest())
for s in ('scene', 'stand', 'qssr_stand'):
    d = open('%s/%s.dxbc' % (sys.argv[1], s), 'rb').read()
    print('static const unsigned char %s_dxbc[%d] = {' % (s, len(d)))
    for i in range(0, len(d), 24):
        print('    ' + ','.join(str(b) for b in d[i:i + 24]) + ',')
    print('};')
PY
fi
vulkan=${RADV_INCLUDE:-$root/pc/refs/Vulkan-Headers/include}
cc=(x86_64-w64-mingw32-gcc -O2 -s -std=gnu2x -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-function -Wno-unused-const-variable
    -I"$here" -I"$root/core" -I"$root/pc/upscale" -static-libgcc)
"${cc[@]}" -o "$out/test_upscale.exe" "$here/test_upscale.c" -ld3d12 -ldxgi -luuid &
"${cc[@]}" -shared -I"$vulkan" -o "$out/wineopenxr.dll" "$here/mock_runtime.c" -luuid &
"${cc[@]}" -shared -o "$out/stand_in.dll" "$here/stand_in.c" -luuid &
bash "$root/pc/upscale/build.sh" "$out/light" &
VULKAN_DLL=wineopenxr.dll bash "$root/pc/upscale/build.sh" "$out/console" & # its QSSR half meets the mock's Vulkan
for j in $(jobs -p); do wait "$j"; done  # bash: one failure fails the build
mkdir -p "$out/stand/fsr4" "$out/stand/fsr3" "$out/console/fsr4" "$out/dx11/up/qssr"
# QSSR for DirectX 11 (gvr_xess.c) with a game and a console of its own, on a real DXVK that run.sh puts beside it
"${cc[@]}" -o "$out/dx11/test_xess.exe" "$here/test_xess.c" -ld3d11 -luuid
"${cc[@]}" -shared -msse4.1 -DMOCK_XESS -o "$out/dx11/wineopenxr.dll" "$here/mock_runtime.c" -luuid
mv "$out/light/qssr/gvr_xess.dll" "$out/dx11/up/qssr/"
echo "not Sony's" > "$out/dx11/up/qssr/libScePsmlMfsr2b.prx"
rm -r "$out/light/qssr"
echo "not Sony's" > "$out/console/qssr/libScePsmlMfsr2b.prx"
cp "$out/stand_in.dll" "$out/console/fsr4/gvr_fsr4.dll"
cp "$out/light/amd_fidelityfx_upscaler_dx12.dll" "$out/stand/"
cp "$out/stand_in.dll" "$out/stand/fsr4/gvr_fsr4.dll"
cp "$out/stand_in.dll" "$out/stand/fsr3/gvr_fsr3.dll"
rm "$out/stand_in.dll"
