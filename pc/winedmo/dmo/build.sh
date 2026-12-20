#!/bin/sh
# SPDX-License-Identifier: LGPL-2.1-or-later
# Wine 490f6d5's audio resampler (dlls/resampledmo, LGPL) with upstream Wine's 91fabe0d, which prospero-win has since kit
# 0.47 (its patch 1067): sound from 48 kHz to 48 kHz keeps its times. They were lost, as the product of both rates didn't
# fit in an int, and a movie whose 48 kHz sound only changes its channels or sample size failed: Unity's "WindowsVideoMedia
# error 0xc00d36c8 ... Timestamp is not set for the sample" (Tin Can VR 624, Vertigo Remastered 566, Blade and Sorcery 591).
# Linked with the same mingw FFmpeg as ../build.sh. It goes over the same file in the runtime's lib/wine/x86_64-windows.
#
#   build.sh <out dir>
set -eu
here=$(cd -- "$(dirname -- "$0")" && pwd)
ff=${FFMPEG_MINGW_DMO:-$here/../../refs/ffmpeg/install-mingw-dmo}
out=$1
work=$out/dmo-obj
mkdir -p "$work"
# Wine's DllRegisterServer calls winecrt0's __wine_register_resources: srcsnk's register.c does the same
x86_64-w64-mingw32-gcc -O2 -std=gnu11 -DDllRegisterServer=__wine_register_resources -DDllUnregisterServer=__wine_unregister_resources \
    -ffile-prefix-map="$here/"= -c -o "$work/register.o" "$here/../srcsnk/register.c"
(cd "$here" && x86_64-w64-mingw32-windres -O coff resampledmo.rc "$work/resampledmo.res")
x86_64-w64-mingw32-gcc -O2 -s -shared -std=gnu11 -include "$here/compat.h" -D_WIN32_WINNT=0x0a00 -fno-strict-aliasing \
    -Wall -Wno-unused-function -Wno-unknown-pragmas -Wno-unused-const-variable -Wno-missing-braces \
    -I"$here/../srcsnk/shim" -I"$here/../shim" -I"$ff/include" \
    -ffile-prefix-map="$here/"= -ffile-prefix-map="$out/"= -ffile-prefix-map="$ff/"=ffmpeg/ \
    -o "$out/resampledmo.dll" "$here/resampledmo.c" "$here/resampler.c" "$here/unload.c" "$here/../src/log.c" \
    "$work/register.o" "$work/resampledmo.res" "$here/resampledmo.def" \
    -L"$ff/lib" -lswresample -lavutil -lmfplat -lmsdmo -lmfuuid -ldmoguids -lstrmiids -lwmcodecdspuuid -luuid \
    -lole32 -ladvapi32 -lbcrypt -lntdll -lm -static-libgcc -static -Wl,--enable-stdcall-fixup
python3 - "$out/resampledmo.dll" <<'PY'
import re, struct, sys
path = sys.argv[1]
data = bytearray(open(path, 'rb').read())
lfanew = struct.unpack_from('<I', data, 0x3c)[0]
sig = b'Wine builtin DLL\0'
assert lfanew >= 0x40 + len(sig), hex(lfanew)
data[0x40:0x40 + len(sig)] = sig
# FFmpeg keeps the line it was configured with, the folders of the machine that built it included: nothing reads it here
for line in re.finditer(rb'--prefix=[^\0]+', bytes(data)):
    data[line.start():line.end()] = bytes(line.end() - line.start())
assert b'/Users/' not in data and b'/home/' not in data
open(path, 'wb').write(data)
print('resampledmo.dll', len(data), 'bytes')
PY
