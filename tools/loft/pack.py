# SPDX-License-Identifier: GPL-3.0-or-later
"""Pack six Cycles faces and depth into one little-endian resource for PS VR2."""
import sys
from pathlib import Path
from PIL import Image

source, destination = map(Path, sys.argv[1:])
depth = (source/'depth').read_bytes()
if len(depth) != 6*128*128*2:
    raise ValueError('incomplete depth bake')
with destination.with_suffix('.tmp').open('wb') as out:
    out.write(b'GVRLOFT1')
    out.write(depth)
    for side in range(6):
        face = Image.open(source/f'{side}.png').convert('RGB')
        if face.size != (1280,1280):
            raise ValueError('expected a 1280 square')
        out.write(face.tobytes())
destination.with_suffix('.tmp').replace(destination)
