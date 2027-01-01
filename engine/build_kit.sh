#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# What the app carries to make games ready (app/ghost-vr/data/kit, app.json's resources): the title
# shell as a zip, our OpenComposite and UEVR loader as zips (the app can only make a binary file by
# unpacking one) and gv-tool.
# Needs pc/build.sh shell, pc/opencomposite/build.sh, pc/uevr_loader/build.sh, pc/winebus/build_unix.sh,
# pc/wineopenxr/build_unix.sh + build_pe.sh + build_pe32.sh (out-unix, out-pe, out-pe32)
# and build_tool.sh first.
set -euo pipefail
cd "$(dirname "$0")/.."
kit=app/ghost-vr/data/kit
mkdir -p "$kit"
# everything that is packed has to be built before the old kit goes (1.4.3: pc/nullmedia/out was missing in a worktree,
# and the kit was already emptied; its files came back out of the last release's app)
for need in pc/out/shell/eboot.bin pc/opencomposite/out/openvr_api.dll pc/opencomposite/out/openvr_api32.dll \
  pc/uevr_loader/out/version.dll quest/jitmap/ghostvr_jitmap.dll pc/nullmedia/out/MFReadWrite.dll pc/winefix/out/wininet.dll \
  pc/wineopenxr/out-unix/wineopenxr.prx pc/wineopenxr/out-pe/wineopenxr.dll pc/wineopenxr/out-pe32/wineopenxr.dll \
  remote/build/ps5/gv-capture.elf engine/out/gv-tool.elf "${GVR_PE_FIX:-pc/wine-kit/out/pe}/x86_64-windows/winedmo.dll"; do
  [[ -e $need ]] || { echo "build_kit.sh: $need isn't there, nothing was changed" >&2; exit 1; }
done
# every zip this script makes goes first; sfpc.zip (Stream from PC, remote/client/build_ps5.sh) isn't made here and
# stays (1.4.6's first kit had lost it: engine/release.py's KIT_SOURCES now names it)
find "${kit:?}" -maxdepth 1 -name '*.zip' ! -name sfpc.zip -delete
# only its hand-tracking helper is made again here, so it starts on the firmware every other helper does (helper_sdk.json)
if [[ -f $kit/sfpc.zip ]]; then
  sh remote/client/build_ps5.sh helper
  python3 engine/kit_swap.py "$kit/sfpc.zip" gv-sfpc-helper.elf=remote/build/ps5-client/gv-sfpc-helper.elf
fi
( cd pc/out/shell && zip -qr9X "$OLDPWD/$kit/shell.zip" . -x '.*' )
zip -qj9X "$kit/opencomposite.zip" pc/opencomposite/out/openvr_api.dll
# and its 32-bit build for 32-bit games (OC_ARCH=i686 pc/opencomposite/build.sh; install.js putOpenComposite)
( t=$(mktemp -d) && cp pc/opencomposite/out/openvr_api32.dll "$t/openvr_api.dll" && zip -qj9X "$kit/opencomposite32.zip" "$t/openvr_api.dll" && rm -rf "$t" )
zip -qj9X "$kit/uevr-loader.zip" pc/uevr_loader/out/version.dll
zip -qj9X "$kit/quest-fix.zip" quest/jitmap/ghostvr_jitmap.dll
# with our REFramework plugin (pc/refw/build.sh): REFramework's menu in the headset (install.js REFW_PLUGIN)
( t=$(mktemp -d) && bash pc/refw/build.sh "$t" && zip -qj9X "$kit/refw-settings.zip" pc/refw/ps5vr_settings.lua "$t/gvr_window.dll" \
  && rm -rf "$t" )
# our own UEVR scripts, a folder per Steam id (uevrpacks.json `kit`, install.js putUevrParts): Ace Combat 7
( t=$(mktemp -d) && mkdir "$t/502500" && cp pc/uevr/ac7/GhostVR_AC7.lua "$t/502500/" && ( cd "$t" && zip -qr9X scripts.zip 502500 ) \
  && mv "$t/scripts.zip" "$kit/uevr-scripts.zip" && rm -rf "$t" )
# RE Engine plays its movies through Media Foundation, which Wine here doesn't have (pc/nullmedia)
zip -qj9X "$kit/mfreadwrite.zip" pc/nullmedia/out/MFReadWrite.dll
# our upscaler DLLs (pc/upscale/build.sh: it and its QSSR half), shared by the games that have AI upscaling in
# (upscaling.js); upscale.txt says which build it is, so an update of the app brings the shared copy up to date
( t=$(mktemp -d) && bash pc/upscale/build.sh "$t" && here=$PWD && cd "$t" \
  && zip -q9X "$here/$kit/upscale.zip" amd_fidelityfx_upscaler_dx12.dll qssr/gvr_qssr.dll qssr/gvr_xess.dll \
  && cat amd_fidelityfx_upscaler_dx12.dll qssr/gvr_qssr.dll qssr/gvr_xess.dll | shasum -a 256 | cut -c1-16 > "$here/$kit/upscale.txt" && cd "$here" && rm -rf "$t" )
