#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's crashes: each game's crash block from a kernel log (samples/klog/crashes.txt, cut from real
# klogs: a block the ring cut off at its start, Requiem killed for a raw syscall, a PS4 game's abort),
# one file per crash, named by title and time, kept once.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-crashes.XXXXXX")
trap 'rm -rf "$work"' EXIT
"$repo/engine/build_tool.sh" mac >/dev/null && cp "$repo/engine/out/gv-tool" "$work/gv-tool"
crashes() { printf 'GVT1\ncrashes\nout=%s\nfrom=%s\n\n' "$work/out" "$here/samples/klog/crashes.txt" | "$work/gv-tool"; }

failed=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }
first=$(crashes)
check "two crashes found and saved, the cut-off block skipped" '[ "$first" = "ok {\"found\":2,\"saved\":2}" ]'
pc="$work/out/FAKE79000_1793695020.txt"; ps4="$work/out/CUSA07671_1793555025.txt"
check "named by title and core dump time" '[ -f "$pc" ] && [ -f "$ps4" ]'
check "the raw syscall line goes first, after the title and time" \
  '[ "$(sed -n 3p "$pc")" = "PPRBUG-22859: the process pid=267 directly issued a syscall 196 at 0x10052e0730" ]'
check "exception, registers, libraries and the crash lines kept" \
  'grep -q "^# exception: 0xa002030a" "$pc" && grep -q "^# rip: 00000010052e0730" "$pc" && grep -q "ntdll.prx" "$pc" && grep -q "App Crash : PID=0x10b" "$pc"'
check "other lines left out" '! grep -q "SceShellCore\|PSM.UI" "$pc"'
check "a PS4 game's block too" 'grep -q "^# proc name: eboot.bin" "$ps4" && grep -q "reason=0xa002000b" "$ps4"'
check "readable by the app" '[ "$(stat -f %Lp "$pc")" = 666 ]'
second=$(crashes)
check "kept once" '[ "$second" = "ok {\"found\":2,\"saved\":0}" ]'
none=$(printf 'GVT1\ncrashes\nout=%s\n\n' "$work/out" | "$work/gv-tool" || true)
check "the Mac has no kernel log to read" '[ "$none" = "fail crashes: the kernel log can'"'"'t be read here" ]'
[ "$failed" = 0 ] && echo "crashes: all passed" || { echo "crashes: $failed failed"; exit 1; }
