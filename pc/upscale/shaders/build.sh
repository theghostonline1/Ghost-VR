#!/usr/bin/env bash
# The upscaler's shaders to DXBC (cs_5_0, which every DirectX 12 device runs), as the checked-in up_shaders.h and, for the
# QSSR back end, qssr_shaders.h; and its shader for DirectX 11 games to SPIR-V, qssr_vk.h (glslang and spirv-tools).
#   VKD3D_COMPILER=<vkd3d-compiler> build.sh [out dir]        vkd3d 1.17 or newer (2.2 was used)
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
out=${1:-$here/..}
compiler=${VKD3D_COMPILER:-$(command -v vkd3d-compiler || echo "$HOME/Developer/ext-ref/vkd3d/vkd3d-2.2/build/vkd3d-compiler")}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$here"
# one <header> <what the shaders include> <shader>...
one() {
    local header=$1 common=$2 s; shift 2
    for s in "$@"; do "$compiler" -x hlsl -b dxbc-tpf -p cs_5_0 -e main -o "$tmp/$s" "$s.hlsl"; done
    python3 - "$tmp" "$here" "$common" "$@" > "$tmp/h" <<'PY'
import hashlib, os, sys
tmp, here, common, *names = sys.argv[1:]
h = hashlib.sha256(b''.join(open(os.path.join(here, f + '.hlsl'), 'rb').read() for f in [common] + names))
print('/* Made by shaders/build.sh from the .hlsl files there: do not edit. Sources: sha256 %s */' % h.hexdigest())
for s in names:
    d = open(os.path.join(tmp, s), 'rb').read()
    print('static const unsigned char up_%s[%d] = {' % (s, len(d)))
    for i in range(0, len(d), 24):
        print('    ' + ','.join(str(b) for b in d[i:i + 24]) + ',')
    print('};')
PY
    mv "$tmp/h" "$out/$header"
}
one up_shaders.h common take wide cells
one qssr_shaders.h qssr qssr_in qssr_out
glslangValidator -V --target-env vulkan1.0 -o "$tmp/vk.spv" qssr_vk.comp > /dev/null
spirv-val --target-env vulkan1.0 "$tmp/vk.spv"
glslangValidator -V --target-env vulkan1.0 --vn qssr_vk_spv -o "$tmp/vk" qssr_vk.comp > /dev/null
{ echo "/* Made by shaders/build.sh from qssr_vk.comp there: do not edit. Sources: sha256 $(shasum -a 256 qssr_vk.comp | cut -d' ' -f1) */"
  grep -v '^[[:space:]]*//' "$tmp/vk" | sed 's/^const uint32_t/static const uint32_t/'; } > "$out/qssr_vk.h"
