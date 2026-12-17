#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv-tool's copy, which gives each tile its own Wine: every file arrives whole and 777, a same-size
# update still lands, and a short file from a stopped run is replaced.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/gv-copy.XXXXXX")
trap 'rm -rf "$work"' EXIT
"$repo/engine/build_tool.sh" mac >/dev/null && cp "$repo/engine/out/gv-tool" "$work/gv-tool"

check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; exit 1; fi; }
copy() { printf 'GVT1\ncopy\nfrom=%s\nto=%s\n\n' "$work/from" "$work/to" | "$work/gv-tool"; }
modes() { find "$work/to" ! -perm 777 | wc -l | tr -d ' '; }

mkdir -p "$work/from/x86_64-unix" "$work/from/Program Files/deep/er"
head -c 3000000 /dev/urandom > "$work/from/x86_64-unix/ntdll.prx"
printf 'one' > "$work/from/Program Files/deep/er/a file.txt"
: > "$work/from/empty"
chmod 600 "$work/from/empty"

out=$(copy)
check 'answers ok with the file count' '[[ $out == *"ok {\"files\":3}"* ]]'
check 'same tree, same bytes' 'diff -r "$work/from" "$work/to"'
check 'everything is 777' '[ "$(modes)" = 0 ]'
check 'no part files left' '[ -z "$(find "$work/to" -name "*.part")" ]'

printf 'two' > "$work/from/Program Files/deep/er/a file.txt"
copy > /dev/null
check 'a same-size update lands' 'diff -r "$work/from" "$work/to"'

head -c 1000 "$work/from/x86_64-unix/ntdll.prx" > "$work/to/x86_64-unix/ntdll.prx"
copy > /dev/null
check 'a short file from a stopped run is replaced' 'diff -r "$work/from" "$work/to"'

out=$(printf 'GVT1\ncopy\nfrom=%s\nto=%s\n\n' "$work/nothing" "$work/to2" | "$work/gv-tool" || true)
check 'a missing source fails' '[[ $out == "fail copy:"* ]]'

mkdir -p "$work/meta" && printf old > "$work/meta/icon0.png" && printf keep > "$work/meta/param.json"
printf new > "$work/from/icon0.png" && printf theirs > "$work/from/param.json"
only() { printf 'GVT1\ncopy\nfrom=%s\nto=%s\nnames=%s\n\n' "$work/from" "$1" "$2" | "$work/gv-tool" || true; }
out=$(only "$work/meta" 'icon0.png pic0.dds')
check 'only the named files that are there' '[[ $out == *"ok {\"files\":1}"* && $(cat "$work/meta/icon0.png") == new && $(cat "$work/meta/param.json") == keep && $(ls "$work/meta" | wc -l) -eq 2 ]]'
check 'a missing folder is not made' '[[ $(only "$work/meta2" icon0.png) == "fail copy:"* && ! -e "$work/meta2" ]]'
check 'a name is not a path' '[[ $(only "$work/meta" ../x) == "fail copy:"* ]]'
echo 'tool copy: all passed'
