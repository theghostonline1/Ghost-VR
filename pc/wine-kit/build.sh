#!/bin/sh
# SPDX-License-Identifier: LGPL-2.1-or-later
# Builds the two Wine Unix modules Ghost VR changes in the kit's runtime, with prospero-win's own build at the
# revision pc/upstream.json pins (its tools/build_wine_ps5.sh, which is written for Linux):
#   wineserver.prx   + ../wineserver/patches (mapped files give their descriptors back, /gvr 354)
#   wineps5.prx      + ../wineps5/patches    (the microphone, /gvr 330)
#
#   build.sh verify <dirs>     without our patches: each module's ELF must match the kit's file
#   build.sh build <dirs>      with them: writes ../wineserver/out/wineserver.prx, ../wineps5/out/wineps5.prx
#
# <dirs> come from the environment: PW (prospero-win at the pin), WINE_SOURCE (a git checkout of its WINE_COMMIT),
# HOST_TOOLS (a host Wine build tree), FOUNDATION (the module-exports boilerplate with build/host/ps5-native-tool),
# SDK (ps5-payload-sdk), WORK (scratch space, several GB), KIT (the kit's x86_64-unix folder, for verify).
set -eu
mode=${1:?usage: build.sh verify|build}
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
: "${PW:?}" "${WINE_SOURCE:?}" "${HOST_TOOLS:?}" "${FOUNDATION:?}" "${SDK:?}" "${WORK:?}"
tree=$WORK/$mode-pw
rm -rf "$tree"
mkdir -p "$tree"
cp -R "$PW"/. "$tree"/
if [ "$mode" = build ]; then
    cp "$here"/../wineserver/patches/*.patch "$tree/wine/patches/"
    (cd "$tree" && patch -p1 --no-backup-if-mismatch < "$here/../wineps5/patches/0001-microphone.patch")
fi
sh "$tree/tools/build_wine_ps5.sh" --work "$WORK/$mode" --source "$WINE_SOURCE" --host-tools "$HOST_TOOLS" \
    --foundation "$FOUNDATION" --prx-foundation "$FOUNDATION" --sdk "$SDK" --ccache
prx=$WORK/$mode/prx
status=0
for module in wineserver wineps5; do
    if [ "$mode" = verify ]; then
        : "${KIT:?}"
        # the build is reproducible: without our patches it gives the kit's own files (11-18: both byte for byte)
        cmp "$prx/sce_module/$module.prx" "$KIT/$module.prx" && echo "$module: byte for byte the kit's" ||
            { echo "$module: DIFFERS from the kit's"; status=1; }
    else
        mkdir -p "$here/../$module/out"
        cp "$prx/sce_module/$module.prx" "$here/../$module/out/$module.prx"
        ls -l "$here/../$module/out/$module.prx"
    fi
done
exit $status
