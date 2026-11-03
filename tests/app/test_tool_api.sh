#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's api: what a Windows program draws with, from its import table, over small PE files built here.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-api.XXXXXX")
trap 'rm -rf "$work"' EXIT
cc -std=gnu11 -O2 -I"$repo/engine/third_party" -w "$repo/engine/gv_tool.c" -o "$work/gv-tool"

python3 -I - "$work" <<'PY'
import struct, sys
def pe(path, dlls):
    # One section at file offset and RVA 0x1000: the import descriptors, then the names.
    table = bytearray((len(dlls) + 1) * 20)
    names = bytearray()
    for i, dll in enumerate(dlls):
        struct.pack_into('<I', table, i * 20 + 12, 0x1000 + (len(dlls) + 1) * 20 + len(names))
        names += dll.encode() + b'\0'
    body = bytes(table) + bytes(names)
    optional = bytearray(240)
    struct.pack_into('<H', optional, 0, 0x20b)
    struct.pack_into('<II', optional, 112 + 8, 0x1000, len(table))
    section = b'.idata\0\0' + struct.pack('<IIII', len(body), 0x1000, len(body), 0x1000) + bytes(16)
    head = b'MZ' + bytes(58) + struct.pack('<I', 64) + b'PE\0\0' + struct.pack('<HHIIIHH', 0x8664, 1, 0, 0, 0, 240, 0x22) + bytes(optional) + section
    open(path, 'wb').write(head.ljust(0x1000, b'\0') + body)
w = sys.argv[1]
pe(w + '/gl.exe', ['KERNEL32.dll', 'OPENGL32.dll', 'openvr_api.dll'])
pe(w + '/dx.exe', ['KERNEL32.dll', 'd3d11.dll', 'dxgi.dll'])
pe(w + '/both.exe', ['opengl32.dll', 'D3D11.dll'])
pe(w + '/compiler.exe', ['OPENGL32.dll', 'D3DCOMPILER_47.dll'])
pe(w + '/neither.exe', ['KERNEL32.dll', 'UnityPlayer.dll'])
open(w + '/not.exe', 'wb').write(b'not a program' * 100)
PY

check() {
  out=$(printf 'GVT1\napi\npath=%s\n\n' "$work/$1" | "$work/gv-tool" || true)
  if [[ $out == *"$2"* ]]; then echo "ok   $1"; else echo "FAIL $1: $out"; exit 1; fi
}
check gl.exe '"opengl":true,"direct3d":false'
check dx.exe '"opengl":false,"direct3d":true'
check both.exe '"opengl":true,"direct3d":true'
check compiler.exe '"opengl":true,"direct3d":false'
check gl.exe '"machine":'
check neither.exe '"opengl":false,"direct3d":false'
check not.exe "isn't a Windows program"
echo "tool api: all passed"
