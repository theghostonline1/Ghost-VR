#!/usr/bin/env bash
# The upscaler's shaders to DXBC (cs_5_0, which every DirectX 12 device runs), as the checked-in up_shaders.h.
#   VKD3D_COMPILER=<vkd3d-compiler> build.sh [out.h]        vkd3d 1.17 or newer (2.2 was used)
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
out=${1:-$here/../up_shaders.h}
compiler=${VKD3D_COMPILER:-$(command -v vkd3d-compiler || echo "$HOME/Developer/ext-ref/vkd3d/vkd3d-2.2/build/vkd3d-compiler")}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$here"
for s in take wide cells; do
    "$compiler" -x hlsl -b dxbc-tpf -p cs_5_0 -e main -o "$tmp/$s" "$s.hlsl"
done
python3 - "$tmp" "$here" > "$tmp/h" <<'PY'
import hashlib, os, sys
tmp, here = sys.argv[1:]
h = hashlib.sha256(b''.join(open(os.path.join(here, f), 'rb').read() for f in ('common.hlsl', 'take.hlsl', 'wide.hlsl', 'cells.hlsl')))
print('/* Made by shaders/build.sh from the .hlsl files there: do not edit. Sources: sha256 %s */' % h.hexdigest())
for s in ('take', 'wide', 'cells'):
    d = open(os.path.join(tmp, s), 'rb').read()
    print('static const unsigned char up_%s[%d] = {' % (s, len(d)))
    for i in range(0, len(d), 24):
        print('    ' + ','.join(str(b) for b in d[i:i + 24]) + ',')
    print('};')
PY
mv "$tmp/h" "$out"
