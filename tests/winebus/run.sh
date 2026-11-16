#!/usr/bin/env bash
# The PS5 bus's special controllers on this Mac: pc/winebus's patched tree (build_unix.sh's src, or
# WINEBUS_SRC) built for the host with a stand-in libScePad (test_special.c), then read as Wine's
# DirectInput reads HID devices (check_special.py). The summary interval is 1 s here (10 s on the console).
set -euo pipefail
cd "$(dirname "$0")/../.."
src=${WINEBUS_SRC:-pc/winebus/out/src}
out=${WINEBUS_TEST_OUT:-${TMPDIR:-/tmp}/gvr-winebus-test}
[ -f "$src/dlls/winebus.sys/bus_ps5.c" ] || { echo "no $src: run pc/winebus/build_unix.sh pc/winebus/out first"; exit 2; }
mkdir -p "$out"
w=$src/dlls/winebus.sys
clang -g -O1 -fsanitize=address,undefined -D__WINESRC__ -DWINE_UNIX_LIB -D_REENTRANT \
    '-DSPECIAL_SCAN_NS=(200ull*1000*1000)' '-DSPECIAL_OPEN_NS=(1000ull*1000*1000)' '-DSPECIAL_SUMMARY_NS=(1000ull*1000*1000)' \
    -I"$w" -I"$src/build/include" -I"$src/include" -w \
    tests/winebus/test_special.c tests/winebus/host_stubs.c "$w/bus_ps5.c" "$w/hid.c" "$w/unixlib.c" "$w/bus_sdl.c" "$w/bus_udev.c" \
    -o "$out/test_special" -lpthread
"$out/test_special" "$out/special.txt" > "$out/stdout.txt"
grep -q 'winebus: special 0 (racing wheel) in 1 s: .* wheel 0x8000-0xc000, accelerator 0-0xffff.* gears 0 3' "$out/stdout.txt" ||
    { echo "FAIL: no wheel summary line"; cat "$out/stdout.txt"; exit 1; }
python3 tests/winebus/check_special.py "$out/special.txt" | tail -2
# the console's way when the module list gives nothing: libScePad by its sandbox path, as PS5XR loads its own
SIM_NO_LIST=1 "$out/test_special" "$out/special-path.txt" > "$out/stdout-path.txt"
grep -q 'winebus: special controllers looked for (libScePad 0x24.* module list -> 0x80020016' "$out/stdout-path.txt" ||
    { echo "FAIL: no lookup by path"; head -3 "$out/stdout-path.txt"; exit 1; }
python3 tests/winebus/check_special.py "$out/special-path.txt"
