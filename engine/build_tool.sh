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
# 7-Zip's C code (public domain) for gv_unpack7z.c: a 7z unpacked as it is read, outside the app's heap
lzma=third_party/lzma
lzma_src=(gv_unpack7z.c $lzma/{7zArcIn,7zBuf,7zCrc,7zCrcOpt,7zDec,7zStream,Bcj2,Bra,Bra86,CpuArch,Delta,LzmaDec,Lzma2Dec}.c)
# what CircuitLord's Titanfall 2 VR makes from the player's own game (gv_vpkpatch.c): bzip2 for its patches and LZHAM's
# decoder, C++ without its library, for the game's archives
bz=third_party/bzip2
bz_src=(gv_vpkpatch.c $bz/{blocksort,bzlib,compress,crctable,decompress,huffman,randtable}.c)
bz_flags=(-I$bz -DBZ_NO_STDIO)
lzham=third_party/lzham
lzham_src=(gv_lzham.cpp $lzham/lzham_{assert,checksum,huffman_codes,lzbase,lzdecomp,lzdecompbase,mem,polar_codes,prefix_coding,symbol_codec,vector}.cpp)
lzham_flags=(-std=gnu++17 -O2 -fno-exceptions -fno-rtti -fno-strict-aliasing -fno-threadsafe-statics -DNDEBUG -I. -I$lzham -w)
objects=$(mktemp -d)
trap 'rm -rf "$objects"' EXIT
# lzham_objects <compiler>: one object per source, all at once; fails when one does
lzham_objects() {
    local source running=()
    rm -f "$objects"/*.o
    for source in "${lzham_src[@]}"; do
        "$1" "${lzham_flags[@]}" -c "$source" -o "$objects/$(basename "$source" .cpp).o" & running+=($!)
    done
    for source in "${running[@]}"; do wait "$source"; done
}
# SQLite (ps4/payload/sqlite, as TGOVR has it) for gv_mod.h's one number in the console's list of titles; a computer has its own
sqlite=../ps4/payload/sqlite
sqlite_flags=(-Os -w -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_OMIT_WAL -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_OMIT_DEPRECATED
              -DSQLITE_OMIT_PROGRESS_CALLBACK -DSQLITE_OMIT_SHARED_CACHE -DSQLITE_OMIT_AUTOINIT -DSQLITE_DQS=0 -DSQLITE_TEMP_STORE=3 -DSQLITE_OMIT_JSON
              -ffunction-sections -fdata-sections)
if [[ $what != ps5 ]]; then
    lzham_objects c++
    cc -std=gnu11 -O2 -Wall -Wextra -Ithird_party "${jxr_flags[@]}" "${bz_flags[@]}" -w ${GV_TOOL_CFLAGS:-} gv_tool.c "${jxr_src[@]}" "${lzma_src[@]}" "${bz_src[@]}" "$objects"/*.o -lsqlite3 -o "${GV_TOOL_OUT:-out/gv-tool}"
fi
if [[ $what != mac ]]; then
    sdk=$(python3 ../tools/helper_sdk.py)
    export LLVM_CONFIG=${LLVM_CONFIG:-/opt/homebrew/opt/llvm@18/bin/llvm-config}
    export PS5_CLANG=${PS5_CLANG:-/opt/homebrew/opt/llvm@18/bin/clang}
    [[ out/sqlite3.o -nt $sqlite/sqlite3.c && out/sqlite3.o -nt build_tool.sh ]] || "$sdk/bin/prospero-clang" "${sqlite_flags[@]}" -c $sqlite/sqlite3.c -o out/sqlite3.o
    lzham_objects "$sdk/bin/prospero-clang++"
    "$sdk/bin/prospero-clang" -std=gnu11 -O2 -DGV_CONSOLE=1 -Ithird_party "${jxr_flags[@]}" "${bz_flags[@]}" -w gv_tool.c "${jxr_src[@]}" "${lzma_src[@]}" "${bz_src[@]}" "$objects"/*.o out/sqlite3.o \
        -Wl,--gc-sections -lkernel_sys -lSceUserService -lSceSystemService -lSceAppInstUtil -o out/gv-tool.elf
    "$sdk/bin/prospero-strip" out/gv-tool.elf 2>/dev/null || true
    python3 ../tools/helper_fw.py out/gv-tool.elf
fi
ls -la out
