#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# gv-tool `api` with xr=1 finds OpenXR's loader built into a program (FlatOut 4 VR, report 415: OpenXR on Steam,
# no openxr_loader.dll in the folder). The loader's marker is the runtime entry it asks for,
# xrNegotiateLoaderRuntimeInterface; it is found across a 1 MB read boundary, and only when xr=1 is asked. A
# program that only names xrCreateInstance has no loader; one importing openxr_loader.dll says openxr.
set -euo pipefail
cd "$(dirname "$0")/../.."
tool=engine/out/gv-tool
[[ -x $tool ]] || bash engine/build_tool.sh mac >/dev/null
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
python3 - "$work" <<'PY'
import struct, sys
w = sys.argv[1]
def pe(tail=b'', at=None, imports=()):
    b = bytearray(4096)
    b[0:2] = b'MZ'; struct.pack_into('<I', b, 0x3c, 0x40)
    b[0x40:0x44] = b'PE\0\0'
    nsec = 1 if imports else 0
    struct.pack_into('<HH', b, 0x44, 0x8664, nsec)
    struct.pack_into('<H', b, 0x54, 240)           # size of optional header
    struct.pack_into('<H', b, 0x58, 0x20b)         # PE32+
    if imports:
        # one section .idata: RVA 0x1000 at file offset 0x400, import directory at RVA 0x1000
        struct.pack_into('<II', b, 0x58 + 112 + 8, 0x1000, 40)
        sec = 0x58 + 240
        b[sec:sec+8] = b'.idata\0\0'
        struct.pack_into('<IIII', b, sec + 8, 0x800, 0x1000, 0x800, 0x400)
        off = 0x400; names = 0x600
        for i, n in enumerate(imports):
            struct.pack_into('<I', b, off + i * 20 + 12, 0x1000 + (names - 0x400))
            b[names:names+len(n)+1] = n.encode() + b'\0'; names += 32
    out = bytes(b)
    if at is not None:
        out += b'\0' * (at - len(out)) + tail + b'\0' * 64
    return out
open(f'{w}/static.exe', 'wb').write(pe(b'xrNegotiateLoaderRuntimeInterface', at=(1 << 20) - 9))
open(f'{w}/calls.exe', 'wb').write(pe(b'xrCreateInstance', at=2 << 20))
open(f'{w}/dll.exe', 'wb').write(pe(imports=('openxr_loader.dll', 'd3d11.dll')))
PY
pass=0; failn=0
run() {  # name, path, xr, expected substring
  local out
  out=$(printf 'GVT1\napi\npath=%s\nxr=%s\n\n' "$2" "$3" | "$tool" 2>&1 | tail -1) || true
  if [[ $out == *"$4"* ]]; then pass=$((pass+1)); else echo "FAIL $1: $out"; failn=$((failn+1)); fi
}
run built-in "$work/static.exe" 1 '"openxr":false,"openxr_built_in":true'
run not-asked "$work/static.exe" '' '"openxr_built_in":false'
run only-calls "$work/calls.exe" 1 '"openxr_built_in":false'
run imports "$work/dll.exe" 1 '"openxr":true,"openxr_built_in":false'
run imports-d3d "$work/dll.exe" '' '"direct3d":true'
echo "test_api_xr: $pass passed, $failn failed"
[[ $failn == 0 ]]
