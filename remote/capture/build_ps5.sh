#!/bin/sh
# Builds gv-capture.elf, Ghost VR's capture helper payload (gv_capture_proto.h):
# the server (gv_capture_server.c) over Avcap2 (../ps5/gv_avcap.c), with the PS5
# payload SDK (the same one Ghost Stream's engine builds with).
#   remote/capture/build_ps5.sh  ->  remote/build/ps5/gv-capture.elf
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
SDK=${PS5_PAYLOAD_SDK:-$HOME/ps5-payload-sdk-install}
CC=$SDK/bin/prospero-clang
export LLVM_CONFIG=${LLVM_CONFIG:-/opt/homebrew/opt/llvm@18/bin/llvm-config}
OUT=$HERE/../build/ps5
mkdir -p "$OUT"
GV=$(cd "$HERE/../.." && pwd)
"$CC" -std=gnu11 -O2 -Wall -Wno-unused-function -ffile-prefix-map="$GV/=" -I"$SDK/target/include" \
	"$HERE/gv_capture_main.c" "$HERE/gv_capture_server.c" "$HERE/../ps5/gv_avcap.c" \
	-DGV_AVCAP_KERNEL_FW -lkernel_sys -lpthread -o "$OUT/gv-capture.elf"
echo "built $OUT/gv-capture.elf ($(wc -c <"$OUT/gv-capture.elf" | tr -d ' ') bytes)"
