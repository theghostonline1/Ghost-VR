#!/usr/bin/env bash
# Builds wineopenxr.dll (x86_64 PE) with Homebrew mingw-w64 and marks it a
# Wine builtin ("Wine builtin DLL" at 0x40), so Wine loads its Unix side.
#
#   build_pe.sh <out dir>
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pcvr=$(cd -- "$here/.." && pwd)
ps5xr=${PS5XR_ROOT:-$( [ -d "$pcvr/ps5xr" ] && echo "$pcvr/ps5xr" || echo "$pcvr/../ps5xr" )}
out=$1
mkdir -p "$out"
x86_64-w64-mingw32-gcc -O2 -s -shared -Wall -Wno-unused-function -std=gnu11 \
    -I"$here" -I"$here/pe" -I"$here/include" \
    -I"$ps5xr/third_party/openxr/include" -I"${RADV_INCLUDE:-$pcvr/refs/Vulkan-Headers/include}" \
    -o "$out/wineopenxr.dll" "$here/pe/wineopenxr.c" -ldxgi -ldxguid -luuid \
    -static-libgcc -Wl,--enable-stdcall-fixup
python3 - "$out/wineopenxr.dll" <<'PY'
import struct, sys
path = sys.argv[1]
data = bytearray(open(path, 'rb').read())
lfanew = struct.unpack_from('<I', data, 0x3c)[0]
sig = b'Wine builtin DLL\0'
assert lfanew >= 0x40 + len(sig), hex(lfanew)
data[0x40:0x40 + len(sig)] = sig
open(path, 'wb').write(data)
print('builtin signature at 0x40, PE header at', hex(lfanew))
PY
x86_64-w64-mingw32-objdump -p "$out/wineopenxr.dll" | grep -E "DLL Name|^\s+\[ *[0-9]+\] " | head -40
