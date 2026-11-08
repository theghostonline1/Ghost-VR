#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Patch Venture's venture-runtime.exe for the PS5 (prospero-win).

  venture_patch.py IN.exe OUT.exe

1. Its guest arena: Venture reserves 1 TiB for guest memory and libraries
   (core/address_space.cpp, State::arena_size). The console has under 1 TiB of
   address space, so every guest mapping fell back to a reservation of its own:
   Wine's 16 GiB area filled up and then commits failed, and a mapping across two
   reservations couldn't be committed at all. The arena becomes 384 GiB. Nothing
   above 1 TiB can be reserved on the console, and in a tile (the shared Wine,
   kit012) its DLLs sit at 0x8FFE730000, so the largest gap is 511.95 GiB: a
   512 GiB arena (the first try, 11-08) fitted in the xrtest Wine but not in a
   tile, and Venture then retried it on every guest mapping (half a million
   failed reservations in 7 minutes, each logged by Wine) and fell back to a
   reservation per mapping until the game's allocations failed. 384 GiB leaves
   room for the JIT pool (64 GiB) and Venture's 32 GiB heap arena at
   0x8700000000 beside it. Library slots (a quarter of the arena plus
   64 x 4 GiB = 352 GiB) still end inside it. Only the four places that use
   arena_size change; the 1 TiB limits on stack, guard and alignment sizes stay.
2. The jitmap shim: an import of ghostvr_jitmap.dll, so it is loaded before the
   exe runs (quest/jitmap/add_import.py).

Only Venture 0.2.0.1's exe is accepted (by hash): the offsets are that build's.
"""
import hashlib
import os
import struct
import subprocess
import sys

ARENA = 1 << 40
NEW_ARENA = 384 << 30
# file offsets of `movabs reg, 0x10000000000` that load State::arena_size
SITES = {
    0x0AE502: "reserve_arena: the size it reserves, records and logs",
    0x0B42DF: "choose: the arena's top for grow-down mappings",
    0x0B44A1: "choose: the arena's end for the first-fit scan",
    0x0B453E: "choose: the arena's end for the final bounds check",
}


def main(src, dst):
    data = bytearray(open(src, "rb").read())
    digest = hashlib.sha256(data).hexdigest()
    if digest != EXPECTED:
        raise SystemExit(f"{src}: sha256 {digest}, not Venture 0.2.0.1's venture-runtime.exe")
    for offset, what in SITES.items():
        rex, opcode = data[offset], data[offset + 1]
        imm = struct.unpack_from("<Q", data, offset + 2)[0]
        if rex not in (0x48, 0x49) or not 0xB8 <= opcode <= 0xBF or imm != ARENA:
            raise SystemExit(f"offset {offset:#x} ({what}) is not movabs 1 TiB")
        struct.pack_into("<Q", data, offset + 2, NEW_ARENA)
    tmp = dst + ".arena"
    open(tmp, "wb").write(data)
    here = os.path.dirname(os.path.abspath(__file__))
    subprocess.run([sys.executable, os.path.join(here, "jitmap", "add_import.py"), tmp, dst,
                    "ghostvr_jitmap.dll", "ghostvr_jitmap_sections"], check=True)
    os.remove(tmp)
    print(f"{dst}: arena {NEW_ARENA >> 30} GiB at {len(SITES)} sites, jitmap import added")


# venture-runtime.exe in Venture-windows64.zip v0.2.0.1 (its release-files.json lists the same hash)
EXPECTED = "6463394d5e4a1e8727957f61981ebe749318aef13141f4d72ea6f0f03e759763"

if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
