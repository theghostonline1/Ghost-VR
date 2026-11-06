#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# What the app carries to make games ready (app/ghost-vr/data/kit, app.json's resources): the title
# shell as a zip, our OpenComposite and UEVR loader as zips (the app can only make a binary file by
# unpacking one) and gv-tool.
# Needs pc/build.sh shell, pc/opencomposite/build.sh, pc/uevr_loader/build.sh and build_tool.sh first.
set -euo pipefail
cd "$(dirname "$0")/.."
kit=app/ghost-vr/data/kit
mkdir -p "$kit"
rm -f "${kit:?}"/*.zip
( cd pc/out/shell && zip -qr9X "$OLDPWD/$kit/shell.zip" . -x '.*' )
zip -qj9X "$kit/opencomposite.zip" pc/opencomposite/out/openvr_api.dll
zip -qj9X "$kit/uevr-loader.zip" pc/uevr_loader/out/version.dll
zip -qj9X "$kit/refw-settings.zip" pc/refw/ps5vr_settings.lua
# RE Engine plays its movies through Media Foundation, which Wine here doesn't have (pc/nullmedia)
zip -qj9X "$kit/mfreadwrite.zip" pc/nullmedia/out/MFReadWrite.dll
# kit012's Wine with its wininet fixed (pc/winefix): laid over the stock copies (tiles.js applyWininetFix)
zip -qj9X "$kit/wininet-fix.zip" pc/winefix/out/wininet.dll
# PS5XR changes since the runtime parts on the release (tiles.js applyRuntimeFix): laid over every
# runtime and tile, so a fix doesn't cost players the whole 300 MB runtime again.
fix=$(mktemp -d)
mkdir -p "$fix/win/wine/lib/wine/x86_64-unix"
cp pc/wineopenxr/out-unix/wineopenxr.prx "$fix/win/wine/lib/wine/x86_64-unix/"
( cd "$fix" && zip -qr9X "$OLDPWD/$kit/runtime-fix.zip" win )
rm -rf "$fix"
[[ -f engine/out/gv-tool.elf ]] && cp engine/out/gv-tool.elf "$kit/"
# Mozilla's CA list, the date and hash Playden pins, for Steam's TLS (gv_steam.cpp).
ca=$kit/cacert.pem
ca_hash=a41b5d356aea97a529fe27e0f7316d2f9d946d75927476cf9cf1b90637d00505
[[ "$(shasum -a 256 "$ca" 2>/dev/null | cut -d' ' -f1)" == "$ca_hash" ]] || curl -fsSL https://curl.se/ca/cacert-2026-09-25.pem -o "$ca"
[[ "$(shasum -a 256 "$ca" | cut -d' ' -f1)" == "$ca_hash" ]] || { echo "cacert.pem hash mismatch" >&2; exit 1; }
ls -la "$kit"
