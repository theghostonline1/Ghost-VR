#!/usr/bin/env bash
# Builds wineopenxr.prx (the Unix side, PS5XR inside) on macOS the way
# prospero-win v0.2.0 links its Wine PRXs (tools/build_wine_ps5.sh link_prx):
# payload SDK v0.42, clang 18, boilerplate 3059751's module tool and layout.
#
#   build_unix.sh <out dir>
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
pcvr=$(cd -- "$here/.." && pwd)
pw=$pcvr/prospero-win-src   # the locked prospero-win revision, unpatched (deps.sh)
ps5xr=${PS5XR_ROOT:-$( [ -d "$pcvr/ps5xr" ] && echo "$pcvr/ps5xr" || echo "$pcvr/../ps5xr" )}
core=${GVR_CORE:-$pcvr/../core}
foundation=$pcvr/refs/boilerplate-3059751
export PS5_PAYLOAD_SDK=$pcvr/refs/sdk/ps5-payload-sdk
export LLVM_CONFIG=${LLVM_CONFIG:-/opt/homebrew/opt/llvm@18/bin/llvm-config}
export PS5_CLANG=${PS5_CLANG:-/opt/homebrew/opt/llvm@18/bin/clang}
sdk=$PS5_PAYLOAD_SDK
tool=$foundation/build/host/ps5-native-tool
pie=$foundation/tooling/native/ps5-pie.ld
radv_inc=${RADV_INCLUDE:-$pcvr/refs/Vulkan-Headers/include}
out=$1
obj=$out/obj
# GV_REMOTE_LIB=remote/build/ps5/libgv_remote.a (remote/build_ps5.sh): also carry the
# WiVRn remote headset. psvr2.c's psvr2_* names become hmd_psvr2_*, the library's
# remote_psvr2_*, and psvr2_dispatch.c (remote/tools/gen_psvr2_dispatch.py) picks
# the remote one when the tile sets GV_REMOTE=1. Links the SDK's libc++ and the
# PS5 OpenSSL libcrypto (GV_PS5_OPENSSL).
remote_lib=${GV_REMOTE_LIB:-}
ssl=${GV_PS5_OPENSSL:-$HOME/ps5sdk/opt/ps5-payload-sdk/target/user/homebrew}
rm -rf -- "$obj"; mkdir -p "$obj" "$out/ps5lib"
cc=(sh "$foundation/tooling/prospero-clang18")
flags=(-DPS5XR_HOSTED=1 -DPS5XR_QSSR=1 -std=gnu11 -O2 -fPIC -ffunction-sections -fdata-sections -w
       -I"$ps5xr/runtime/src" -I"$core" -I"$ps5xr/third_party/openxr/include" -I"$radv_inc"
       -I"$pw/wine/ps5" -I"$here" ${PS5XR_CFLAGS:-})
objects=()
extra_srcs=()
if [ -n "$remote_lib" ]; then
    python3 "$pcvr/../remote/tools/gen_psvr2_dispatch.py" "$ps5xr/runtime/src/psvr2.h" "$obj/dispatch" >/dev/null
    extra_srcs=("$obj/dispatch/psvr2_dispatch.c")
fi
for src in "$ps5xr"/runtime/src/*.c "$core"/*.c "$pcvr/upscale/qssr/qssr.c" "$here/unix/bridge_unix.c" "$pw/wine/ps5/pw_wine_prx.c" ${extra_srcs[@]+"${extra_srcs[@]}"}; do
    o=$obj/$(basename "$src" .c).o
    rename=()
    [ -n "$remote_lib" ] && [ "$(basename "$src")" = psvr2.c ] && rename=(-include "$obj/dispatch/hmd_rename.h")
    "${cc[@]}" "${flags[@]}" ${rename[@]+"${rename[@]}"} -c "$src" -o "$o" &
    objects+=("$o")
    while [ "$(jobs -r | wc -l)" -ge 3 ]; do wait -n; done
done
wait
python3 "$pw/tools/gen_prx_descriptor.py" "$obj/desc.c" __wine_unix_call_funcs __wine_unix_call_wow64_funcs \
    wineopenxr_shutdown wineopenxr_pad
"${cc[@]}" -std=c11 -O2 -fPIC -I"$pw/wine/ps5" -include stdint.h -include stddef.h -include pw_wine_prx.h \
    -c "$obj/desc.c" -o "$obj/desc.o"
objects+=("$obj/desc.o")
for library in libm libpthread libunwind; do
    [ -f "$out/ps5lib/$library.a" ] || "$sdk/bin/llvm-ar" rcs "$out/ps5lib/$library.a"
done
# Only libkernel.so for the kernel: the SDK's stand-ins (libkernel_stub_weak.so is
# libkernel_web.sprx) and libkernel_sys/_web define the same symbols, and lld
# binds each import to whichever the glob happens to list first.
sdk_libs=()
for library in "$sdk"/target/lib/*.so; do
    case ${library##*/} in *_stub_weak.so|libkernel_sys.so|libkernel_web.so) ;; *) sdk_libs+=("$library") ;; esac
done
"$sdk/bin/prospero-lld" --shared -Bsymbolic -T "$pie" -T "$pw/wine/ps5/prx_eh_frame.ld" --eh-frame-hdr \
    -soname wineopenxr.prx -z defs --warn-unresolved-symbols -L"$out/ps5lib" \
    -o "$out/wineopenxr.shared.elf" "${objects[@]}" \
    ${remote_lib:+"$remote_lib" "$sdk/target/lib/libc++.a" "$sdk/target/lib/libc++abi.a" "$sdk/target/lib/libc++experimental.a" "$ssl/lib/libcrypto.a"} \
    "$sdk/target/lib/libunwind.a" \
    --as-needed "${sdk_libs[@]}" 2> "$out/link.log" || { cat "$out/link.log"; exit 1; }
grep -i "undefined" "$out/link.log" | sed 's/^/  /' | head -40 || true
# A game process can't load WebKit's private libScePosixForWebKit.sprx: one import from it and the
# prx doesn't load at all (11-13, Earth: Wine called into nothing). remote/ps5/gv_libc_shims.c covers
# what the SDK's stubs put there.
readelf=$("$LLVM_CONFIG" --bindir)/llvm-readelf
if "$readelf" -d "$out/wineopenxr.shared.elf" | grep -q "libScePosixForWebKit"; then
    echo "wineopenxr.prx imports libScePosixForWebKit.sprx, which a title can't load:" >&2
    "$readelf" --dyn-syms "$out/wineopenxr.shared.elf" | awk '$7=="UND"{print $8}' | sort -u > "$out/und.txt"
    "$readelf" --dyn-syms "$sdk/target/lib/libScePosixForWebKit.so" | awk '$7!="UND"{print "  " $8}' | sort -u | grep -Fxf <(sed 's/^/  /' "$out/und.txt") >&2 || true
    exit 1
fi
"$tool" link --module --in "$out/wineopenxr.shared.elf" --out "$out/wineopenxr.elf" \
    --stub-dir "$sdk/target/lib" --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name wineopenxr.prx
"$tool" self --sign --in "$out/wineopenxr.elf" --out "$out/wineopenxr.prx"
ls -la "$out/wineopenxr.prx"
