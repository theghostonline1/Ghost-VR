#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's api: what a Windows program draws with, from its import table, over small PE files built here.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-api.XXXXXX")
trap 'rm -rf "$work"' EXIT
"$repo/engine/build_tool.sh" mac >/dev/null && cp "$repo/engine/out/gv-tool" "$work/gv-tool"

python3 -I - "$work" <<'PY'
import struct, sys
def pe(path, dlls, extra=None):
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
    # a second, empty section by name (SteamStub's .bind)
    more = (extra.encode().ljust(8, b'\0') + bytes(32)) if extra else b''
    head = b'MZ' + bytes(58) + struct.pack('<I', 64) + b'PE\0\0' + struct.pack('<HHIIIHH', 0x8664, 2 if extra else 1, 0, 0, 0, 240, 0x22) + bytes(optional) + section + more
    open(path, 'wb').write(head.ljust(0x1000, b'\0') + body)
w = sys.argv[1]
pe(w + '/gl.exe', ['KERNEL32.dll', 'OPENGL32.dll', 'openvr_api.dll'])
pe(w + '/dx.exe', ['KERNEL32.dll', 'd3d11.dll', 'dxgi.dll'])
pe(w + '/both.exe', ['opengl32.dll', 'D3D11.dll'])
pe(w + '/compiler.exe', ['OPENGL32.dll', 'D3DCOMPILER_47.dll'])
pe(w + '/neither.exe', ['KERNEL32.dll', 'UnityPlayer.dll'])
pe(w + '/wrapped.exe', ['KERNEL32.dll', 'd3d11.dll'], '.bind')
pe(w + '/binder.exe', ['KERNEL32.dll'], '.binder')
# VRChat 705: Steam's entry launch.exe is a .NET program (its one import, mscoree.dll's _CorExeMain)
pe(w + '/launch.exe', ['mscoree.dll'])
open(w + '/not.exe', 'wb').write(b'not a program' * 100)
def boot(path, strings):
    # Unreal's bootstrap: RCDATA 201 (the program) and 202 (its arguments), UTF-16, in .rsrc at RVA 0x1000
    def directory(entries):
        return struct.pack('<IIHHHH', 0, 0, 0, 0, 0, len(entries)) + b''.join(struct.pack('<II', a, b) for a, b in entries)
    ids = sorted(strings)
    root_size, type_size, name_size = 16 + 8, 16 + 8 * len(ids), 16 + 8
    type_at = root_size
    names_at = type_at + type_size
    data_at = names_at + name_size * len(ids)
    text_at = data_at + 16 * len(ids)
    texts, offsets = b'', []
    for i in ids:
        offsets.append(text_at + len(texts))
        texts += strings[i].encode('utf-16-le') + b'\0\0'
    body = directory([(10, 0x80000000 | type_at)])
    body += directory([(i, 0x80000000 | (names_at + k * name_size)) for k, i in enumerate(ids)])
    for k, i in enumerate(ids):
        body += directory([(1033, data_at + k * 16)])
    for k, i in enumerate(ids):
        body += struct.pack('<IIII', 0x1000 + offsets[k], len(strings[i].encode('utf-16-le')) + 2, 0, 0)
    body += texts
    optional = bytearray(240)
    struct.pack_into('<H', optional, 0, 0x20b)
    struct.pack_into('<II', optional, 112 + 16, 0x1000, len(body))
    section = b'.rsrc\0\0\0' + struct.pack('<IIII', len(body), 0x1000, len(body), 0x1000) + bytes(16)
    head = b'MZ' + bytes(58) + struct.pack('<I', 64) + b'PE\0\0' + struct.pack('<HHIIIHH', 0x8664, 1, 0, 0, 0, 240, 0x22) + bytes(optional) + section
    open(path, 'wb').write(head.ljust(0x1000, b'\0') + body)
boot(w + '/ZiggyGame.exe', {201: 'Ziggy\\Binaries\\Win64\\ZiggyGame-Win64-Shipping.exe', 202: 'Ziggy -some "arg"'})
boot(w + '/Plain.exe', {})
PY

check() {
  out=$(printf 'GVT1\napi\npath=%s\n\n' "$work/$1" | "$work/gv-tool" || true)
  if [[ $out == *"$2"* ]]; then echo "ok   $1"; else echo "FAIL $1: $out"; exit 1; fi
}
check gl.exe '"opengl":true,"direct3d":false,"openvr":true'
# Fallout 4 VR 207: OpenVR linked in by name, found from the import table when no openvr_api.dll is beside it
check dx.exe '"openvr":false'
check dx.exe '"opengl":false,"direct3d":true'
check both.exe '"opengl":true,"direct3d":true'
check compiler.exe '"opengl":true,"direct3d":false'
check gl.exe '"machine":'
check neither.exe '"opengl":false,"direct3d":false'
# a .bind section alone, the entry point the program's own (RE2, Stray as Steam ships them): not the
# wrapper; an active stub (entry point in .bind) is checked in test_tool_unbind.sh
check wrapped.exe '"steamstub":false,"bind":true,"stub":"none"'
check dx.exe '"steamstub":false'
check binder.exe '"steamstub":false'
check not.exe "isn't a Windows program"
# Unreal's bootstrap names the program it starts and its arguments (Ziggy's Cosmic Adventures 546/553/559)
check ZiggyGame.exe '"boot_exe":"Ziggy/Binaries/Win64/ZiggyGame-Win64-Shipping.exe","boot_args":"Ziggy -some ?arg?"'
check Plain.exe '"boot_exe":"","boot_args":""'
check gl.exe '"boot_exe":""'
check launch.exe '"dotnet":true}'
check neither.exe '"dotnet":false}'
# near: what a Unity game says about SteamVR (VR Kanojo 636), from its il2cpp text and from a Mono game's library
python3 -I - "$work" <<'PY'
import sys
w = sys.argv[1]
open(w + '/global-metadata.dat', 'wb').write(b'\xaf\x1b\xb1\xfa' + bytes(500) + b'HelloOpenXR runtime must be set to SteamVR.Press any button' + b'\x01' * 900 + b'plain words' + b'\x02' * 900 + b'get_SteamVR_Active\0')
open(w + '/Assembly-CSharp.dll', 'wb').write(b'MZ' + bytes(400) + b'SteamVR_Behaviour\0' + b'\x25' + 'open SteamVR first'.encode('utf-16-le') + b'\0' + bytes(300))
open(w + '/empty.dat', 'wb').write(b'nothing here' * 50)
PY
near() { printf 'GVT1\nnear\npath=%s\nwords=steamvr|openxr\nout=%s\n\n' "$work/$1" "$work/near.txt" | "$work/gv-tool"; }
says() { if [[ $2 == *"$3"* ]]; then echo "ok   $1"; else echo "FAIL $1: $2"; exit 1; fi; }
says "near: three hits" "$(near global-metadata.dat)" '"hits":3'
says "near: the sentence" "$(cat "$work/near.txt")" 'HelloOpenXR runtime must be set to SteamVR.Press any button'
says "near: the words far from both are left out" "$(grep -c 'plain words' "$work/near.txt" || true)" 0
says "near: one line a piece" "$(wc -l < "$work/near.txt" | tr -d ' ')" 2
says "near: a library's sentences, not its names" "$(near Assembly-CSharp.dll; cat "$work/near.txt")" '"hits":1'
says "near: the library's sentence" "$(cat "$work/near.txt")" 'open SteamVR first'
says "near: nothing there" "$(near empty.dat)" '"hits":0'
says "near: no file" "$(near none.dat || true)" 'fail near:'
echo "tool api: all passed"
