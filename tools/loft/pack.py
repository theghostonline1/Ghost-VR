# SPDX-License-Identifier: GPL-3.0-or-later
"""Pack six Cycles faces and depth into one little-endian resource for PS VR2.

The faces are JPEGs at quality 95 without chroma subsampling: 11 MB where zlib took 54, and 44 dB or better
against what Cycles wrote. Every copy of the app carries this file, also for the people who never open the loft.
"""
import io
import struct
import sys
from pathlib import Path
from PIL import Image

source, destination = map(Path, sys.argv[1:])
depth = (source/'depth').read_bytes()
if len(depth) != 6*256*256*2:
    raise ValueError('incomplete depth bake')
with destination.with_suffix('.tmp').open('wb') as out:
    out.write(b'GVRLOFT3')
    out.write(depth)
    for side in range(6):
        face = Image.open(source/f'{side}.png').convert('RGB')
        if face.size != (2560, 2560):
            raise ValueError('expected a 2560 square')
        jpeg = io.BytesIO()
        face.save(jpeg, 'JPEG', quality=95, subsampling=0, optimize=True)
        out.write(struct.pack('<I', len(jpeg.getvalue())) + jpeg.getvalue())
destination.with_suffix('.tmp').replace(destination)
