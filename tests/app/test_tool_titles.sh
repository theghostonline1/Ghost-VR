#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's titles: installed games' names from param.sfo files built here (keys before TITLE, a name with
# a quote and a trademark sign), as JSON; IDs with no file or a bad shape are left out.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-titles.XXXXXX")
trap 'rm -rf "$work"' EXIT
"$repo/engine/build_tool.sh" mac >/dev/null && cp "$repo/engine/out/gv-tool" "$work/gv-tool"
python3 -I - "$work" <<'PY'
import os, struct, sys
def sfo(path, items):
    keys, data, entries = b'', b'', b''
    for key, value in items:
        raw = value.encode() + b'\0'
        entries += struct.pack('<HHIII', len(keys), 0x0204, len(raw), len(raw), len(data))
        keys += key.encode() + b'\0'
        data += raw
    keys += b'\0' * (-len(keys) % 4)
    start = 20 + len(entries)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, 'wb').write(b'\0PSF' + struct.pack('<IIII', 0x101, start, start + len(keys), len(items)) + entries + keys + data)
w = sys.argv[1]
sfo(w + '/meta/CUSA12345/param.sfo', [('APP_VER', '01.00'), ('CATEGORY', 'gd'), ('TITLE', 'The Last Guardian™ VR "Demo"'), ('TITLE_ID', 'CUSA12345')])
sfo(w + '/meta/CUSA23456/param.sfo', [('TITLE_ID', 'CUSA23456')])
PY
answer=$(printf 'GVT1\ntitles\nids=CUSA12345 CUSA23456 CUSA99999 ../x\nout=%s\nroot=%s\n\n' "$work/titles.json" "$work/meta" | "$work/gv-tool")
failed=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }
check "one name found" '[ "$answer" = "ok {\"count\":1}" ]'
check "the name as JSON, quotes escaped, UTF-8 kept" \
  'python3 -I -c "import json,sys; sys.exit(json.load(open(sys.argv[1])) != {\"CUSA12345\": \"The Last Guardian™ VR \\\"Demo\\\"\"})" "$work/titles.json"'
[ "$failed" = 0 ] && echo "titles: all passed" || { echo "titles: $failed failed"; exit 1; }
