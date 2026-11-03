#!/usr/bin/env python3
"""Give the direct-memory layer in the kit's ntdll.prx a larger run table.

  patch_ntdll_runs.py NTDLL.PRX TOOL [capacity]

prospero-win's pw_wine_dmem backs Wine's committed memory with the console's
direct memory and keeps one table entry per run of it, in a static array of
32768 (wine/ps5/pw_wine_dmem_ps5.c). A game that commits in many small pieces
fills it while most memory is still free, and every commit after that fails:
Half-Life: Alyx filled it at 1.7 GB, and its shader reflection, then the game,
failed out of memory. The call that hands the table to pw_wine_dmem_init now
goes to code in the text segment's padding that maps a larger table (6 MB of
flexible memory for 262144 runs) and falls back to the static one if that
mapping fails.

The module is the signed ntdll.prx of Playden's kit 0.12 runtime (f729534);
the offsets are checked before anything is written. TOOL is the boilerplate's
ps5-native-tool, which takes the ELF out of the signed module and signs the
result again. The file is patched in place.
"""
import os, struct, subprocess, sys

CALL_SITE = 0x63855        # lea runs(%rip),%rdx ; mov $0x8000,%ecx   (12 bytes)
STATIC_RUNS = 0x1893c0
GOT_MMAP = 0xa19e8         # the module's mmap import
CAVE = 0x71640
RUN_SIZE = 24

prx, tool = sys.argv[1], sys.argv[2]
cap = int(sys.argv[3]) if len(sys.argv) > 3 else 262144
elf = prx + '.elf'
subprocess.run([tool, 'self', '--extract', '--file', prx, '--out', elf], check=True, stdout=subprocess.DEVNULL)
d = bytearray(open(elf, 'rb').read())

phoff = struct.unpack_from('<Q', d, 0x20)[0]
phentsize, phnum = struct.unpack_from('<HH', d, 0x36)
def phdr(i):
    o = phoff + i * phentsize
    return o, struct.unpack_from('<IIQQQQQQ', d, o)
text = None
for i in range(phnum):
    o, (ptype, flags, off, va, pa, fsz, msz, align) = phdr(i)
    if ptype == 1 and va == 0 and flags & 1:
        text = (o, off, fsz)
assert text, 'no text segment'
ph_o, text_off, text_fsz = text
fo = lambda va: text_off + va

expect = bytes.fromhex('488d15645b1200b900800000')
if d[fo(CALL_SITE):fo(CALL_SITE) + 12] != expect:
    os.unlink(elf)
    sys.exit('%s: unexpected code at the call site, not patched' % prx)
assert text_fsz <= CAVE and not any(d[fo(CAVE):fo(CAVE) + 0x80]), 'cave not free'

c = bytearray()
def rip(target, insn_len_after_disp=0):
    # displacement relative to the end of the instruction being built (disp is its last field + imm)
    return struct.pack('<i', target - (CAVE + len(c) + 4 + insn_len_after_disp))
c += b'\x57\x56\x41\x50'                                   # push rdi, rsi, r8 (stack 16-aligned for the call)
c += b'\x31\xff'                                           # xor edi,edi        addr = NULL
c += b'\xbe' + struct.pack('<I', cap * RUN_SIZE)           # mov esi,bytes
c += b'\xba\x03\x00\x00\x00'                               # mov edx,PROT_READ|PROT_WRITE
c += b'\xb9\x02\x10\x00\x00'                               # mov ecx,MAP_PRIVATE|MAP_ANON
c += b'\x41\xb8\xff\xff\xff\xff'                           # mov r8d,-1
c += b'\x45\x31\xc9'                                       # xor r9d,r9d
c += b'\xff\x15'; c += rip(GOT_MMAP)                       # call *mmap
c += b'\x41\x58\x5e\x5f'                                   # pop r8, rsi, rdi
c += b'\x48\x83\xf8\xff'                                   # cmp rax,-1
c += b'\x74\x09'                                           # je static
c += b'\x48\x89\xc2'                                       # mov rdx,rax
c += b'\xb9' + struct.pack('<I', cap)                      # mov ecx,capacity
c += b'\xc3'                                               # ret
c += b'\x48\x8d\x15'; c += rip(STATIC_RUNS)                # static: lea runs(%rip),%rdx
c += b'\xb9\x00\x80\x00\x00'                               # mov ecx,0x8000
c += b'\xc3'
d[fo(CAVE):fo(CAVE) + len(c)] = c

call = b'\xe8' + struct.pack('<i', CAVE - (CALL_SITE + 5)) + b'\x0f\x1f\x80\x00\x00\x00\x00'
d[fo(CALL_SITE):fo(CALL_SITE) + 12] = call

new_size = CAVE + len(c)
struct.pack_into('<QQ', d, ph_o + 0x20, new_size, new_size)   # p_filesz, p_memsz
open(elf, 'wb').write(d)
subprocess.run([tool, 'self', '--sign', '--in', elf, '--out', prx], check=True, stdout=subprocess.DEVNULL)
os.unlink(elf)
print('ntdll.prx: run table of %d (cave %d bytes at 0x%x)' % (cap, len(c), CAVE))
