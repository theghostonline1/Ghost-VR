#!/usr/bin/env bash
# Concurrency::Context::Yield of the Visual C++ runtimes Ghost VR ships (pc/wine-kit/patch_yield.py), under Wine on a
# simulated console scheduler (yield.c): with the DLL as it was, the threads that wait keep every core and the test has to
# hang; with the patched one everybody goes on. patches/1903, the same in C, is built into a small DLL of its own and runs
# through the same checks.
#   run.sh [pe tree of the DLLs: <arch>/<name>/<size>/<name>] [work folder]     (the kit's runtime-fix.zip by default)
set -u
cd "$(dirname "$0")/../../.."
wine=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}/bin/wine
export WINEPREFIX=${GVR_WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix} WINEDEBUG=-all
out=${2:-$(mktemp -d)}; mkdir -p "$out"; fail=0
tree=${1:-$out/kit/pe}
if [ -z "${1:-}" ]; then
    zip=app/ghost-vr/data/kit/runtime-fix.zip
    if [ ! -x "$wine" ] || [ ! -f "$zip" ] || ! command -v x86_64-w64-mingw32-gcc >/dev/null; then
        echo "wineyield: skipped (needs Wine, mingw and the kit)"; exit 0
    fi
    for name in msvcr110 msvcr120 concrt140; do unzip -qo "$zip" "pe/*/$name.dll/*" -d "$out/kit" || fail=1; done
fi
for arch in x86_64:64 i686:32; do
    ${arch%%:*}-w64-mingw32-gcc -O1 -Wall -Werror -static -o "$out/yield${arch##*:}.exe" tests/pc/wineyield/yield.c || exit 2
done
# Wine takes a file with its own mark for a built-in and looks elsewhere for it: the copy under test goes without
copy() { mkdir -p "$2"; python3 -I - "$1" "$2/$(basename "$1")" <<'P'
import sys
d = bytearray(open(sys.argv[1], 'rb').read())
if d[0x40:0x50] == b'Wine builtin DLL': d[0x40:0x50] = bytes(16)
open(sys.argv[2], 'wb').write(d)
P
}
for arch in x86_64-windows:64 i386-windows:32; do
    for name in msvcr110 msvcr120 concrt140; do
        dll=$(ls "$tree/${arch%%:*}/$name.dll"/*/"$name.dll" 2>/dev/null | head -1)
        [ -n "$dll" ] || { echo "FAIL no ${arch%%:*}/$name.dll in $tree"; fail=1; continue; }
        n=${arch##*:}; new=$out/new$n; old=$out/old$n; mkdir -p "$new" "$old"
        python3 -I pc/wine-kit/patch_yield.py "$dll" "$out/patched.dll" >"$out/patch.txt" 2>&1 && {
            mkdir -p "$out/p$n"; mv "$out/patched.dll" "$out/p$n/$name.dll"; copy "$dll" "$old"; copy "$out/p$n/$name.dll" "$new"
            WINEDLLOVERRIDES="$name=n" "$wine" "$out/yield$n.exe" "Z:${old//\//\\}\\$name.dll" >"$out/old.txt" 2>/dev/null
            if grep -q '^HANG 17 threads' "$out/old.txt"; then echo "ok   $name $n-bit as it was: hangs, as on the console"
            else echo "FAIL $name $n-bit as it was should hang:"; cat "$out/old.txt"; fail=1; fi
        } || { grep -q "not Wine's stub" "$out/patch.txt" && copy "$dll" "$new" || { cat "$out/patch.txt"; fail=1; }; }
        WINEDLLOVERRIDES="$name=n" "$wine" "$out/yield$n.exe" "Z:${new//\//\\}\\$name.dll" >"$out/new.txt" 2>/dev/null
        if grep -q '^yield: all passed' "$out/new.txt"; then echo "ok   $name $n-bit: $(grep '17 threads' "$out/new.txt" | tr -d '\r' | cut -c6-)"
        else echo "FAIL $name $n-bit:"; cat "$out/new.txt"; fail=1; fi
    done
done
{   printf '#include <windows.h>\n#define TRACE(...) ((void)0)\n#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))\n'
    sed -n '/^+static void yield_to_others/,/^+}/p' pc/wine-kit/patches/1903-*.patch | sed 's/^+//'
    sed -n '/^ void __cdecl Context_Yield/,/^ }/p; /^ void __cdecl Context__SpinYield/,/^ }/p' pc/wine-kit/patches/1903-*.patch | grep -v '^-' | sed 's/^.//'
} >"$out/y1903.c"
printf 'EXPORTS\n"?Yield@Context@Concurrency@@SAXXZ"=Context_Yield\n"?_SpinYield@Context@Concurrency@@SAXXZ"=Context__SpinYield\n' >"$out/y1903.def"
for arch in x86_64:64 i686:32; do
    n=${arch##*:}
    ${arch%%:*}-w64-mingw32-gcc -O2 -Wall -Werror -shared -static -o "$out/y1903_$n.dll" "$out/y1903.c" "$out/y1903.def" || { fail=1; continue; }
    "$wine" "$out/yield$n.exe" "Z:${out//\//\\}\\y1903_$n.dll" >"$out/c.txt" 2>/dev/null
    if grep -q '^yield: all passed' "$out/c.txt"; then echo "ok   patches/1903 $n-bit: $(grep '17 threads' "$out/c.txt" | tr -d '\r' | cut -c6-)"
    else echo "FAIL patches/1903 $n-bit:"; cat "$out/c.txt"; fail=1; fi
done
"$(dirname "$wine")/wineserver" -k 2>/dev/null
[ -n "${2:-}" ] || rm -rf "$out"
[ $fail = 0 ] && echo "wineyield: all passed" || echo "wineyield: FAILED"
exit $fail
