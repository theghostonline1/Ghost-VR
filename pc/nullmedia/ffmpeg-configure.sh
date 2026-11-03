#!/bin/sh
# Configures FFmpeg 7.1.1 for MFReadWrite.dll (static, x86_64 Windows, only
# what games' movies use). Run in refs/ffmpeg/build-mingw: ffmpeg-configure.sh <refs/ffmpeg>
r=$1
"$r/ffmpeg-7.1.1/configure" --prefix="$r/install-mingw" --target-os=mingw32 --arch=x86_64 \
  --cross-prefix=x86_64-w64-mingw32- --enable-cross-compile --disable-everything --disable-programs \
  --disable-doc --disable-network --disable-autodetect --disable-debug --enable-static --disable-shared \
  --enable-demuxer='asf,mov,matroska,avi,mpegps,mpegts,bink,wav' \
  --enable-decoder='wmv1,wmv2,wmv3,vc1,wmav1,wmav2,wmapro,wmavoice,wmalossless,h264,hevc,mpeg4,aac,mp3,pcm_s16le,bink,binkaudio_dct,binkaudio_rdft,adpcm_ms' \
  --enable-parser='vc1,h264,hevc,aac,mpeg4video' --enable-protocol=file --enable-swscale --enable-swresample \
  --disable-avdevice --disable-avfilter --enable-w32threads --disable-pthreads \
  --extra-cflags="-O2 -ffile-prefix-map=$r/="
