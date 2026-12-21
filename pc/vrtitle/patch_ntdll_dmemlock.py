#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Make the kit's ntdll.prx sleep while it waits for the lock of Wine's direct memory.

  patch_ntdll_dmemlock.py NTDLL.PRX TOOL

wine/ps5/pw_wine_dmem.c keeps Wine's anonymous memory under one lock and calls the kernel with it held
(allocate, map, protect, unmap, release). Whoever waits spins on `pause` and never gives its core up. A
PS5 title's threads are SCHED_FIFO at one priority, so when the holder sleeps in the kernel its core goes
to another thread, and once every core has a thread that wants memory too the holder never runs again:
the game stops for good with all cores busy (what Fallout 4 VR 688's log shows). With round-robin turns
(patch 0882) it isn't for good, but every waiter burns its whole turn.

A waiter now looks 200 times (4 us) and then sleeps 20 us at a time. Each inner loop
(1: pause; mov 0x40(%rdi),%eax; test %eax,%eax; jne 1b; jmp <take the lock>) becomes a jump to a thunk
after the text segment: it steps over the red zone (some of these functions are leaves), calls the shared
WAIT below and goes on to take the lock. WAIT keeps every register but eax, which the loop overwrites;
its usleep is the module's own import. The same change in C is pc/wine-kit/dmem-lock.patch.
Everything is found by pattern and checked before anything is written; a patched file is left as it is.
TOOL is the boilerplate's ps5-native-tool. Test: tests/pc/dmemlock runs the kits' own code.
"""
import base64, hashlib, os, struct, subprocess, sys

LOOP = bytes.fromhex('f3908b474085c075f7ebe5')          # the loop and the jump back to the exchange, 16 bytes before it
HEAD = bytes.fromhex('b80100000087474085c07506eb0d6690')  # mov $1,%eax; xchg %eax,0x40(%rdi); test; jne loop + 2; jmp out
PATCHED = bytes.fromhex('9090e9' '90909090')            # the jump sits where the exchange enters the loop, past its pause
# push rbp, rcx, rdx, rsi, rdi, r8-r11; 200 x (lock free? out : pause); keep ymm0-15; usleep(20) through the
# import slot (the 4 zero bytes after ff15); everything back; ret
WAIT = bytes.fromhex(
    '554889e55152565741504151415241534881ec200200004883e4e0b9c80000008b474085c00f8417010000f390ffc975efc5'
    'fc110424c5fc114c2420c5fc11542440c5fc115c2460c5fc11a42480000000c5fc11ac24a0000000c5fc11b424c0000000c5'
    'fc11bc24e0000000c57c11842400010000c57c118c2420010000c57c11942440010000c57c119c2460010000c57c11a42480'
    '010000c57c11ac24a0010000c57c11b424c0010000c57c11bc24e0010000bf14000000ff1500000000c5fc100424c5fc104c'
    '2420c5fc10542440c5fc105c2460c5fc10a42480000000c5fc10ac24a0000000c5fc10b424c0000000c5fc10bc24e0000000'
    'c57c10842400010000c57c108c2420010000c57c10942440010000c57c109c2460010000c57c10a42480010000c57c10ac24'
    'a0010000c57c10b424c0010000c57c10bc24e0010000488d65c0415b415a415941585f5e5a595dc3')
CALL = WAIT.index(bytes.fromhex('ff1500000000')) + 2
SALT = bytes.fromhex('518D64A635DED8C1E6B039B1C3E55230')


def nid(name):
    return base64.b64encode(hashlib.sha1(name.encode() + SALT).digest()[:8][::-1], b'+-')[:11]


def import_slot(d, segs, name):
    """The address of the pointer the loader fills in for a function the module imports."""
    loads = [s for s in segs if s[1] == 1]
    off = lambda va: next(s[3] + va - s[4] for s in loads if s[4] <= va < s[4] + s[6])
    dyn = next(s for s in segs if s[1] == 2)
    tags = {}
    for i in range(0, dyn[6], 16):
        tag, value = struct.unpack_from('<qQ', d, dyn[3] + i)
        tags.setdefault(tag, value)
    found = set()
    for table, size in ((7, 8), (0x17, 2)):
        for i in range(0, tags.get(size, 0), 24):
            slot, info, _ = struct.unpack_from('<QQq', d, off(tags[table]) + i)
            text = off(tags[5]) + struct.unpack_from('<I', d, off(tags[6]) + (info >> 32) * 24)[0]
            if info & 0xffffffff in (6, 7) and d[text:text + 11] == nid(name) and d[text + 11:text + 12] in (b'#', b'\0'):
                found.add(slot)
    if len(found) != 1:
        raise SystemExit('the import of %s: %d slots' % (name, len(found)))
    return found.pop()


def patch(d):
    phoff = struct.unpack_from('<Q', d, 0x20)[0]
    phentsize, phnum = struct.unpack_from('<HH', d, 0x36)
    segs = [(phoff + i * phentsize,) + struct.unpack_from('<IIQQQQQQ', d, phoff + i * phentsize) for i in range(phnum)]
    loads = [s for s in segs if s[1] == 1]
    text = next(s for s in loads if s[4] == 0 and s[2] & 1)
    ph_o, text_off, text_fsz = text[0], text[3], text[6]
    next_va = min(s[4] for s in loads if s[4] > 0)
    code = bytes(d[text_off:text_off + text_fsz])
    sites = []
    at = code.find(HEAD)
    while at >= 0:
        sites.append(at + len(HEAD))
        at = code.find(HEAD, at + 1)
    if sites and all(code[p:p + 3] + code[p + 7:p + 11] == PATCHED for p in sites):
        return 'already patched (%d waits)' % len(sites)
    if not 9 <= len(sites) <= 10 or any(code[p:p + 11] != LOOP for p in sites):
        raise SystemExit('the direct memory lock: %d waits, not all as known' % len(sites))
    slot = import_slot(d, segs, 'usleep')
    wait = (text_fsz + 15) & ~15
    c = bytearray(WAIT)
    struct.pack_into('<i', c, CALL, slot - (wait + CALL + 4))
    thunks = []
    for p in sites:
        here = wait + len(c)
        thunks.append(here)
        c += bytes.fromhex('488d642480')                                    # lea -0x80(%rsp),%rsp
        c += b'\xe8' + struct.pack('<i', wait - (here + 10))                # call WAIT
        c += bytes.fromhex('488da42480000000')                              # lea 0x80(%rsp),%rsp
        c += b'\xe9' + struct.pack('<i', p - 16 - (here + 23))              # jmp to the exchange
    end = wait + len(c)
    if end > next_va or any(d[text_off + text_fsz:text_off + end]):
        raise SystemExit('no room after the text segment')
    d[text_off + wait:text_off + end] = c
    for p, thunk in zip(sites, thunks):
        d[text_off + p:text_off + p + 11] = PATCHED[:3] + struct.pack('<i', thunk - (p + 7)) + PATCHED[3:]
    struct.pack_into('<QQ', d, ph_o + 0x20, end, end)                       # p_filesz, p_memsz
    return 'the direct memory lock: %d waits sleep (0x%x)' % (len(sites), wait)


def main():
    prx, tool = sys.argv[1], sys.argv[2]
    elf = prx + '.elf'
    subprocess.run([tool, 'self', '--extract', '--file', prx, '--out', elf], check=True, stdout=subprocess.DEVNULL)
    try:
        d = bytearray(open(elf, 'rb').read())
        what = patch(d)
        if not what.startswith('already'):
            open(elf, 'wb').write(d)
            subprocess.run([tool, 'self', '--sign', '--in', elf, '--out', prx], check=True, stdout=subprocess.DEVNULL)
        print('%s: %s' % (prx, what))
    finally:
        if os.path.exists(elf):
            os.unlink(elf)


if __name__ == '__main__':
    main()
