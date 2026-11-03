#!/bin/sh
# Builds MFReadWrite.dll (x86_64 PE), a Media Foundation source reader on
# FFmpeg for prospero-win games (mfreadwrite_ffmpeg.c). FFmpeg comes from
# ../refs/ffmpeg/install-mingw (a static mingw build: ASF/MP4/MKV/AVI/Bink
# demuxers, WMV/VC-1/H.264/HEVC/MPEG-4 and WMA/AAC/MP3 decoders).
set -e
cd "$(dirname "$0")"
ff=${FFMPEG_MINGW:-../refs/ffmpeg/install-mingw}
mkdir -p out
x86_64-w64-mingw32-gcc -O2 -s -shared -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -std=gnu11 \
    -I"$ff/include" -o out/MFReadWrite.dll mfreadwrite_ffmpeg.c \
    -L"$ff/lib" -lavformat -lavcodec -lswscale -lswresample -lavutil \
    -lmfplat -lmfuuid -lole32 -luuid -lbcrypt -luser32 -lm -static-libgcc -static \
    -Wl,--enable-stdcall-fixup,--kill-at
ls -la out/MFReadWrite.dll
x86_64-w64-mingw32-objdump -p out/MFReadWrite.dll | grep "DLL Name"
