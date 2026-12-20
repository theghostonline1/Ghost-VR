#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Gives a built msvcr110, msvcr120 or concrt140.dll (64- or 32-bit, with patches/1902) a Context::Yield that yields.

Wine's does nothing (it says "fixme" once and returns), and Microsoft's parallel_for waits with it: each thread that has
asked another for a part of its range calls Context::Yield until the part comes. A PS5 runs a thread until it gives its
core up, so once as many threads wait as there are cores, the ones with the work never run. Fallout 4 VR stopped like
that after New Game (/gvr 674): 464 s of processor time in 37 s of clock, not even the shell's own heartbeat got a core.

Now it is SwitchToThread, and once a thread has been yielding for SPIN_FOR units of 1024 processor cycles (0.2 ms on a PS5:
one wait that isn't short), a Sleep(1) each time: then every other thread gets a core, of a lower priority too. A wait is
over once GAP units have gone by between two calls, 1 ms: parallel_for only yields once in 4000 turns of its loop, which
take 0.06 to 0.11 ms with every core busy. Ghost VR 1.4.4 had 0.064 ms here, took each of those for a new wait, never
slept, and the game hung as before (/gvr 682). Each thread has its own entry in a table of 32, by its id. Context::_SpinYield (a stub too)
is the same. patches/1903 is this in C, for the next full build of the DLLs (build.sh); this script makes it out of a DLL
that is already built, in the room the two stubs had. tests/pc/wineyield runs both on a simulated console scheduler.

  patch_yield.py <in.dll> <out.dll>"""
import struct, subprocess, sys, tempfile
from pathlib import Path

YIELD, SPIN = '?Yield@Context@Concurrency@@SAXXZ', '?_SpinYield@Context@Concurrency@@SAXXZ'
GAP, SPIN_FOR, THREADS = 1600, 300, 32

# `.org ROOM` is where _SpinYield starts: a jump back to the beginning, which the code steps over
X64 = '''
    .intel_syntax noprefix
yield:
    push rbx
    sub rsp, 0x20
    mov eax, dword ptr gs:[0x48]            # the thread's id, a multiple of 4
    lea rbx, [rip + TABLE]
    and eax, 0x7c
    lea rbx, [rbx + rax * 2]                # its entry: when it yielded last, when this wait began
    call now
    mov ecx, eax
    sub ecx, dword ptr [rbx]
    cmp ecx, GAP
    jbe 1f
    mov dword ptr [rbx + 4], eax
1:  sub eax, dword ptr [rbx + 4]
    cmp eax, SPIN_FOR
    jmp 2f
    .org ROOM, 0xcc
    .byte 0xe9
    .long yield - . - 4
2:  jae 3f
    call qword ptr [rip + SWITCH]
    jmp 4f
3:  push 1
    pop rcx
    call qword ptr [rip + SLEEP]
4:  call now
    mov dword ptr [rbx], eax
    add rsp, 0x20
    pop rbx
    ret
now:
    rdtsc
    shrd eax, edx, 10
    ret
'''
# no absolute address in it, so the DLL needs no relocation for it wherever it is loaded
X86 = '''
    .intel_syntax noprefix
yield:
    push ebx
    push esi
    call 1f
1:  pop ebx
    mov eax, dword ptr fs:[0x24]
    and eax, 0x7c
    lea esi, [ebx + eax * 2 + TABLE - 1b]
    rdtsc
    shrd eax, edx, 10
    mov ecx, eax
    sub ecx, dword ptr [esi]
    cmp ecx, GAP
    jbe 2f
    mov dword ptr [esi + 4], eax
2:  sub eax, dword ptr [esi + 4]
    cmp eax, SPIN_FOR
    jae 3f
    call dword ptr [ebx + SWITCH - 1b]
    jmp 4f
    .org ROOM, 0xcc
    .byte 0xe9
    .long yield - . - 4
3:  push 1
    call dword ptr [ebx + SLEEP - 1b]
4:  rdtsc
    shrd eax, edx, 10
    mov dword ptr [esi], eax
    pop esi
    pop ebx
    ret
'''


class Pe:
    def __init__(self, path):
        self.d = d = bytearray(Path(path).read_bytes())
        self.pe = pe = struct.unpack_from('<I', d, 0x3c)[0]
        count, optional = struct.unpack_from('<H', d, pe + 6)[0], struct.unpack_from('<H', d, pe + 20)[0]
        self.opt = pe + 24
        self.x64 = struct.unpack_from('<H', d, self.opt)[0] == 0x20b
        self.sections = [struct.unpack_from('<8sIIII', d, self.opt + optional + 40 * i) for i in range(count)]
        self.dirs = self.opt + (112 if self.x64 else 96)

    def off(self, rva):
        for _, size, va, raw, at in self.sections:
            if va <= rva < va + max(size, raw):
                return at + rva - va
        raise SystemExit(f'{rva:#x} is in no section')

    def u32(self, rva):
        return struct.unpack_from('<I', self.d, self.off(rva))[0]

    def text(self, rva):
        at = self.off(rva)
        return bytes(self.d[at:self.d.index(b'\0', at)]).decode()

    def exports(self):
        at = self.u32_dir(0)
        n, funcs, names, ords = struct.unpack_from('<IIII', self.d, self.off(at) + 24)
        return {self.text(self.u32(names + 4 * i)):
                self.u32(funcs + 4 * struct.unpack_from('<H', self.d, self.off(ords + 2 * i))[0]) for i in range(n)}

    def u32_dir(self, index):
        return struct.unpack_from('<I', self.d, self.dirs + 8 * index)[0]

    def imports(self):
        out, at, width = {}, self.u32_dir(1), 8 if self.x64 else 4
        while self.u32(at + 12):
            names, slots = self.u32(at) or self.u32(at + 16), self.u32(at + 16)
            for i in range(1 << 16):
                v = struct.unpack_from('<Q' if self.x64 else '<I', self.d, self.off(names + i * width))[0]
                if not v:
                    break
                if not v >> (8 * width - 1):
                    out[self.text((v & 0x7fffffff) + 2)] = slots + i * width
            at += 20
        return out

    def drop_relocations(self, start, end):
        """The old code's absolute addresses (32-bit): the loader must not change the bytes that are there now."""
        at, size = struct.unpack_from('<II', self.d, self.dirs + 8 * 5)
        done, stop = 0, at + size
        while at < stop:
            page, block = self.u32(at), self.u32(at + 4)
            if not block:
                break
            for i in range(8, block, 2):
                o = self.off(at + i)
                entry = struct.unpack_from('<H', self.d, o)[0]
                if entry >> 12 and start <= page + (entry & 0xfff) < end:
                    struct.pack_into('<H', self.d, o, 0)
                    done += 1
            at += block
        return done

    def table(self, size):
        """Zeroed, writable room for the threads' entries: the rest of .data's last page."""
        for i, (name, virtual, va, raw, at) in enumerate(self.sections):
            if name.rstrip(b'\0') != b'.data':
                continue
            start = (virtual + 15) & ~15
            if start + size <= raw and not any(self.d[at + start:at + start + size]):
                header = self.opt + struct.unpack_from('<H', self.d, self.pe + 20)[0] + 40 * i
                struct.pack_into('<I', self.d, header + 8, start + size)
                return va + start
        raise SystemExit('no room for the table in .data')

    def checksum(self):
        at = self.opt + 64
        struct.pack_into('<I', self.d, at, 0)
        data = bytes(self.d) + b'\0' * (len(self.d) % 2)
        total = sum(struct.unpack(f'<{len(data) // 2}H', data))
        while total >> 16:
            total = (total & 0xffff) + (total >> 16)
        struct.pack_into('<I', self.d, at, total + len(self.d))


def assemble(source, x64, at, room, names):
    """The bytes of `source` as they are at the address `at`, the names being other addresses in the DLL."""
    tool = 'x86_64-w64-mingw32-' if x64 else 'i686-w64-mingw32-'
    with tempfile.TemporaryDirectory() as folder:
        s, o, e, b = (str(Path(folder) / f'yield.{x}') for x in 'soeb')
        Path(s).write_text(source + '\n')
        subprocess.run([tool + 'as', '--defsym', f'GAP={GAP}', '--defsym', f'SPIN_FOR={SPIN_FOR}', '--defsym', f'ROOM={room}', '-o', o, s], check=True)
        subprocess.run([tool + 'ld', '--image-base', '0', '-Ttext', hex(at), '-e', hex(at), '--disable-reloc-section', *[f'--defsym={k}={v:#x}' for k, v in names.items()],
                        '-o', e, o], check=True)
        subprocess.run([tool + 'objcopy', '-O', 'binary', '-j', '.text', e, b], check=True)
        return Path(b).read_bytes()


def patch(source, target):
    pe = Pe(source)
    d, names, slots = pe.d, pe.exports(), pe.imports()
    at, spin = names[YIELD], names[SPIN]
    old = bytes(d[pe.off(at):pe.off(at) + 32])
    # the stub: if (!once++) FIXME("()\n");   mov eax, [once]; lea edx, [rax + 1]; mov [once], edx; test eax, eax; jne
    stub = old[:2] == b'\x8b\x05' and old[6:11] == b'\x8d\x50\x01\x89\x15' if pe.x64 else old[:1] == b'\xa1' and old[5:10] == b'\x8d\x50\x01\x89\x15'
    if not stub or names.get('?_Yield@_Context@details@Concurrency@@SAXXZ', at) != at:
        raise SystemExit(f'{source}: its Context::Yield is not Wine\'s stub: {old.hex()}')
    # both functions, one after the other, up to the next one's aligned start
    end = spin + 0x20
    while not (end % 16 == 0 and d[pe.off(end) - 1] in (0x90, 0xc3)):
        end += 1
    if not at < spin < end <= at + 0xa0 or d[pe.off(spin)] != 0xf6:   # test byte ptr [channel], 1
        raise SystemExit(f'{source}: the stubs are not side by side ({at:#x}, {spin:#x}, {end:#x})')
    code = assemble(X64 if pe.x64 else X86, pe.x64, at, spin - at, {'SWITCH': slots['SwitchToThread'], 'SLEEP': slots['Sleep'], 'TABLE': pe.table(8 * THREADS)})
    if len(code) > end - at:
        raise SystemExit(f'{source}: no room ({len(code)} bytes into {end - at})')
    body = code.ljust(end - at, b'\xcc')
    d[pe.off(at):pe.off(at) + len(body)] = body
    dropped = pe.drop_relocations(at, end)
    pe.checksum()
    Path(target).write_bytes(d)
    print(f'{Path(source).name} ({"64" if pe.x64 else "32"}-bit): Context::Yield at {at:#x} gives way, {len(code)} bytes in {end - at}, {dropped} relocations dropped')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    patch(*sys.argv[1:])
