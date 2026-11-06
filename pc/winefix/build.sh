#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# Wine fixes for the kit012 runtime (Wine 11.17), laid over players' runtimes and tiles at app start
# (app tiles.js applyWininetFix, engine/build_kit.sh wininet-fix.zip):
#   wininet-children-lock.patch   a handle's list of children changed and walked under one lock
#                                 (Google Earth VR crashed in invalidate_handle, reports 52, 55, 66)
# Builds out/wininet.dll from Wine 11.17's source with the patch: Homebrew bison (3.x) and
# x86_64-w64-mingw32-gcc, and about 600 MB free for the source and the build.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
work=${WORK:-$(mktemp -d)}
cd "$work"
[[ -d wine-wine-11.17 ]] || { curl -fsSL -o wine.tar.gz https://gitlab.winehq.org/wine/wine/-/archive/wine-11.17/wine-wine-11.17.tar.gz && tar xzf wine.tar.gz && rm wine.tar.gz; }
( cd wine-wine-11.17 && patch -p1 -N < "$here/wininet-children-lock.patch" ) || true
mkdir -p build && cd build
export PATH=/opt/homebrew/opt/bison/bin:$PATH
[[ -f Makefile ]] || ../wine-wine-11.17/configure --enable-archs=x86_64 --without-x --without-freetype --without-gnutls \
  --without-cups --without-gstreamer --without-pulse --without-sane --without-usb --without-v4l2 --without-vulkan \
  --without-opencl --without-pcap --without-krb5 --without-netapi --without-sdl --without-capi --without-gphoto \
  --without-oss --without-coreaudio --without-inotify --without-unwind --without-dbus --without-fontconfig --without-gettext >/dev/null
make -j8 dlls/wininet/x86_64-windows/wininet.dll >/dev/null
x86_64-w64-mingw32-strip -o "$here/out/wininet.dll" dlls/wininet/x86_64-windows/wininet.dll
ls -la "$here/out/wininet.dll"
