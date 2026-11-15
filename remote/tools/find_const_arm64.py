#!/usr/bin/env python3
"""Finds a 64-bit constant in an arm64 ELF, stored raw or built in one register
by MOVZ/MOVK (how clang emits WiVRn's protocol_version). Exit 0 if found."""
import struct
import sys


def main():
    path, value = sys.argv[1], int(sys.argv[2], 16)
    data = open(path, 'rb').read()
    raw = data.find(struct.pack('<Q', value))
    halves = [(value >> (16 * hw)) & 0xffff for hw in range(4)]
    found = []
    for off in range(0, len(data) - 3, 4):
        ins = struct.unpack_from('<I', data, off)[0]
        # 64-bit MOVZ (opc 10) or MOVK (opc 11): sf=1, 100101, hw, imm16, Rd
        if (ins >> 23) != 0b110100101 or (ins >> 21) & 3 != 0:
            continue
        if (ins >> 5) & 0xffff != halves[0]:
            continue
        rd, need = ins & 31, {1, 2, 3}
        for nxt in range(off + 4, min(off + 32, len(data) - 3), 4):
            k = struct.unpack_from('<I', data, nxt)[0]
            if (k >> 23) == 0b111100101 and k & 31 == rd:
                hw = (k >> 21) & 3
                if (k >> 5) & 0xffff == halves[hw]:
                    need.discard(hw)
            if not need:
                found.append(off)
                break
    if raw < 0 and not found:
        print(f'{value:016x}: NOT in {path}')
        return 1
    where = ([f'raw@{raw:#x}'] if raw >= 0 else []) + [f'movz@{o:#x}' for o in found]
    print(f'{value:016x}: found in {path.rsplit("/", 1)[-1]} ({", ".join(where[:4])})')
    return 0


if __name__ == '__main__':
    sys.exit(main())
