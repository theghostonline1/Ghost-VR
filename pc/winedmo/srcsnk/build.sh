#!/bin/sh
# SPDX-License-Identifier: LGPL-2.1-or-later
# Wine 490f6d5's media sources (dlls/mfsrcsnk, mfmp4srcsnk, mfasfsrcsnk; LGPL) with one change, marked Ghost VR in
# media_source.c: a read names the stream that waits. Each goes over the same file in the runtime's
# lib/wine/x86_64-windows (all kits ship the same three), next to pc/winedmo's winedmo.dll.
#
#   build.sh <out dir> <winedmo's out dir>
set -eu
here=$(cd -- "$(dirname -- "$0")" && pwd)
out=$1 dmo=$2
work=$out/srcsnk-obj
mkdir -p "$work"
x86_64-w64-mingw32-dlltool -k -D winedmo.dll -d "$here/../winedmo.def" -l "$work/libwinedmo.a"
one() {
    name=$1; shift
    (cd "$here" && x86_64-w64-mingw32-windres -O coff "$name.rc" "$work/$name.res")
    files=
    for c in "$@"; do files="$files $here/$c"; done
    # shellcheck disable=SC2086
    x86_64-w64-mingw32-gcc -O2 -s -shared -std=gnu11 -include "$here/shim/compat.h" -D_WIN32_WINNT=0x0a00 -fno-strict-aliasing \
        -Wall -Wno-unused-function -Wno-unknown-pragmas -Wno-unused-const-variable \
        -I"$work" -I"$here/shim" -I"$here/../shim" -I"$here/../src" -I"$here" \
        -ffile-prefix-map="$here/"= -ffile-prefix-map="$out/"= \
        -o "$out/$name.dll" $files "$here/register.c" "$here/../src/log.c" "$work/$name.res" "$here/$name.def" \
        "$work/libwinedmo.a" -lmfplat -lmfuuid -luuid -lole32 -ladvapi32 -lntdll -static-libgcc -static \
        -Wl,--enable-stdcall-fixup
}
one mfmp4srcsnk media_sink.c media_source.c mfmp4srcsnk.c
one mfasfsrcsnk media_source.c mfasfsrcsnk.c
one mfsrcsnk factory.c media_sink.c media_source.c wave.c
python3 - "$out" <<'PY'
import struct, sys
for name in ('mfmp4srcsnk', 'mfasfsrcsnk', 'mfsrcsnk'):
    path = '%s/%s.dll' % (sys.argv[1], name)
    data = bytearray(open(path, 'rb').read())
    lfanew = struct.unpack_from('<I', data, 0x3c)[0]
    sig = b'Wine builtin DLL\0'
    assert lfanew >= 0x40 + len(sig), hex(lfanew)
    data[0x40:0x40 + len(sig)] = sig
    # -Wb,--prefer-native, as Wine builds these
    struct.pack_into('<H', data, lfanew + 24 + 70, struct.unpack_from('<H', data, lfanew + 24 + 70)[0] | 0x10)
    open(path, 'wb').write(data)
    print(name + '.dll', len(data), 'bytes')
PY
