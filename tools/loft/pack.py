# SPDX-License-Identifier: GPL-3.0-or-later
"""Pack six Cycles faces and depth into one little-endian resource for PS VR2."""
import sys
import zlib
from pathlib import Path
from PIL import Image

source, destination = map(Path, sys.argv[1:])
depth = (source/'depth').read_bytes()
if len(depth) != 6*256*256*2:
    raise ValueError('incomplete depth bake')
with destination.with_suffix('.tmp').open('wb') as out:
    out.write(b'GVRLOFT2')
    out.write(depth)
    encoder = zlib.compressobj(5)
    for side in range(6):
        face = Image.open(source/f'{side}.png').convert('RGB')
        if face.size != (2560,2560):
            raise ValueError('expected a 2560 square')
        out.write(encoder.compress(face.tobytes()))
    out.write(encoder.flush())
destination.with_suffix('.tmp').replace(destination)
