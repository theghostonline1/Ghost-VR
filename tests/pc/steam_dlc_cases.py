# SPDX-License-Identifier: GPL-3.0-or-later
"""DepotDownloader depot.config cases for tests/pc/test_steam_dlc.c: protobuf-net's DepotConfigStore (field 1 a map of
depot id to manifest id, one {1: depot, 2: manifest} entry each) in raw deflate, as .NET's DeflateStream writes it, made
with every block kind zlib has (stored, fixed and dynamic Huffman, several blocks). <n>.config and the ids in <n>.ids."""
import random
import sys
import zlib


def varint(n):
    out = b""
    while True:
        b, n = n & 0x7F, n >> 7
        if n:
            out += bytes([b | 0x80])
        else:
            return out + bytes([b])


def entry(depot, manifest, extra=False, swapped=False):
    key, value = b"\x08" + varint(depot), b"\x10" + varint(manifest)
    body = value + key if swapped else key + value
    if extra:
        body += b"\x18" + varint(7) + b"\x22\x03abc"   # fields a newer writer could add: skipped
    return b"\x0a" + varint(len(body)) + body


def main(out):
    rng = random.Random(692)
    plans = [(0, 9, zlib.Z_DEFAULT_STRATEGY), (1, 9, zlib.Z_DEFAULT_STRATEGY), (5, 9, zlib.Z_FIXED),
             (20, 0, zlib.Z_DEFAULT_STRATEGY), (20, 1, zlib.Z_HUFFMAN_ONLY), (20, 9, zlib.Z_DEFAULT_STRATEGY),
             (60, 6, zlib.Z_RLE), (150, 9, zlib.Z_DEFAULT_STRATEGY), (400, 9, zlib.Z_FIXED),
             (500, 1, zlib.Z_DEFAULT_STRATEGY)]
    for n, (count, level, strategy) in enumerate(plans):
        depots = rng.sample(range(10, 3_000_000), count)
        body = b"".join(entry(d, rng.getrandbits(63), extra=(i % 7 == 3), swapped=(i % 5 == 1))
                        for i, d in enumerate(depots))
        if n == 2:
            body = b"\x10" + varint(99) + body          # a top-level field that isn't the map: skipped
        z = zlib.compressobj(level, zlib.DEFLATED, -15, 9, strategy)
        data = z.compress(body[: len(body) // 2]) + z.flush(zlib.Z_FULL_FLUSH) + z.compress(body[len(body) // 2:])
        data += z.flush()
        with open(f"{out}/{n}.config", "wb") as f:
            f.write(data)
        with open(f"{out}/{n}.ids", "w") as f:
            f.write(" ".join(map(str, depots[:512])) + "\n")


if __name__ == "__main__":
    main(sys.argv[1])