# kit012's Wine with its wininet fixed (pc/winefix): laid over the stock copies (tiles.js applyWininetFix)
zip -qj9X "$kit/wininet-fix.zip" pc/winefix/out/wininet.dll
# PS5XR changes since the runtime parts on the release (tiles.js applyRuntimeFix): laid over every
# runtime and tile, so a fix doesn't cost players the whole 300 MB runtime again.
fix=$(mktemp -d)
mkdir -p "$fix/win/wine/lib/wine/x86_64-unix"
cp pc/wineopenxr/out-unix/wineopenxr.prx "$fix/win/wine/lib/wine/x86_64-unix/"
# and its Windows half (pc/wineopenxr/build_pe.sh): the format table lives on both sides (B8G8R8X8, Thumper 385)
mkdir -p "$fix/win/wine/lib/wine/x86_64-windows"
cp pc/wineopenxr/out-pe/wineopenxr.dll "$fix/win/wine/lib/wine/x86_64-windows/"
# 32-bit games under WoW64 (pc/wineopenxr/build_pe32.sh, out-pe32): Wine's i386 folder and the prefix's
# syswow64, which the 32-bit OpenXR manifest names (pc/vrtitle 0007, steamxr_win32.json)
mkdir -p "$fix/win/wine/lib/wine/i386-windows" "$fix/pcvr/prefix-update/drive_c/windows/syswow64"
cp pc/wineopenxr/out-pe32/wineopenxr.dll "$fix/win/wine/lib/wine/i386-windows/"
cp pc/wineopenxr/out-pe32/wineopenxr.dll "$fix/pcvr/prefix-update/drive_c/windows/syswow64/"
# The keys winegstreamer.dll needs in a prefix made before the kit had it (pc/vrtitle 0010 tile_media): the shell
# merges what is missing at a tile's start, so a game's WMA voices and Media Foundation movies have their decoders
mkdir -p "$fix/pcvr/prefix-registry"
cp pc/vrtitle/prefix-registry/winegstreamer.reg "$fix/pcvr/prefix-registry/"
# Stream to headset's capture helper payload (remote/capture/build_ps5.sh): the app puts it in Payload
# Manager's folder when a tile streams (tiles.js placeCaptureHelper)
mkdir -p "$fix/capture"
cp remote/build/ps5/gv-capture.elf "$fix/capture/"
# Each released runtime's ntdll.prx with the thread table's missing unregister call
# (pc/vrtitle/patch_ntdll_unregister.py) and a wait for the direct memory lock that gives the core up
# (patch_ntdll_dmemlock.py, Fallout 4 VR 688), under its original size: the app lays it only over a file of
# exactly that size (tiles.js applyRuntimeFix), so a runtime built otherwise keeps its own. Each runtime's parts are
# on the newest release that has them (GVR_RUNTIME_RELEASE: one folder for all). The current kit's runtime is
# staged with both (stage.py), so it needs none here.
releases=$HOME/Developer/theghostonline/releases/ghost-vr
tool=${PS5_NATIVE_TOOL:-$HOME/Developer/NuvioPS5/pcvr/refs/boilerplate-3059751/build/host/ps5-native-tool}
for runtime in kit012 pw020 kit028; do
  rel=${GVR_RUNTIME_RELEASE:-$(ls -d "$releases"/*/runtime-$runtime-1.zip 2>/dev/null | sed 's#/runtime-[^/]*$##' | sort -V | tail -1)}
  part=""
  for z in "$rel"/runtime-$runtime-*.zip; do
    [[ $(unzip -Z1 "$z" | grep -cx 'win/wine/lib/wine/x86_64-unix/ntdll.prx') -gt 0 ]] && { part=$z; break; }
  done
  [[ -n "$part" ]] || { echo "no released $runtime ntdll.prx in $rel" >&2; exit 1; }
  tmp=$(mktemp -d)
  unzip -q -j "$part" win/wine/lib/wine/x86_64-unix/ntdll.prx -d "$tmp"
  size=$(stat -f %z "$tmp/ntdll.prx")
  python3 pc/vrtitle/patch_ntdll_unregister.py "$tmp/ntdll.prx" "$tool" >/dev/null
  python3 pc/vrtitle/patch_ntdll_dmemlock.py "$tmp/ntdll.prx" "$tool" >/dev/null
  mkdir -p "$fix/ntdll/$size"
  mv "$tmp/ntdll.prx" "$fix/ntdll/$size/"
  rm -rf "$tmp"
done
# Wine's Unix modules we change, laid only over the builds each one's replaces.txt lists by size (tiles.js
# unixFixFor): winebus with the PS5's special controllers (pc/winebus/build_unix.sh), wineserver that lets go
# of mapped files and wineps5 with the microphone (pc/wine-kit/build.sh, on Linux), wowprospero for 32-bit games
# (pc/wowprospero/build.sh, made here: 10 seconds, and it checks itself against the kit's), and ntdll whose waits look at
# their event for a moment before they sleep (pc/ntdll/build.sh: RESIDENT EVIL 7, 12-28).
bash pc/wowprospero/build.sh
for module in winebus wineserver wineps5 wowprospero ntdll; do
  [[ -f pc/$module/out/$module.prx ]] || { echo "no pc/$module/out/$module.prx" >&2; exit 1; }
  while read -r size _; do
    [[ $size =~ ^[0-9]+$ ]] || continue
    mkdir -p "$fix/$module/$size"
    cp "pc/$module/out/$module.prx" "$fix/$module/$size/"
  done < "pc/$module/replaces.txt"
done
# kit048's own server, from the same source as its ntdll (pc/ntdll/build.sh): both have to know that a thread sleeps on
# the event's own cell, or a wake-up between processes is slower than before (patches/1906)
mkdir -p "$fix/wineserver/785307"
cp pc/ntdll/out/wineserver.prx "$fix/wineserver/785307/"
# RESIDENT EVIL 7's VR Reloaded as it is in this tree: the runtime on the release has the scripts of the day it was made
# (tiles.js addonFixesFor lays these over a runtime that has the add-on)
mkdir -p "$fix/addons/re7-reloaded/mod/reframework"
cp -R pc/games/re7/reloaded/files "$fix/addons/re7-reloaded/"
cp -R pc/games/re7/reloaded/mod/reframework/autorun "$fix/addons/re7-reloaded/mod/reframework/"
# Wine's Windows modules we change (pc/wine-kit/build.sh out/<arch>), each under the size of the kit file it
# replaces (tiles.js peFixFor): GVR_PE_FIX holds that pe/<arch>/<name>/<size>/ tree
[[ -d ${GVR_PE_FIX:-pc/wine-kit/out/pe} ]] && cp -R "${GVR_PE_FIX:-pc/wine-kit/out/pe}" "$fix/pe"
# Media Foundation movies (pc/winedmo): winedmo.dll and the media sources, built here from the source and laid over whatever
# build of ours a console has (released.txt has their sizes; until 1.4.6 the media sources had no such list, so a console
# with the old ones would have kept them: Gal*Gun 2 692)
movies=$(mktemp -d)
bash pc/winedmo/build.sh "$movies" >/dev/null
bash pc/winedmo/srcsnk/build.sh "$movies" "$movies" >/dev/null
python3 pc/winedmo/pe_tree.py "$movies" "$fix/pe/x86_64-windows"
rm -rf "$movies"
# Wine's video decoders without Direct3D for a program that calls them itself (pc/wine-kit/patch_d3d_manager.py, G-Rebels
# 686), made here from every kit's own 64-bit winegstreamer.dll in pc/dl, so a new kit has it with nothing to remember
for runtime in pc/dl/playden-kit-*-runtime; do
  dll=$runtime/lib/wine/x86_64-windows/winegstreamer.dll
  [[ -f $dll ]] || continue
  to=$fix/pe/x86_64-windows/winegstreamer.dll/$(stat -f %z "$dll")
  [[ -f $to/winegstreamer.dll ]] && continue
  mkdir -p "$to" && python3 pc/wine-kit/patch_d3d_manager.py "$dll" "$to/winegstreamer.dll" >/dev/null
done
( cd "$fix" && zip -qr9X "$OLDPWD/$kit/runtime-fix.zip" win pcvr addons ntdll capture winebus wineserver wineps5 wowprospero $([[ -d pe ]] && echo pe) )
rm -rf "$fix"
[[ -f engine/out/gv-tool.elf ]] && cp engine/out/gv-tool.elf "$kit/"
# G3: Ghost VR's Steam host (engine/steam-host, Playden's with C:\ghostvr paths), copied beside Valve's client by the
# app (gv_steam.cpp steam.client.unpack). Reproducible: its hash is pinned in engine/playden/src/runtime/steam_host.h.
host_sha=$(sh engine/steam-host/build.sh)
grep -q "\"$host_sha\"" engine/playden/src/runtime/steam_host.h || { echo "steam-host.exe $host_sha is not steam_host.h's" >&2; exit 1; }
cp engine/out/steam-host/steam.exe "$kit/steam-host.exe"
# Mozilla's CA list, the date and hash Playden pins, for Steam's TLS (gv_steam.cpp).
ca=$kit/cacert.pem
ca_hash=a41b5d356aea97a529fe27e0f7316d2f9d946d75927476cf9cf1b90637d00505
[[ "$(shasum -a 256 "$ca" 2>/dev/null | cut -d' ' -f1)" == "$ca_hash" ]] || curl -fsSL https://curl.se/ca/cacert-2026-09-25.pem -o "$ca"
[[ "$(shasum -a 256 "$ca" | cut -d' ' -f1)" == "$ca_hash" ]] || { echo "cacert.pem hash mismatch" >&2; exit 1; }
# every helper in the kit starts on every firmware we name
python3 tools/helper_fw.py "$kit"
ls -la "$kit"
