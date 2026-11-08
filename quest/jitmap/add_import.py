#!/usr/bin/env python3
"""Add one DLL import to a PE32+ exe, so the loader maps that DLL before the exe runs.

  add_import.py IN.exe OUT.exe DLL FUNCTION

A new section holds a copy of the import descriptors plus one for DLL (one
import, FUNCTION by name); the import directory points at it. The old
descriptors, their thunks and the IAT stay where they are. Bound imports and
the certificate table are dropped, since both describe the old file.
"""
import struct, sys

def align(n, a):
    return (n + a - 1) // a * a

def main(src, dst, dll, function):
    data = bytearray(open(src, "rb").read())
    pe = struct.unpack_from("<I", data, 0x3c)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise SystemExit("not a PE file")
    coff = pe + 4
    nsec, = struct.unpack_from("<H", data, coff + 2)
    opt_size, = struct.unpack_from("<H", data, coff + 16)
    opt = coff + 20
    if struct.unpack_from("<H", data, opt)[0] != 0x20b:
        raise SystemExit("not PE32+")
    sec_align, file_align = struct.unpack_from("<II", data, opt + 32)
    headers_size, = struct.unpack_from("<I", data, opt + 60)
    dirs = opt + 112
    table = opt + opt_size
    if any(data[table + i * 40:table + i * 40 + 8].rstrip(b"\0") == b".gvimp" for i in range(nsec)):
        raise SystemExit("already patched")
    first_raw = min(struct.unpack_from("<I", data, table + i * 40 + 20)[0] for i in range(nsec)
                    if struct.unpack_from("<I", data, table + i * 40 + 20)[0])
    new_header = table + nsec * 40
    if new_header + 40 > min(headers_size, first_raw):
        raise SystemExit("no room for another section header")

    def rva_to_off(rva):
        for i in range(nsec):
            va, vsize, raw_size, raw = (struct.unpack_from("<I", data, table + i * 40 + 12)[0],
                                        struct.unpack_from("<I", data, table + i * 40 + 8)[0],
                                        struct.unpack_from("<I", data, table + i * 40 + 16)[0],
                                        struct.unpack_from("<I", data, table + i * 40 + 20)[0])
            if va <= rva < va + max(vsize, raw_size):
                return raw + rva - va
        raise SystemExit(f"rva {rva:#x} outside the sections")

    imp_rva, imp_size = struct.unpack_from("<II", data, dirs + 8)
    old = []
    at = rva_to_off(imp_rva)
    while data[at:at + 20] != b"\0" * 20:
        old.append(bytes(data[at:at + 20]))
        at += 20

    last = max(range(nsec), key=lambda i: struct.unpack_from("<I", data, table + i * 40 + 12)[0])
    last_va, = struct.unpack_from("<I", data, table + last * 40 + 12)
    last_vsize, = struct.unpack_from("<I", data, table + last * 40 + 8)
    va = align(last_va + last_vsize, sec_align)

    # descriptors, then the new import's lookup table, IAT, hint/name and DLL name
    desc_size = (len(old) + 2) * 20
    ilt = va + desc_size
    iat = ilt + 16
    hint = iat + 16
    name_rva = align(hint + 2 + len(function) + 1, 2)
    body = bytearray()
    body += b"".join(old)
    body += struct.pack("<IIIII", ilt, 0, 0, name_rva, iat)
    body += b"\0" * 20
    body += struct.pack("<QQ", hint, 0) + struct.pack("<QQ", hint, 0)
    body += struct.pack("<H", 0) + function.encode() + b"\0"
    body += b"\0" * (name_rva - va - len(body))
    body += dll.encode() + b"\0"
    vsize = len(body)

    # the certificate table is the file's tail; the new section takes its place
    cert_off, cert_size = struct.unpack_from("<II", data, dirs + 4 * 8)
    if cert_off and cert_off + cert_size == len(data):
        del data[cert_off:]
    struct.pack_into("<II", data, dirs + 4 * 8, 0, 0)
    struct.pack_into("<II", data, dirs + 11 * 8, 0, 0)  # bound imports
    raw = align(len(data), file_align)
    data += b"\0" * (raw - len(data))
    data += body + b"\0" * (align(vsize, file_align) - vsize)

    characteristics = 0x40 | 0x40000000 | 0x80000000  # initialized data, read, write
    struct.pack_into("<8sIIIIIIHHI", data, new_header, b".gvimp", vsize, va, align(vsize, file_align), raw,
                     0, 0, 0, 0, characteristics)
    struct.pack_into("<H", data, coff + 2, nsec + 1)
    struct.pack_into("<I", data, opt + 56, align(va + vsize, sec_align))  # SizeOfImage
    struct.pack_into("<II", data, dirs + 8, va, desc_size)
    open(dst, "wb").write(data)
    print(f"{dst}: {len(old)} imports + {dll}!{function}, section .gvimp at {va:#x}")

if __name__ == "__main__":
    if len(sys.argv) != 5:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
