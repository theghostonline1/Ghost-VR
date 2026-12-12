#!/usr/bin/env bash
# Builds the 32-bit wineopenxr.dll (i386 PE, a Wine builtin) for 32-bit games under prospero-win's WoW64: the same
# wineopenxr.c, with every call to PS5XR (x86-64) through gen_xr32.py's conversion (pe/xr32.gen.c).
#
#   build_pe32.sh <out dir>
#
#   XR_XML   the OpenXR registry of PS5XR's headers' version (1.1.43): when given, pe/xr32.gen.c and
#            test/xr32_layout.gen.c are written again from it; otherwise the committed ones are used
#            default: ../../pcvr/dl/openxr-registry-1.1.43/xr.xml if it is there
# First checks the layouts: every 64-bit mirror against the real x86-64 structure (offsets, size), and every
# structure the conversion takes as the same on both against an i386 and an x86-64 build of it.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pcvr=$(cd -- "$here/.." && pwd)
ps5xr=${PS5XR_ROOT:-$( [ -d "$pcvr/ps5xr" ] && echo "$pcvr/ps5xr" || echo "$pcvr/../ps5xr" )}
out=$1
mkdir -p "$out"
xml=${XR_XML:-$pcvr/../../pcvr/dl/openxr-registry-1.1.43/xr.xml}
if [ -f "$xml" ]; then python3 "$here/gen_xr32.py" "$xml" "$here/pe/xr32.gen.c" "$here/test/xr32_layout.gen.c"; fi
inc=(-I"$ps5xr/third_party/openxr/include" -I"${RADV_INCLUDE:-$pcvr/refs/Vulkan-Headers/include}")

lay="$out/xr32_layout.c"
{ cat <<'C'
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#define VK_USE_PLATFORM_WIN32_KHR
#include <vulkan/vulkan.h>
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#define XR_USE_GRAPHICS_API_D3D12
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
C
  echo '#ifdef XR32_MIRRORS'; sed -n '/^struct Xr.*64 {/,/^};/p' "$here/pe/xr32.gen.c"; echo '#endif'
  cat "$here/test/xr32_layout.gen.c"; } > "$lay"
x86_64-w64-mingw32-gcc -std=gnu11 -c -DXR32_MIRRORS "${inc[@]}" -o "$out/xr32_mirrors.o" "$lay"
x86_64-w64-mingw32-gcc -std=gnu11 -c "${inc[@]}" -o "$out/xr32_plain64.o" "$lay"
i686-w64-mingw32-gcc -std=gnu11 -c "${inc[@]}" -o "$out/xr32_plain32.o" "$lay"
x86_64-w64-mingw32-nm -S "$out/xr32_plain64.o" | awk '{print $NF, $2}' | sort > "$out/xr32_plain64.txt"
i686-w64-mingw32-nm -S "$out/xr32_plain32.o" | awk '{n = $NF; sub(/^_/, "", n); print n, $2}' | sort > "$out/xr32_plain32.txt"
if ! cmp -s "$out/xr32_plain64.txt" "$out/xr32_plain32.txt"; then
    echo "xr32: a structure taken as the same on i386 and x86-64 is not:" >&2
    diff "$out/xr32_plain64.txt" "$out/xr32_plain32.txt" | head >&2
    exit 1
fi
echo "xr32 layouts: $(grep -c '^C(' "$here/test/xr32_layout.gen.c") mirror checks, $(wc -l < "$out/xr32_plain32.txt" | tr -d ' ') plain sizes and offsets alike"

# --kill-at: the loader asks for xrNegotiateLoaderRuntimeInterface, not its stdcall name
i686-w64-mingw32-gcc -O2 -s -shared -Wall -Wno-unused-function -std=gnu11 \
    -I"$here" -I"$here/pe" -I"$here/include" "${inc[@]}" \
    -o "$out/wineopenxr.dll" "$here/pe/wineopenxr.c" -ldxgi -ldxguid -luuid \
    -static-libgcc -Wl,--enable-stdcall-fixup,--kill-at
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
i686-w64-mingw32-objdump -p "$out/wineopenxr.dll" | grep -E "^\s+\[ *[0-9]+\] " | head
