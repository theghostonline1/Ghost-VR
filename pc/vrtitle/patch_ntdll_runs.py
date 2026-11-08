#!/usr/bin/env python3
"""Give the direct-memory layer in the runtime's ntdll.prx a larger run table.

  patch_ntdll_runs.py NTDLL.PRX TOOL [capacity]

prospero-win's pw_wine_dmem backs Wine's committed memory with the console's
direct memory and keeps one table entry per run of it, in a static array of
32768 (wine/ps5/pw_wine_dmem_ps5.c, still 32768 in prospero-win 0.3 and
Playden's kit 0.20). A game that commits in many small pieces fills it while
most memory is still free, and every commit after that fails: Half-Life: Alyx
filled it at 1.7 GB, and its shader reflection, then the game, failed out of
memory. The call that hands the table to pw_wine_dmem_init now goes to code in
the text segment's padding that maps a larger table (6 MB of flexible memory
for 262144 runs) and falls back to the static one if that mapping fails.

Any runtime build: the call site is found by its code (lea table(%rip),%rdx;
mov $0x8000,%ecx; mov $1,%r8d, once in the module), the module's mmap import
by its symbol (the NID of "mmap" in the dynamic relocations), the cave right
after the text segment's last byte. Nothing is written unless all three are
found exactly once. TOOL is the boilerplate's ps5-native-tool, which takes the
ELF out of the signed module and signs the result again. The file is patched
in place; a module already patched is left as it is.
"""
import base64, hashlib, os, re, struct, subprocess, sys

RUN_SIZE = 24
SITE = re.compile(re.escape(b'\x48\x8d\x15') + b'(....)' + re.escape(b'\xb9\x00\x80\x00\x00\x41\xb8\x01\x00\x00\x00'),
                  re.S)


def nid(name):
    h = hashlib.sha1(name.encode() + bytes.fromhex('518D64A635DED8C1E6B039B1C3E55230')).digest()[:8][::-1]
    return base64.b64encode(h, b'+-').decode()[:11]


def import_slots(d, phs, name):
    """GOT slots the dynamic relocations bind to NAME (by NID, as Sony's modules name imports)."""
    def fo(va):
        for p in phs:
            if p[0] == 1 and p[3] <= va < p[3] + p[5]:
                return va - p[3] + p[2]
        raise ValueError(hex(va))
    dyn = next(p for p in phs if p[0] == 2)
    tags = {}
    for o in range(dyn[2], dyn[2] + dyn[5], 16):
        t, v = struct.unpack_from('<qQ', d, o)
        tags.setdefault(t, v)
    strtab, symtab, want, out = fo(tags[5]), fo(tags[6]), {name, nid(name)}, set()
    for at, size in ((tags.get(0x17), tags.get(2, 0)), (tags.get(7), tags.get(8, 0))):
        for o in range(fo(at), fo(at) + size, 24) if at else ():
            off, info, _ = struct.unpack_from('<QQq', d, o)
            if info >> 32:
                st = struct.unpack_from('<I', d, symtab + (info >> 32) * 24)[0]
                if d[strtab + st:d.index(b'\0', strtab + st)].decode(errors='replace').split('#')[0] in want:
                    out.add(off)
    return sorted(out)


prx, tool = sys.argv[1], sys.argv[2]
cap = int(sys.argv[3]) if len(sys.argv) > 3 else 262144
elf = prx + '.elf'
subprocess.run([tool, 'self', '--extract', '--file', prx, '--out', elf], check=True, stdout=subprocess.DEVNULL)
d = bytearray(open(elf, 'rb').read())

phoff = struct.unpack_from('<Q', d, 0x20)[0]
phentsize, phnum = struct.unpack_from('<HH', d, 0x36)
phs = [struct.unpack_from('<IIQQQQQQ', d, phoff + i * phentsize) for i in range(phnum)]
text = next(((phoff + i * phentsize, p[2], p[5]) for i, p in enumerate(phs) if p[0] == 1 and p[3] == 0 and p[1] & 1),
            None)
assert text, 'no text segment'
ph_o, text_off, text_fsz = text
fo = lambda va: text_off + va


def refuse(why):
    os.unlink(elf)
    sys.exit('%s: %s, not patched' % (prx, why))


sites = [m for m in SITE.finditer(d, text_off, text_off + text_fsz)]
if not sites:
    # Already patched: the site is a call into the cave at the old end of the text.
    os.unlink(elf)
    print('ntdll.prx: no static run table call (already patched?), left as it is')
    sys.exit(0)
if len(sites) != 1:
    refuse('%d run table call sites' % len(sites))
CALL_SITE = sites[0].start() - text_off
STATIC_RUNS = CALL_SITE + 7 + struct.unpack('<i', sites[0].group(1))[0]
slots = import_slots(d, phs, 'mmap')
if len(slots) != 1:
    refuse('mmap import slots %s' % [hex(x) for x in slots])
GOT_MMAP = slots[0]
CAVE = ((text_fsz + 15) & ~15) + 16   # a 16-byte gap after the text, as the first (console-run) patch had
following = min(p[3] for p in phs if p[0] == 1 and p[3] > 0)
if CAVE + 0x80 > following or any(d[fo(text_fsz):fo(CAVE) + 0x80]):
    refuse('no free padding after the text segment')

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
print('ntdll.prx: run table of %d (site 0x%x, table 0x%x, mmap slot 0x%x, cave %d bytes at 0x%x)' %
      (cap, CALL_SITE, STATIC_RUNS, GOT_MMAP, len(c), CAVE))
