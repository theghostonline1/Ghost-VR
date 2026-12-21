#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Gives a built winegstreamer.dll (64-bit) video decoders that take no Direct3D device manager from the game's program.

Wine's H.264, WMV and other video decoders say they are D3D9 and D3D11 aware and, given a manager
(MFT_MESSAGE_SET_D3D_MANAGER), hand out their pictures in D3D11 textures. A program that calls a decoder itself then
reads each one through a staging copy, and on the console DXVK's allocation of that copy failed: G-Rebels (/gvr 686,
Unreal 5.7's Electra player: program -> winegstreamer -> mf -> mfplat -> d3d11) died at "EXCEPTION_ACCESS_VIOLATION
reading address 0x40", its movie's sound playing and the picture black. Such a player now gets a decoder without a
graphics card's help, as on many a PC: MF_SA_D3D_AWARE and MF_SA_D3D11_AWARE are 0 and a manager is E_NOTIMPL, so it
takes the pictures in memory and uploads them itself.

Everyone else keeps the kit's decoder: Media Foundation's own players (mf.dll) in a Direct3D 12 game need the textures,
Playden's Mark of the Deep showed black without them on the console (prospero-win 28327e8; its patch 0486 has the same
switch for D3D11 games, PW_MEDIA_NO_D3D11).

patches/1904 is this in C. Here the decoders' IMFTransform table gets two entries of ours, GetAttributes and ProcessMessage,
in front of Wine's: they look at who calls, by the return address and the program's image (PEB). Their code goes into the
.buildid section, a page with 53 bytes in it. Nothing else in the file changes, and what isn't found writes nothing.

  patch_d3d_manager.py <in.dll> <out.dll>"""
import re, struct, sys

AWARE = {'MF_SA_D3D_AWARE': '295ca3ea5e778e489b61b3283e49583b', 'MF_SA_D3D11_AWARE': 'c84f6b20f9fc514cafe39764369e33a0'}
# process_message: a manager (message 2, r8 not 0) from the program: E_NOTIMPL; the rest: jmp Wine's (11111111)
# get_attributes: call Wine's (22222222); from the program: SetUINT32(D3D_AWARE (33333333), 0), SetUINT32(D3D11_AWARE (44444444), 0)
CODE = bytes.fromhex(
    '83fa02752d4d85c074284c8b142465488b042560000000488b40104929c2448b583c468b5c18504d39da7306b801400080c3'
    'e911111111534883ec204889d3e82222222285c078514c8b54242865488b042560000000488b40104929c2448b583c468b5c'
    '18504d39da732c488b0b488d15333333334531c0488b01ff90a8000000488b0b488d15444444444531c0488b01ff90a80000'
    '0031c04883c4205bc3')
GET_ATTRIBUTES, PROCESS_MESSAGE = 8, 23      # their places in IMFTransform's table
ROOM = 0x40                                  # where our code starts in .buildid


def pe(data):
    at = struct.unpack_from('<I', data, 0x3c)[0]
    machine, count = struct.unpack_from('<HH', data, at + 4)
    optional = struct.unpack_from('<H', data, at + 20)[0]
    if machine != 0x8664: raise SystemExit(f'not a 64-bit x86 DLL (machine {machine:#x})')
    base = struct.unpack_from('<Q', data, at + 24 + 24)[0]
    heads = [at + 24 + optional + 40 * i for i in range(count)]
    sections = {bytes(data[h:h + 8]).rstrip(b'\0').decode(): (h,) + struct.unpack_from('<IIII', data, h + 8) for h in heads}
    return base, sections      # name: (header's offset, virtual size, address, size in the file, offset in the file)


def address(sections, base, offset):
    for _, _, va, raw_size, raw in sections.values():
        if raw_size and raw <= offset < raw + raw_size: return base + va + offset - raw
    raise SystemExit(f'offset {offset:#x} is in no section')


def tables(data, base, sections):
    """The offsets of the decoders' IMFTransform tables: ProcessMessage is the function with the allocator's
    SetDirectXManager and UninitializeSampleAllocator one after the other."""
    # mov rcx, [rsi+A]; mov rdx, rdi; mov rax, [rcx]; call [rax+0x18]; test eax, eax; js T; mov rcx, [rsi+A]; mov rax, [rcx]; call [rax+0x20]
    found = list(re.finditer(rb'\x48\x8b\x8e(.{4})\x48\x89\xfa\x48\x8b\x01\xff\x50\x18\x85\xc0\x0f\x88.{4}\x48\x8b\x8e\1\x48\x8b\x01\xff\x50\x20', data, re.S))
    if len(found) != 1: raise SystemExit(f'SetDirectXManager in ProcessMessage: {len(found)} places')
    case = address(sections, base, found[0].start())
    _, size, text, _, _ = sections['.text']
    pointers = {}
    for name in ('.rdata', '.data'):
        _, _, _, raw_size, raw = sections[name]
        for o in range(raw, raw + raw_size, 8):
            value = struct.unpack_from('<Q', data, o)[0]
            if base + text <= value < base + text + size: pointers[o] = value
    start = max((v for v in pointers.values() if v <= case), default=0)
    if case - start > 0x400: raise SystemExit('ProcessMessage: no function starts above its manager case')
    out = [o - 8 * PROCESS_MESSAGE for o, v in pointers.items() if v == start]
    if not out or any(t + 8 * i not in pointers for t in out for i in range(26)) or len({pointers[t + 8 * GET_ATTRIBUTES] for t in out}) != 1:
        raise SystemExit('the decoders\' IMFTransform table: not as known')
    return out, pointers[out[0] + 8 * GET_ATTRIBUTES], start


def patch(data):
    data = bytearray(data)
    base, sections = pe(data)
    head, size, va, raw_size, raw = sections['.buildid']
    if size > ROOM and data[raw + ROOM:raw + ROOM + 8] == CODE[:8]: raise SystemExit('already patched')
    if size > ROOM or raw_size < ROOM + len(CODE) or any(data[raw + size:raw + raw_size]): raise SystemExit('.buildid: no room')
    where, get_attributes, process_message = tables(data, base, sections)
    code, here = bytearray(CODE), base + va + ROOM
    targets = {0x11111111: process_message, 0x22222222: get_attributes}
    for mark, guid in zip((0x33333333, 0x44444444), AWARE.values()):
        guid = bytes.fromhex(guid)
        if data.count(guid) != 1: raise SystemExit(f'an attribute\'s GUID is in the file {data.count(guid)} times')
        targets[mark] = address(sections, base, data.find(guid))
    for mark, target in targets.items():
        at = CODE.index(struct.pack('<I', mark))
        struct.pack_into('<i', code, at, target - (here + at + 4))
    data[raw + ROOM:raw + ROOM + len(code)] = code
    struct.pack_into('<I', data, head + 8, ROOM + len(code))                                             # its virtual size
    struct.pack_into('<I', data, head + 36, struct.unpack_from('<I', data, head + 36)[0] | 0x20000020)     # code, executable
    for table in where:
        struct.pack_into('<Q', data, table + 8 * PROCESS_MESSAGE, here)
        struct.pack_into('<Q', data, table + 8 * GET_ATTRIBUTES, here + 0x37)
    return bytes(data), len(where)


if __name__ == '__main__':
    if len(sys.argv) != 3: raise SystemExit(__doc__)
    source = open(sys.argv[1], 'rb').read()
    out, changed = patch(source)
    open(sys.argv[2], 'wb').write(out)
    print(f'{sys.argv[2]}: {changed} decoder tables, {sum(a != b for a, b in zip(source, out))} bytes changed')
