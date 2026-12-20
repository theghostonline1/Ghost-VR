#!/bin/sh
# SPDX-License-Identifier: LGPL-2.1-or-later
# Builds winedmo.dll (x86_64 PE) as one module: Wine 490f6d5's dlls/winedmo (src/, LGPL, Ghost VR's changes
# under WINEDMO_PE) with its "Unix" side in the same DLL (src/pe_unixlib.c) on a static mingw FFmpeg that
# decodes as well as demuxes (ffmpeg-configure.sh, refs/ffmpeg/install-mingw-dmo). prospero-win's kits ship
# Wine's winedmo.dll without its winedmo.so, so no Media Foundation movie ever played on the console.
# The file goes over the runtime's lib/wine/x86_64-windows/winedmo.dll, marked a Wine builtin.
#
#   build.sh [out dir]          default out/
set -eu
here=$(cd -- "$(dirname -- "$0")" && pwd)
ff=${FFMPEG_MINGW_DMO:-$here/../refs/ffmpeg/install-mingw-dmo}
out=${1:-$here/out}
mkdir -p "$out"
x86_64-w64-mingw32-gcc -O2 -s -shared -std=gnu11 -DWINEDMO_PE -DCOBJMACROS -D_WIN32_WINNT=0x0a00 \
    -Wall -Wno-unused-function -Wno-missing-braces -Wno-unknown-pragmas \
    -I"$here/shim" -I"$here/src" -I"$ff/include" \
    -ffile-prefix-map="$here/"= -ffile-prefix-map="$ff/"=ffmpeg/ \
    -o "$out/winedmo.dll" "$here/src/main.c" "$here/src/pe_unixlib.c" "$here/src/log.c" "$here/src/unix_demuxer.c" \
    "$here/src/unix_media_type.c" "$here/winedmo.def" \
    -L"$ff/lib" -lavformat -lavcodec -lswscale -lswresample -lavutil \
    -lmfuuid -lstrmiids -luuid -lole32 -lbcrypt -lntdll -lm -static-libgcc -static \
    -Wl,--enable-stdcall-fixup
python3 - "$out/winedmo.dll" <<'PY'
import struct, sys
path = sys.argv[1]
data = bytearray(open(path, 'rb').read())
lfanew = struct.unpack_from('<I', data, 0x3c)[0]
sig = b'Wine builtin DLL\0'
assert lfanew >= 0x40 + len(sig), hex(lfanew)
data[0x40:0x40 + len(sig)] = sig
open(path, 'wb').write(data)
print('winedmo.dll', len(data), 'bytes, builtin signature at 0x40')
PY
x86_64-w64-mingw32-objdump -p "$out/winedmo.dll" | grep -E "DLL Name" | sort -u
