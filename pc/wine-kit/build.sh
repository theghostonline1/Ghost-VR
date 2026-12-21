#!/bin/sh
# SPDX-License-Identifier: LGPL-2.1-or-later
# Builds the Wine modules Ghost VR changes in the kit's runtime, with prospero-win's own build at the revision
# pc/upstream.json pins (its tools/build_wine_ps5.sh, which is written for Linux):
#   wineserver.prx   + ../wineserver/patches   (mapped files give their descriptors back, /gvr 354)
#   ntdll.prx        + pw-patches               (a direct-memory run table of 262144, HL:A's commits)
#   ntdll.dll        + patches/1900             (hosted driver threads get their TLS: REFramework's dinput8)
#   user32.dll       + patches/1901             (a dialog the player can't see becomes a notification)
#   msvcr110, msvcr120, concrt140, msvcp110, msvcp120, msvcp140
#                    + patches/1902             (Visual C++ task groups and tasks: Fallout 4 VR's New Game)
#                    + patches/1903             (Context::Yield gives the core up: Fallout 4 VR 674. patch_yield.py makes the
#                                                same change in DLLs that are already built: those of Ghost VR 1.4.4)
#   winegstreamer.dll + patches/1904            (video decoders take no Direct3D manager: G-Rebels 686. patch_d3d_manager.py
#                                                makes the same change in DLLs that are already built: those of kit012/028/036)
#   winevulkan.prx   + patches/19xx             (when one of ours changes it)
# The microphone patch (../wineps5) is for kits before 0.31, which have none of their own.
#
#   build.sh verify <dirs>     without our patches: each module must match the kit's file
#   build.sh build <dirs>      with them: writes out/<arch>/<module> beside this script
#
# <dirs> come from the environment: PW (prospero-win at the pin), WINE_SOURCE (a git checkout of its WINE_COMMIT),
# HOST_TOOLS (a host Wine build tree), FOUNDATION (the module-exports boilerplate with build/host/ps5-native-tool),
# SDK (ps5-payload-sdk), WORK (scratch space, several GB), KIT (the kit's x86_64-unix folder) and KIT_PE (a folder
# with the kit's x86_64-windows/ and i386-windows/ modules), both for verify.
set -eu
mode=${1:?usage: build.sh verify|build}
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
: "${PW:?}" "${WINE_SOURCE:?}" "${HOST_TOOLS:?}" "${FOUNDATION:?}" "${SDK:?}" "${WORK:?}"
tree=$WORK/$mode-pw
rm -rf "$tree"
mkdir -p "$tree"
cp -R "$PW"/. "$tree"/
# these are stock Wine in prospero-win's build, so its PE list leaves them out: ours changes them (1901, 1902)
crt="msvcr110 msvcr120 concrt140 msvcp110 msvcp120 msvcp140"
sed -i 's/^PE_MODULES="\$PE_MODULES d3dx9_24 /PE_MODULES="$PE_MODULES user32 '"$crt"' d3dx9_24 /' "$tree/tools/build_wine_ps5.sh"
grep -q "PE_MODULES=\"\$PE_MODULES user32 $crt " "$tree/tools/build_wine_ps5.sh" || { echo "build_wine_ps5.sh: PE list moved" >&2; exit 2; }
if [ "$mode" = build ]; then
    cp "$here"/../wineserver/patches/*.patch "$here"/patches/*.patch "$tree/wine/patches/"
    for patch in "$here"/pw-patches/*.patch; do
        (cd "$tree" && patch -p1 --no-backup-if-mismatch < "$patch")
    done
    if ! grep -q 'Microphone' "$tree/wine/wineps5/unix.c"; then
        (cd "$tree" && patch -p1 --no-backup-if-mismatch < "$here/../wineps5/patches/0001-microphone.patch")
    fi
fi
sh "$tree/tools/build_wine_ps5.sh" --work "$WORK/$mode" --source "$WINE_SOURCE" --host-tools "$HOST_TOOLS" \
    --foundation "$FOUNDATION" --prx-foundation "$FOUNDATION" --sdk "$SDK" --ccache
prx=$WORK/$mode/prx
pe=$WORK/$mode/pe
status=0
rows=
for arch in x86_64-windows i386-windows; do for module in $crt winegstreamer; do rows="$rows $module.dll|$pe/$arch/$module.dll|$arch"; done; done
# module|built file|kit file (relative to KIT or KIT_PE)
for row in "wineserver.prx|$prx/sce_module/wineserver.prx|unix" "ntdll.prx|$prx/sce_module/ntdll.prx|unix" \
        "winevulkan.prx|$prx/sce_module/winevulkan.prx|unix" "wineps5.prx|$prx/sce_module/wineps5.prx|unix" \
        "ntdll.dll|$pe/x86_64-windows/ntdll.dll|x86_64-windows" "user32.dll|$pe/x86_64-windows/user32.dll|x86_64-windows" \
        "ntdll.dll|$pe/i386-windows/ntdll.dll|i386-windows" "user32.dll|$pe/i386-windows/user32.dll|i386-windows" $rows; do
    module=${row%%|*}; rest=${row#*|}; built=${rest%%|*}; where=${rest#*|}
    if [ ! -f "$built" ]; then echo "$where/$module: NOT BUILT"; status=1; continue; fi
    if [ "$mode" = verify ]; then
        if [ "$where" = unix ]; then : "${KIT:?}"; kit=$KIT/$module; else : "${KIT_PE:?}"; kit=$KIT_PE/$where/$module; fi
        # the build is reproducible: without our patches it gives the kit's own files (kit028 11-18: byte for byte)
        if [ ! -f "$kit" ]; then echo "$where/$module: no kit file to compare"
        elif cmp -s "$built" "$kit"; then echo "$where/$module: byte for byte the kit's"
        else echo "$where/$module: DIFFERS from the kit's ($(wc -c < "$built") vs $(wc -c < "$kit") bytes)"; status=1; fi
    else
        dir=$here/out/$where
        mkdir -p "$dir"
        cp "$built" "$dir/$module"
        # these come from a stripped full Wine build in the kit: ours without their debug sections too
        case $where/$module in
            x86_64-windows/user32.dll|x86_64-windows/msvc*|x86_64-windows/concrt*) x86_64-w64-mingw32-strip --strip-debug "$dir/$module" ;;
            i386-windows/user32.dll|i386-windows/msvc*|i386-windows/concrt*) i686-w64-mingw32-strip --strip-debug "$dir/$module" ;;
        esac
        ls -l "$dir/$module"
    fi
done
exit $status
