#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# VR view and Twilight Loft: the choice (native and JavaScript), the letters' file, the room, the eyes' projection and the pointer.
# PS5_REACT: the PS5 React checkout (engine/ps5_react.py finds it like the build does).
cd "$(dirname "$0")/../.." || exit 1
react=$(python3 -c 'import sys; sys.path.insert(0, "engine"); import ps5_react; print(ps5_react.folder())') || exit 1
out=$(mktemp -d) || exit 1
trap 'rm -rf "$out"' EXIT
. tests/compiler.sh
flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -Ipc/ps5xr/runtime/src
       -Iengine/playden/third_party/stb -I"$react/.deps/embeddedReact/engine/include")
fail=0
cc "${flags[@]}" tests/app/test_loft_mode.c engine/psvr2/fonts.c -o "$out/mode" && "$out/mode" || fail=1
cc "${flags[@]}" tests/app/test_loft.c engine/psvr2/room.c -lm -o "$out/loft" && "$out/loft" || fail=1
node --no-warnings tests/app/test_vrview.mjs || fail=1
PS5_REACT="$react" node --no-warnings tests/app/test_loft_pointer.mjs || fail=1
[ $fail = 0 ] && echo "loft: all right"
exit $fail
