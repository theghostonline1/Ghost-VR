#!/bin/sh
# Configures FFmpeg 7.1.1 for winedmo.dll (static, x86_64 Windows): the containers and codecs games' movies use
# through Media Foundation (Unreal's WmfMedia, Unity's WindowsVideoMedia), decoded on the CPU.
# Run in refs/ffmpeg/build-mingw-dmo: ffmpeg-configure.sh <refs/ffmpeg>
r=$1
"$r/ffmpeg-7.1.1/configure" --prefix="$r/install-mingw-dmo" --target-os=mingw32 --arch=x86_64 \
  --cross-prefix=x86_64-w64-mingw32- --enable-cross-compile --disable-everything --disable-programs \
  --disable-doc --disable-network --disable-autodetect --disable-debug --enable-static --disable-shared \
  --enable-demuxer='asf,mov,matroska,avi,mpegps,mpegts,mpegvideo,bink,wav,ogg,mp3,flac,aac' \
  --enable-decoder='wmv1,wmv2,wmv3,vc1,wmav1,wmav2,wmapro,wmavoice,wmalossless,h264,hevc,mpeg4,mpeg1video,mpeg2video,vp8,vp9,theora,aac,mp3,mp2,vorbis,opus,flac,pcm_s16le,pcm_f32le,bink,binkaudio_dct,binkaudio_rdft,adpcm_ms,adpcm_ima_wav' \
  --enable-parser='vc1,h264,hevc,aac,mpeg4video,mpegvideo,mpegaudio,vp8,vp9,vorbis,opus,flac' \
  --enable-protocol=file --enable-swscale --enable-swresample \
  --disable-avdevice --disable-avfilter --enable-w32threads --disable-pthreads \
  --extra-cflags="-O2 -ffile-prefix-map=$r/="
