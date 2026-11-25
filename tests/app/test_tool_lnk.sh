#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's lnk: a Windows shortcut's target and arguments, read and never run (Discord suggestion
# 1572174627155873842: pick a shortcut that starts the game with -vr). Shortcuts built here to [MS-SHLLINK]:
# ANSI link info with Unicode strings (what Explorer writes), Unicode link info after an item list, ANSI strings,
# and a file that isn't one.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-lnk.XXXXXX")
trap 'rm -rf "$work"' EXIT
"$repo/engine/build_tool.sh" mac >/dev/null && cp "$repo/engine/out/gv-tool" "$work/gv-tool"
python3 -I - "$work" <<'PY'
import struct, sys
CLSID = bytes([0x01, 0x14, 0x02, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46])
def strings(values, wide):
    out = b''
    for v in values:
        out += struct.pack('<H', len(v)) + (v.encode('utf-16-le') if wide else v.encode('latin-1'))
    return out
def link_info(base, unicode):
    volume = struct.pack('<IIII', 0x11, 3, 0x1234, 0x10) + b'\0'
    head = 0x24 if unicode else 0x1c
    vol_at = head
    base_at = vol_at + len(volume)
    base_a = base.encode('latin-1', 'replace') + b'\0'
    suffix_at = base_at + len(base_a)
    rest = volume + base_a + b'\0'
    extra = b''
    if unicode:
        base_w_at = suffix_at + 1
        base_w = base.encode('utf-16-le') + b'\0\0'
        suffix_w_at = base_w_at + len(base_w)
        rest += base_w + b'\0\0'
        extra = struct.pack('<II', base_w_at, suffix_w_at)
    size = head + len(rest)
    return struct.pack('<IIIIIII', size, head, 1, vol_at, base_at, 0, suffix_at) + extra + rest
def lnk(path, base, rel, workdir, args, idlist=False, unicode_info=False, wide=True):
    flags = 0x2 | 0x8 | 0x10 | 0x20 | (0x1 if idlist else 0) | (0x80 if wide else 0)
    out = struct.pack('<I16sII', 0x4c, CLSID, flags, 0x20) + b'\0' * 24 + struct.pack('<IIIHHII', 0, 0, 1, 0, 0, 0, 0)
    assert len(out) == 0x4c
    if idlist:
        out += struct.pack('<H', 6) + struct.pack('<H', 4) + b'ab' + b'\0\0'
    out += link_info(base, unicode_info) + strings([rel, workdir, args], wide)
    open(path, 'wb').write(out)
w = sys.argv[1]
lnk(w + '/kayak.lnk', r'C:\Games\Kayak VR\Kayak_VR\Binaries\Win64\Kayak_VR-Win64-Shipping.exe',
    r'.\Kayak_VR\Binaries\Win64\Kayak_VR-Win64-Shipping.exe', r'C:\Games\Kayak VR', '-vr -force-d3d11')
lnk(w + '/radius.lnk', r'D:\VR\Into the Radius\IntoTheRadius.exe', r'..\Into the Radius\IntoTheRadius.exe',
    r'D:\VR\Into the Radius', '-hmd=OpenXR "-ini:Engine:[Core.Log]:LogTemp=All"', idlist=True, unicode_info=True)
lnk(w + '/old.lnk', r'C:\Old\Game.exe', r'Game.exe', r'C:\Old', '-nosplash', wide=False)
open(w + '/notalink.lnk', 'wb').write(b'MZ' + b'\0' * 100)
PY
ask() { printf 'GVT1\nlnk\npath=%s\n\n' "$1" | "$work/gv-tool"; }
failed=0
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got [$2], want [$3]"; failed=1; fi; }
field() { python3 -I -c 'import json,sys; a=sys.argv[1]; print(json.loads(a[3:])[sys.argv[2]] if a.startswith("ok ") else a)' "$1" "$2"; }
a=$(ask "$work/kayak.lnk")
check "Explorer's shortcut: target" "$(field "$a" target)" 'C:\Games\Kayak VR\Kayak_VR\Binaries\Win64\Kayak_VR-Win64-Shipping.exe'
check "  relative path" "$(field "$a" relative)" '.\Kayak_VR\Binaries\Win64\Kayak_VR-Win64-Shipping.exe'
check "  arguments" "$(field "$a" args)" '-vr -force-d3d11'
a=$(ask "$work/radius.lnk")
check "item list + Unicode link info: target" "$(field "$a" target)" 'D:\VR\Into the Radius\IntoTheRadius.exe'
check "  arguments with quotes" "$(field "$a" args)" '-hmd=OpenXR "-ini:Engine:[Core.Log]:LogTemp=All"'
check "  working folder" "$(field "$a" workdir)" 'D:\VR\Into the Radius'
a=$(ask "$work/old.lnk")
check "ANSI strings: arguments" "$(field "$a" args)" '-nosplash'
a=$(ask "$work/notalink.lnk" || true)
check "not a shortcut: refused" "${a%% *}" 'fail'
[ "$failed" = 0 ] && echo "lnk: all passed"
exit "$failed"
