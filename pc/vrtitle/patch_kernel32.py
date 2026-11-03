#!/usr/bin/env python3
"""Make Wine's kernel32 IsBadReadPtr/IsBadWritePtr safe on the PS5.

  patch_kernel32.py <app>/win/wine/lib/wine/x86_64-windows/kernel32.dll

Wine probes the memory under SEH: it reads (and for IsBadWritePtr writes)
the bytes and returns TRUE if that faults. On the PS5 the system modules and
Wine's own .prx modules are execute-only, and reading execute-only memory is
not a fault Wine can catch: the kernel ends the process (SYSTEM_XO_VIOLATION).
RESIDENT EVIL 7 calls IsBadReadPtr on such an address the first time it runs
(with no system save yet), and the console closed it every time.

Both functions are replaced in place by a loop over VirtualQuery: TRUE unless
every region in the range is committed with a readable (or writable)
protection, the way Windows answers, and the memory is never touched.
"""
import struct, sys

MEM_COMMIT = 0x1000
READABLE = 0x02 | 0x04 | 0x08 | 0x20 | 0x40 | 0x80   # PAGE_READONLY .. PAGE_EXECUTE_WRITECOPY
WRITABLE = 0x04 | 0x08 | 0x40 | 0x80


def pe(data):
    off = struct.unpack_from('<I', data, 0x3c)[0]
    nsec = struct.unpack_from('<H', data, off + 6)[0]
    osz = struct.unpack_from('<H', data, off + 20)[0]
    opt = off + 24
    secs = [struct.unpack_from('<8sIIII', data, opt + osz + i * 40) for i in range(nsec)]

    def file_off(rva):
        for _, vsize, va, rsize, raw in secs:
            if va <= rva < va + max(vsize, rsize):
                return rva - va + raw
        raise ValueError(hex(rva))
    return opt, file_off


def cstr(data, at):
    return data[at:data.index(b'\0', at)].decode()


def exports(data, opt, file_off):
    rva = struct.unpack_from('<I', data, opt + 112)[0]
    d = file_off(rva)
    nfunc, nname, funcs, names, ords = struct.unpack_from('<IIIII', data, d + 20)
    out = {}
    for i in range(nname):
        name = cstr(data, file_off(struct.unpack_from('<I', data, file_off(names) + 4 * i)[0]))
        index = struct.unpack_from('<H', data, file_off(ords) + 2 * i)[0]
        out[name] = struct.unpack_from('<I', data, file_off(funcs) + 4 * index)[0]
    return out


def import_slot(data, opt, file_off, dll, func):
    rva = struct.unpack_from('<I', data, opt + 120)[0]
    d = file_off(rva)
    while True:
        lookup, _, _, name, thunk = struct.unpack_from('<IIIII', data, d)
        if not name:
            raise KeyError(dll)
        if cstr(data, file_off(name)).lower() == dll:
            i = 0
            while True:
                entry = struct.unpack_from('<Q', data, file_off(lookup or thunk) + 8 * i)[0]
                if not entry:
                    raise KeyError(func)
                if not entry >> 63 and cstr(data, file_off(entry & 0x7fffffff) + 2) == func:
                    return thunk + 8 * i
                i += 1
        d += 20


def probe(at, slot, mask):
    """IsBad*Ptr(ptr, size) at RVA `at`, VirtualQuery's import slot at `slot`."""
    c = bytearray()
    def jcc(op):           # short jump, patched later
        c.extend([op, 0]); return len(c) - 1
    def land(pos):
        c[pos] = len(c) - pos - 1
    c += b'\x48\x85\xd2'; ret0 = jcc(0x74)            # test rdx,rdx; je ret0
    c += b'\x48\x85\xc9'; ret1 = jcc(0x74)            # test rcx,rcx; je ret1
    c += b'\x53\x56\x57\x48\x83\xec\x50'              # push rbx/rsi/rdi; sub rsp,0x50
    c += b'\x48\x89\xce\x48\x8d\x3c\x11'              # mov rsi,rcx; lea rdi,[rcx+rdx]
    c += b'\x48\x39\xf7'; bad1 = jcc(0x76)            # cmp rdi,rsi; jbe bad (wraps)
    loop = len(c)
    c += b'\x48\x89\xf1\x48\x8d\x54\x24\x20'          # mov rcx,rsi; lea rdx,[rsp+0x20]
    c += b'\x41\xb8\x30\x00\x00\x00'                  # mov r8d,sizeof(MEMORY_BASIC_INFORMATION)
    c += b'\xff\x15' + struct.pack('<i', slot - (at + len(c) + 6))   # call [VirtualQuery]
    c += b'\x48\x85\xc0'; bad2 = jcc(0x74)            # test rax,rax; je bad
    c += b'\x81\x7c\x24\x40' + struct.pack('<I', MEM_COMMIT); bad3 = jcc(0x75)  # State
    c += b'\x8b\x44\x24\x44'                          # mov eax,Protect
    c += b'\xa9\x01\x01\x00\x00'; bad4 = jcc(0x75)    # PAGE_NOACCESS|PAGE_GUARD
    c += bytes([0xa8, mask]); bad5 = jcc(0x74)        # test al,mask
    c += b'\x48\x8b\x74\x24\x20\x48\x03\x74\x24\x38'  # rsi = BaseAddress + RegionSize
    c += b'\x48\x39\xfe\x72' + bytes([(loop - (len(c) + 5)) & 0xff])     # cmp rsi,rdi; jb loop
    c += b'\x31\xc0'; out = jcc(0xeb)                 # xor eax,eax; jmp out
    for p in (bad1, bad2, bad3, bad4, bad5):
        land(p)
    c += b'\xb8\x01\x00\x00\x00'                      # bad: mov eax,1
    land(out)
    c += b'\x48\x83\xc4\x50\x5f\x5e\x5b\xc3'          # add rsp,0x50; pop rdi/rsi/rbx; ret
    land(ret0); c += b'\x31\xc0\xc3'
    land(ret1); c += b'\xb8\x01\x00\x00\x00\xc3'
    return bytes(c)


def main():
    path = sys.argv[1]
    data = bytearray(open(path, 'rb').read())
    opt, file_off = pe(data)
    exp = exports(data, opt, file_off)
    slot = import_slot(data, opt, file_off, 'kernelbase.dll', 'VirtualQuery')
    for name, mask in (('IsBadReadPtr', READABLE), ('IsBadWritePtr', WRITABLE)):
        at = exp[name]
        code = probe(at, slot, mask)
        if data[file_off(at):file_off(at) + 2] == code[:2] and \
                data[file_off(at):file_off(at) + len(code)] == code:
            print(name, 'already patched')
            continue
        # The original body is a 0x130-byte SEH function; the new one fits in it.
        if data[file_off(at):file_off(at) + 3] != b'\x48\x81\xec' or len(code) > 0x100:
            sys.exit('%s: unexpected code at 0x%x, not patched' % (name, at))
        data[file_off(at):file_off(at) + len(code)] = code
        print('%s at 0x%x: %d bytes' % (name, at, len(code)))
    open(path, 'wb').write(data)


main()
