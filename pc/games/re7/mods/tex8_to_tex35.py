#!/usr/bin/env python3
"""RE Engine texture: the DirectX 11 build's .tex.8 container to the DirectX 12
(ray tracing) build's .tex.35, for RESIDENT EVIL 7 mods made for the old build.

  tex8_to_tex35.py IN.tex.8.x64 OUT.tex.35.STM

The pixel data (and its DXGI format) is the same in both; only the header
differs: v35 counts mip headers by size (16 bytes each) and adds the swizzle
fields (unused on PC: zero, then the 7 and 1 real files carry).
"""
import struct, sys

src = open(sys.argv[1], 'rb').read()
magic, version, width, height, depth, mips, images, fmt, swizzle, cube = struct.unpack_from('<4sIHHHBBIiI', src, 0)
if magic != b'TEX\0' or version != 8:
    sys.exit('not a .tex.8 file')
mip_headers = [struct.unpack_from('<QII', src, 0x20 + 16 * i) for i in range(mips * images)]
head = 0x28 + 16 * len(mip_headers)
out = bytearray(struct.pack('<4sIHHHBBIiIBBHBBHHH', b'TEX\0', 35, width, height, depth, images, 16 * mips,
                            fmt, swizzle, cube, 0, 0, 0, 0, 0, 0, 7, 1))
first = min(h[0] for h in mip_headers)
for offset, pitch, size in mip_headers:
    out += struct.pack('<QII', offset - first + head, pitch, size)
out += src[first:]
open(sys.argv[2], 'wb').write(out)
print('%dx%d format %d, %d mip(s): %d -> %d bytes' % (width, height, fmt, mips, len(src), len(out)))
