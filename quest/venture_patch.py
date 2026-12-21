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

Every Venture version's exe has its own table in BUILDS, keyed by its sha256: the offsets are that build's, and an
exe with no table is refused. A newer Venture (tools/upstream/venture_check.py) gets a table of its own with the same
changes found in its code, minus any the new version no longer needs; the older tables stay, so their builds can be
made again. The tables below SITES and CODE are 0.2.5.1's.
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
    0x0B2B52: "reserve_arena: the size it reserves, records and logs",
    0x0B8ABF: "choose: the arena's top for grow-down mappings",
    0x0B8C81: "choose: the arena's end for the first-fit scan",
    0x0B8D1E: "choose: the arena's end for the final bounds check",
}
# The game's xrPollEvent: Venture refuses a buffer whose type isn't XR_TYPE_EVENT_DATA_BUFFER or whose next isn't null.
# Headset runtimes take it, and games rely on that: one that doesn't reset the type after an event never hears that its
# session is ready, so it draws nothing (Mario 64 MR's Pico build). Venture writes the whole buffer before it reads it.
CODE = {
    0x0E3CB5D: ("833810" "750b" "4883780800" "0f848d000000", "833810" "9090" "4883780800" "90e98d000000",
                "xrPollEvent: take the buffer as it comes"),
    # sync_fd_chain (hle/vulkan/sync_fd.cpp): Venture serves Android's SYNC_FD itself and takes its bit out of the host's
    # export request, which leaves one with no handle types. Legal Vulkan, but Wine's win32u (kit012's too) then calls
    # vkGetFenceFdKHR, which isn't loaded: Open Brush 2.33 died in vkCreateFence. The entry becomes one nobody reads.
    0x0D3ACF0: ("b8f7ffffff" "eb05" "b8efffffff" "214110", "eb05" "9090909090" "c70100000000" "6690",
                "sync_fd_chain: no export request for the host"),
}


def main(src, dst):
    data = bytearray(open(src, "rb").read())
    digest = hashlib.sha256(data).hexdigest()
    if digest not in BUILDS:
        known = ", ".join(b["version"] for b in BUILDS.values())
        raise SystemExit(f"{src}: sha256 {digest} is no venture-runtime.exe with a table here ({known}): add one to BUILDS")
    sites, code = BUILDS[digest]["sites"], BUILDS[digest]["code"]
    for offset, what in sites.items():
        rex, opcode = data[offset], data[offset + 1]
        imm = struct.unpack_from("<Q", data, offset + 2)[0]
        if rex not in (0x48, 0x49) or not 0xB8 <= opcode <= 0xBF or imm != ARENA:
            raise SystemExit(f"offset {offset:#x} ({what}) is not movabs 1 TiB")
        struct.pack_into("<Q", data, offset + 2, NEW_ARENA)
    for offset, (old, new, what) in code.items():
        old, new = bytes.fromhex(old), bytes.fromhex(new)
        if data[offset:offset + len(old)] != old:
            raise SystemExit(f"offset {offset:#x} ({what}) is {data[offset:offset + len(old)].hex()}")
        data[offset:offset + len(old)] = new
    tmp = dst + ".arena"
    open(tmp, "wb").write(data)
    here = os.path.dirname(os.path.abspath(__file__))
    subprocess.run([sys.executable, os.path.join(here, "jitmap", "add_import.py"), tmp, dst,
                    "ghostvr_jitmap.dll", "ghostvr_jitmap_sections"], check=True)
    os.remove(tmp)
    print(f"{dst}: Venture {BUILDS[digest]['version']}, arena {NEW_ARENA >> 30} GiB at {len(sites)} sites, "
          f"{len(code)} code changes, jitmap import added")


# venture-runtime.exe's sha256 (the release's release-files.json lists the same) -> what changes in it
BUILDS = {
    "34d08e88317bc7c4f0a2d3204c301ce06fb8804fa01866eaefb2c185b7339bdf": {"version": "0.2.5.1", "sites": SITES, "code": CODE},
}

if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
