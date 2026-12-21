#!/usr/bin/env bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Builds winebus.prx, the Unix side of Wine's HID bus, for the kit runtime pc/upstream.json names, with
# the PS5's special controllers (patches/: wheels, flight sticks and libScePad's other classes as HID
# joysticks). Sources: Wine's dlls/winebus.sys and include/ at the commit prospero-win's
# tools/build_wine_ps5.sh pins at that revision, prospero-win's own winebus patches at that revision
# (only their winebus.sys and include/ parts), then ours. Compiled and linked the way build_wine_ps5.sh
# links its Wine PRXs, against a stand-in for the 8 names winebus takes from ntdll.prx (ntdll_standin.c).
#
#   build_unix.sh <out dir>          -> <out dir>/winebus.prx, <out dir>/src (the patched tree, for tests/winebus)
#
# GVR_WINEBUS_VERIFY=<that runtime's winebus.prx>: first builds without our patches and checks the ELF
# against that file's (all but its 14-byte trailer may differ). 11-15: kit021's matches.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pcvr=$(cd -- "$here/.." && pwd)
pw=$pcvr/prospero-win-src
foundation=$pcvr/refs/boilerplate-3059751
export PS5_PAYLOAD_SDK=$pcvr/refs/sdk/ps5-payload-sdk
export LLVM_CONFIG=${LLVM_CONFIG:-/opt/homebrew/opt/llvm@18/bin/llvm-config}
export PS5_CLANG=${PS5_CLANG:-/opt/homebrew/opt/llvm@18/bin/clang}
sdk=$PS5_PAYLOAD_SDK
tool=$foundation/build/host/ps5-native-tool
out=$(mkdir -p "$1" && cd "$1" && pwd)
rev=$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["prospero_win"]["revision"])' "$pcvr/upstream.json")
wine_commit=$(git -C "$pw" show "$rev:tools/build_wine_ps5.sh" | sed -n 's/^WINE_COMMIT=//p')
[ -n "$wine_commit" ] || { echo "no WINE_COMMIT in prospero-win $rev's tools/build_wine_ps5.sh" >&2; exit 1; }
refs=$pcvr/refs/wine-$wine_commit-winebus
if [ ! -f "$refs/dlls/winebus.sys/bus_sdl.c" ]; then
    # only the two folders (4 MB), from WineHQ's GitLab
    mkdir -p "$refs"
    for path in include dlls/winebus.sys; do
        curl -fsSL "https://gitlab.winehq.org/wine/wine/-/archive/$wine_commit/wine-$wine_commit.tar.gz?path=$path" |
            tar -xz -C "$refs" --strip-components=1
    done
fi
cc=(sh "$foundation/tooling/prospero-clang18")

# A patch's parts for dlls/winebus.sys and include/ only (the others touch files this tree hasn't).
only_ours() {
    python3 - "$1" <<'PY'
import re, sys
text = open(sys.argv[1], errors="surrogateescape").read()
parts = re.split(r"(?m)^(?=diff --git )", text)
keep = [p for p in parts[1:] if re.match(r"diff --git a/(dlls/winebus\.sys|include)/", p)]
sys.stdout.write("".join(keep))
PY
}

prepare() {   # prepare <tree> <with ours: 0/1>
    rm -rf "$1"; mkdir -p "$1"; cp -R "$refs/include" "$refs/dlls" "$1/"
    for p in $(git -C "$pw" ls-tree --name-only "$rev" wine/patches/ | LC_ALL=C sort); do
        git -C "$pw" show "$rev:$p" > "$out/upstream.patch"
        only_ours "$out/upstream.patch" > "$out/part.patch"
        [ -s "$out/part.patch" ] && (cd "$1" && patch -p1 -s -N < "$out/part.patch")
    done
    if [ "$2" = 1 ]; then
        for p in "$here"/patches/*.patch; do (cd "$1" && patch -p1 -s -N < "$p"); done
    fi
    # kit 0.4x: the bus takes USB controllers (pw_usb_hid) and holds their rumble (pw_rumble), as its build copies them in
    for extra in wine/ps5/input/pw_usb_hid.h native/pw_rumble.h; do
        git -C "$pw" cat-file -e "$rev:$extra" 2>/dev/null && git -C "$pw" show "$rev:$extra" > "$1/dlls/winebus.sys/$(basename "$extra")"
    done
    mkdir -p "$1/build/include"
    printf '%s\n' '/* config.h for winebus'"'"'s Unix side on the PS5: no SDL, udev, hidraw or IOKit, as prospero-win configures Wine */' \
        '#ifndef __WINE_CONFIG_H' '#define __WINE_CONFIG_H' '#define PACKAGE_VERSION "ps5"' '#endif' > "$1/build/include/config.h"
}

