#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# gv_tool.c for the Mac (out/gv-tool, what the preview's dev bridge runs) and the console
# (out/gv-tool.elf, the payload the app sends).   build_tool.sh [mac|ps5|all]
set -euo pipefail
cd "$(dirname "$0")"
what=${1:-all}
mkdir -p out
# jxrlib's decoder, for clip thumbnails (its own flags, as its Makefile has them)
jxr=third_party/jxrlib
jxr_src=($jxr/image/sys/{adapthuff,image,strcodec,strPredQuant,strTransform,perfTimerANSI}.c
         $jxr/image/decode/{decode,postprocess,segdec,strdec,strInvTransform,strPredQuantDec,JXRTranscode}.c
         $jxr/image/encode/{encode,segenc,strenc,strFwdTransform,strPredQuantEnc}.c
         $jxr/jxrgluelib/{JXRGlue,JXRMeta,JXRGluePFC,JXRGlueJxr}.c)
jxr_flags=(-I$jxr -I$jxr/common/include -I$jxr/image/sys -I$jxr/jxrgluelib -D__ANSI__ -DDISABLE_PERF_MEASUREMENT
           -include $jxr/prelude.h)
if [[ $what != ps5 ]]; then
    cc -std=gnu11 -O2 -Wall -Wextra -Ithird_party "${jxr_flags[@]}" -w ${GV_TOOL_CFLAGS:-} gv_tool.c "${jxr_src[@]}" -o "${GV_TOOL_OUT:-out/gv-tool}"
fi
if [[ $what != mac ]]; then
    sdk=${PS5_PAYLOAD_SDK:-$HOME/ps5sdk/opt/ps5-payload-sdk}
    export LLVM_CONFIG=${LLVM_CONFIG:-/opt/homebrew/opt/llvm@18/bin/llvm-config}
    export PS5_CLANG=${PS5_CLANG:-/opt/homebrew/opt/llvm@18/bin/clang}
    "$sdk/bin/prospero-clang" -std=gnu11 -O2 -DGV_CONSOLE=1 -Ithird_party "${jxr_flags[@]}" -w gv_tool.c "${jxr_src[@]}" \
        -lkernel_sys -lSceUserService -lSceSystemService -lSceAppInstUtil -o out/gv-tool.elf
    "$sdk/bin/prospero-strip" out/gv-tool.elf 2>/dev/null || true
fi
ls -la out
