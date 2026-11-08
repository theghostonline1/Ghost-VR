#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Make the kit's ntdll.prx take an ending thread out of the in-process server's thread table.

  patch_ntdll_unregister.py NTDLL.PRX TOOL

prospero-win's in-process server keeps every Wine thread it may signal in a table of 1024
(wine/ps5/pw_wine_threads.c). Patch 0882 has ntdll take a thread out again in pthread_exit_wrapper,
but that call sits under `#ifdef WINE_INPROCESS_SERVER`, which only server.c defines (patch 0111):
in thread.c it is compiled out. In the shipped runtimes (kit012, pw020, kit020) nothing calls
unregister_inprocess_thread, so every thread a game ever starts keeps its entry; after 1024 of them
each new thread logs `cannot register thread N with the in-process server` and can't be suspended,
woken or ended by the server (I Am Cat, reports 110/150/157: refused at 116 live threads, then a
critical section timeout or a crash).

pthread_exit_wrapper's first call (get_thread_data) now goes through 12 bytes after the text segment
that call unregister_inprocess_thread first, as the source intends. Everything is found by pattern
and checked before anything is written: the unregister function by the name it looks up, the wrapper
by its end (mov %ebx,%edi; call *pthread_exit; ud2). TOOL is the boilerplate's ps5-native-tool
(see patch_ntdll_runs.py). The file is patched in place; a file already patched is left as it is.
"""
import os, struct, subprocess, sys


def find_all(d, pat, start=0, end=None):
    end = len(d) if end is None else end
    i = d.find(pat, start, end)
    while i >= 0:
        yield i
        i = d.find(pat, i + 1, end)


def patch(d):
    phoff = struct.unpack_from('<Q', d, 0x20)[0]
    phentsize, phnum = struct.unpack_from('<HH', d, 0x36)
    segs = []
    for i in range(phnum):
        o = phoff + i * phentsize
        segs.append((o,) + struct.unpack_from('<IIQQQQQQ', d, o))
    loads = [s for s in segs if s[1] == 1]
    text = next(s for s in loads if s[4] == 0 and s[2] & 1)
    ph_o, _, _, text_off, _, _, text_fsz, _, _ = text
    next_va = min(s[4] for s in loads if s[4] > 0)

    def va_of(off):
        for s in loads:
            if s[3] <= off < s[3] + s[6]:
                return s[4] + off - s[3]
        return None

    fo = lambda va: text_off + va
    t0, t1 = fo(0), fo(text_fsz)

    def rip_target(at, length):   # target of a rip-relative disp32 that ends `length` bytes after `at`
        return va_of(at) + length + struct.unpack_from('<i', d, at + length - 4)[0]

    name = d.find(b'pw_wine_thread_unregister\0')
    if name < 0:
        raise SystemExit('no pw_wine_thread_unregister lookup: not an in-process-server ntdll')
    name_va = va_of(name)
    leas = [i for i in find_all(d, b'\x48\x8d\x35', t0, t1) if rip_target(i, 7) == name_va]
    if len(leas) != 1:
        raise SystemExit('the lookup of pw_wine_thread_unregister: %d sites' % len(leas))
    store = next((i for i in find_all(d, b'\x48\x89\x05', leas[0], leas[0] + 48)), None)
    if store is None:
        raise SystemExit('no store of the looked-up unregister function')
    slot = rip_target(store, 7)
    loads_of = [i for i in find_all(d, b'\x48\x8b\x05', t0, t1)
                if rip_target(i, 7) == slot and d[i + 7:i + 10] == b'\x48\x85\xc0']
    if len(loads_of) != 1:
        raise SystemExit('unregister_inprocess_thread: %d candidates' % len(loads_of))
    unregister = va_of(loads_of[0])
    if d[loads_of[0] - 1] not in (0xc3, 0xcc, 0x90):
        raise SystemExit('unregister_inprocess_thread at 0x%x does not start a function' % unregister)

    tails = list(find_all(d, b'\x89\xdf\xff\x15', t0, t1))
    tails = [i for i in tails if d[i + 8:i + 10] == b'\x0f\x0b']
    sites = []
    for tail in tails:
        start = d.rfind(b'\x55\x48\x89\xe5', tail - 0x80, tail)
        if start < 0:
            continue
        call = d.find(b'\x89\xfb\xe8', start, start + 0x20)
        if call > 0:
            sites.append(call + 2)
    if len(sites) != 1:
        raise SystemExit('pthread_exit_wrapper: %d candidates' % len(sites))
    site = sites[0]
    site_va = va_of(site)
    target = site_va + 5 + struct.unpack_from('<i', d, site + 1)[0]

    cave = (text_fsz + 15) & ~15
    if t0 <= fo(target) < t1 and d[fo(target):fo(target) + 2] == b'\x50\xe8' and target >= text_fsz - 16:
        return 'already patched (cave at 0x%x)' % target
    if not (0 <= target < text_fsz):
        raise SystemExit('get_thread_data at 0x%x is outside the text' % target)
    c = bytearray()
    c += b'\x50'                                                    # push rax (16-byte stack for the call)
    c += b'\xe8' + struct.pack('<i', unregister - (cave + len(c) + 5))  # call unregister_inprocess_thread
    c += b'\x58'                                                    # pop rax
    c += b'\xe9' + struct.pack('<i', target - (cave + len(c) + 5))      # jmp get_thread_data
    if cave + len(c) > next_va or any(d[fo(text_fsz):fo(cave + len(c))]):
        raise SystemExit('no room after the text segment')
    d[fo(cave):fo(cave) + len(c)] = c
    d[site + 1:site + 5] = struct.pack('<i', cave - (site_va + 5))
    struct.pack_into('<QQ', d, ph_o + 0x20, cave + len(c), cave + len(c))   # p_filesz, p_memsz
    return ('pthread_exit_wrapper call at 0x%x -> 0x%x: unregister_inprocess_thread 0x%x, then 0x%x'
            % (site_va, cave, unregister, target))


def main():
    prx, tool = sys.argv[1], sys.argv[2]
    elf = prx + '.elf'
    subprocess.run([tool, 'self', '--extract', '--file', prx, '--out', elf], check=True, stdout=subprocess.DEVNULL)
    try:
        d = bytearray(open(elf, 'rb').read())
        what = patch(d)
        if what.startswith('already'):
            print('%s: %s' % (prx, what))
            return
        open(elf, 'wb').write(d)
        subprocess.run([tool, 'self', '--sign', '--in', elf, '--out', prx], check=True, stdout=subprocess.DEVNULL)
        print('%s: %s' % (prx, what))
    finally:
        if os.path.exists(elf):
            os.unlink(elf)


if __name__ == '__main__':
    main()