link() {   # link <tree> <output elf>
    local tree=$1 obj=$out/obj
    rm -rf "$obj"; mkdir -p "$obj" "$out/ps5lib"
    local objects=() extras=()
    for unit in bus_iohid bus_ps5 bus_sdl bus_udev hid unixlib; do
        # build_wine_ps5.sh configures Wine with CFLAGS "-g -O2", and Wine adds -fno-strict-aliasing; the
        # kit's paths are /build/prospero-wine/source's (asserts carry them)
        "${cc[@]}" -g -O2 -fno-strict-aliasing -fPIC -D__WINESRC__ -DWINE_UNIX_LIB -D_REENTRANT -Wall \
            -ffile-prefix-map="$tree/=/build/prospero-wine/source/" \
            -I"$tree/dlls/winebus.sys" -I"$tree/build/include" -I"$tree/include" \
            -c "$tree/dlls/winebus.sys/$unit.c" -o "$obj/$unit.o"
        objects+=("$obj/$unit.o")
    done
    # and their sources, compiled as prospero-win's build_wine_ps5.sh does
    for extra in wine/ps5/input/pw_usb_hid.c native/pw_rumble.c; do
        git -C "$pw" cat-file -e "$rev:$extra" 2>/dev/null || continue
        git -C "$pw" show "$rev:$extra" > "$obj/$(basename "$extra")"
        "${cc[@]}" -std=gnu11 -O2 -Wall -Wextra -Werror -fPIC -I"$tree/dlls/winebus.sys" \
            -c "$obj/$(basename "$extra")" -o "$obj/$(basename "$extra" .c).o"
        extras+=("$obj/$(basename "$extra" .c).o")
    done
    python3 "$out/gen_prx_descriptor.py" "$obj/winebus_desc.c" __wine_unix_call_funcs __wine_unix_call_wow64_funcs
    "${cc[@]}" -std=c11 -O2 -fPIC -I"$out/ps5" -include stdint.h -include stddef.h -include pw_wine_prx.h \
        -c "$obj/winebus_desc.c" -o "$obj/winebus_desc.o"
    "${cc[@]}" -std=gnu11 -O2 -fPIC -c "$here/ntdll_standin.c" -o "$obj/ntdll_standin.o"
    "$sdk/bin/prospero-lld" --shared -soname ntdll.prx -o "$out/ntdll.shared.elf" "$obj/ntdll_standin.o"
    for library in libm libpthread libunwind; do
        [ -f "$out/ps5lib/$library.a" ] || "$("$LLVM_CONFIG" --bindir)/llvm-ar" rcs "$out/ps5lib/$library.a"
    done
    "$sdk/bin/prospero-lld" --shared -Bsymbolic -T "$foundation/tooling/native/ps5-pie.ld" -T "$out/ps5/prx_eh_frame.ld" \
        --eh-frame-hdr -soname winebus.prx -z defs --warn-unresolved-symbols -L"$out/ps5lib" -o "$out/winebus.shared.elf" \
        "${objects[@]}" "$obj/winebus_desc.o" ${extras[@]+"${extras[@]}"} "$out/ntdll.shared.elf" "$sdk/target/lib/libunwind.a" \
        --as-needed "$sdk"/target/lib/*.so > "$out/link.log" 2>&1 || { cat "$out/link.log"; exit 1; }
    if grep -qi "undefined" "$out/link.log"; then cat "$out/link.log" >&2; exit 1; fi
    "$tool" link --module --in "$out/winebus.shared.elf" --out "$2" --stub-dir "$sdk/target/lib" \
        --stub "$out/ntdll.shared.elf" --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name winebus.prx >/dev/null
}

mkdir -p "$out/ps5"
git -C "$pw" show "$rev:tools/gen_prx_descriptor.py" > "$out/gen_prx_descriptor.py"
git -C "$pw" show "$rev:wine/ps5/pw_wine_prx.h" > "$out/ps5/pw_wine_prx.h"
git -C "$pw" show "$rev:wine/ps5/prx_eh_frame.ld" > "$out/ps5/prx_eh_frame.ld"

if [ -n "${GVR_WINEBUS_VERIFY:-}" ]; then
    prepare "$out/kit-src" 0
    link "$out/kit-src" "$out/kit-rebuilt.elf"
    "$tool" self --extract --file "$GVR_WINEBUS_VERIFY" --out "$out/kit.elf" >/dev/null
    size=$(stat -f %z "$out/kit.elf")
    [ "$(stat -f %z "$out/kit-rebuilt.elf")" = "$size" ] &&
        cmp -s <(head -c $((size - 64)) "$out/kit.elf") <(head -c $((size - 64)) "$out/kit-rebuilt.elf") ||
        { echo "winebus rebuilt without our patches differs from $GVR_WINEBUS_VERIFY" >&2; exit 1; }
    echo "verified: prospero-win $rev's winebus rebuilds to $GVR_WINEBUS_VERIFY (but its trailer)"
fi
prepare "$out/src" 1
link "$out/src" "$out/winebus.elf"
"$tool" self --sign --in "$out/winebus.elf" --out "$out/winebus.prx" >/dev/null
readelf=$("$LLVM_CONFIG" --bindir)/llvm-readelf
"$readelf" -d "$out/winebus.elf" | grep -q 'libScePosixForWebKit' &&
    { echo "winebus.prx imports libScePosixForWebKit.sprx, which a title can't load" >&2; exit 1; }
ls -la "$out/winebus.prx"
