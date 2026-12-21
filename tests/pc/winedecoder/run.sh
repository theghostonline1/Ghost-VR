#!/usr/bin/env bash
# Wine's video decoders without Direct3D for the game's program, and as they were for Media Foundation
# (pc/wine-kit/patch_d3d_manager.py, G-Rebels /gvr 686): the kits' own winegstreamer.dll before and after the patch, its
# decoder called under the Mac's Wine by a program and by a DLL (decoder.c, caller.c). Before, both are told it is D3D aware
# and their manager goes to the sample allocator. After, the program is told it isn't and its manager is refused with
# E_NOTIMPL; the DLL gets what it got.
#   run.sh [pe tree of the patched DLLs: <arch>/winegstreamer.dll/<size>/winegstreamer.dll] [work folder]
set -u
cd "$(dirname "$0")/../../.."
wine=${GVR_WINE:-$HOME/.local/opt/wine-11.0_1/Wine Stable.app/Contents/Resources/wine}/bin/wine
export WINEPREFIX=${GVR_WINEPREFIX:-$HOME/.local/opt/wine-11.0_1/prefix} WINEDEBUG=-all
out=${2:-$(mktemp -d)}; mkdir -p "$out"; out=$(cd "$out" && pwd); fail=0
if [ ! -x "$wine" ] || [ ! -d pc/dl/playden-kit-0.48-runtime ] || ! command -v x86_64-w64-mingw32-gcc >/dev/null; then
    echo "winedecoder: skipped (needs Wine, mingw and the kit's runtime in pc/dl)"; exit 0
fi
x86_64-w64-mingw32-gcc -O1 -Wall -Werror -static -o "$out/decoder.exe" tests/pc/winedecoder/decoder.c &&
    x86_64-w64-mingw32-gcc -O1 -Wall -Werror -static -shared -o "$out/caller.dll" tests/pc/winedecoder/caller.c || exit 2
direct="attributes 00000000 given aware, none 80004003; manager 00000000 calls 11, none 00000000 calls 2, other 0"
memory="attributes 00000000 given not aware, none 80004003; manager 80004001 calls 0, none 00000000 calls 2, other 0"
for kit in 0.28 0.48; do
    kitdll=pc/dl/playden-kit-$kit-runtime/lib/wine/x86_64-windows/winegstreamer.dll
    [ -f "$kitdll" ] || { echo "FAIL no $kitdll"; fail=1; continue; }
    dir=$out/$kit; mkdir -p "$dir/kit" "$dir/ours"
    if [ -n "${1:-}" ]; then ours=$1/x86_64-windows/winegstreamer.dll/$(stat -f %z "$kitdll")/winegstreamer.dll
    else ours=$dir/patched.dll; python3 -I pc/wine-kit/patch_d3d_manager.py "$kitdll" "$ours" > "$dir/patch.txt" || { echo "FAIL kit $kit: patch"; fail=1; continue; }; fi
    [ -f "$ours" ] || { echo "FAIL kit $kit: none in $1"; fail=1; continue; }
    # Wine takes a file with its own mark for a built-in and looks elsewhere for it: the copies under test go without
    read -r table offset <<< "$(python3 -I - "$kitdll" "$ours" "$dir" <<'P'
import re, struct, sys
sys.path.insert(0, 'pc/wine-kit')
import patch_d3d_manager as p
for source, to in ((sys.argv[1], 'kit'), (sys.argv[2], 'ours')):
    d = bytearray(open(source, 'rb').read())
    if d[0x40:0x50] == b'Wine builtin DLL': d[0x40:0x50] = bytes(16)
    open(f'{sys.argv[3]}/{to}/winegstreamer.dll', 'wb').write(d)
kit = open(sys.argv[1], 'rb').read()
base, sections = p.pe(kit)
where, _, _ = p.tables(kit, base, sections)
m = re.search(rb'\x48\x8b\x8e(.{4})\x48\x89\xfa\x48\x8b\x01\xff\x50\x18\x85\xc0\x0f\x88', kit, re.S)
print(f'{p.address(sections, base, where[0]) - base:x} {struct.unpack("<I", m[1])[0]:x}')
P
)"
    for which in kit ours; do
        WINEDLLOVERRIDES=winegstreamer=n "$wine" "$out/decoder.exe" "Z:${dir//\//\\}\\$which\\winegstreamer.dll" "$table" "$offset" "Z:${out//\//\\}\\caller.dll" \
            2>/dev/null | tr -d '\r' | grep RESULT > "$dir/$which.txt"
        want=$direct; [ $which = ours ] && want=$memory
        if [ "$(cat "$dir/$which.txt")" = "$(printf 'RESULT program: %s\nRESULT mf.dll: %s' "$want" "$direct")" ]; then
            [ $which = kit ] && echo "ok   kit $kit as it was: Direct3D for the program and for Media Foundation" ||
                echo "ok   kit $kit patched: memory for the program, Direct3D for Media Foundation"
        else echo "FAIL kit $kit $which:"; cat "$dir/$which.txt"; fail=1; fi
    done
done
"$(dirname "$wine")/wineserver" -k 2>/dev/null
[ -n "${2:-}" ] || rm -rf "$out"
[ $fail = 0 ] && echo "winedecoder: all passed" || echo "winedecoder: FAILED"
exit $fail
