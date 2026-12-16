#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""M7 host check: every firmware table Ghost VR ships against the decrypted libraries we have.

- PS4 track (core/fw/firmware.h): a library whose SHA-256 a profile names must have the profile's
  size; that firmware's Hmd2 must hold the SDK-version stub bytes at hmd_sdk_plt and its shader VA
  must be in a loaded segment; a SceSysAvControl.elf must hold each AV site's original bytes.
- PC track (pc/ps5xr/runtime/src/vr_exports.h): each Hmd2/VrTracker2 dump is run through the
  generator (pc/ps5xr/tools/gen_export_table.py); the shipped table with the same anchor must give
  the same offsets.
- gv-tool's NIDs (engine/gv_tool.c) are the hashes of their names.

Dumps stay outside the repo (decrypted firmware never ships): GVR_FW_DUMPS lists folders, colon
separated; a firmware with no dump here is reported, not failed."""
import base64, hashlib, os, re, struct, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
bad = 0


def check(ok, text):
    global bad
    bad += not ok
    print(('  ok   ' if ok else '  FAIL ') + text)


def profiles():
    src = (ROOT / 'core/fw/firmware.h').read_text()
    out = []
    for m in re.finditer(r'\.version = 0x([0-9a-f]+), \.name = "([0-9.]+)"(.*?)(?=\.version = |\Z)', src, re.S):
        body = m.group(3)
        p = {'name': m.group(2), 'libs': re.findall(r'\{"(libSce\w+)",(\d+),"([0-9a-f]{64})"\}', body)}
        p['sdk_plt'] = int(re.search(r'\.hmd_sdk_plt = (0x[0-9a-f]+)', body).group(1), 16)
        p['shader_va'] = int(re.search(r'\.hmd_shader_va = (0x[0-9a-f]+)', body).group(1), 16)
        p['sdk_orig'] = bytes(int(x, 0) for x in re.search(r'\.hmd_sdk_orig = \{([^}]*)\}', body).group(1).split(','))
        hw = re.search(r'\.hand_work = (0x[0-9a-f]+)', body)
        p['hand_work'] = int(hw.group(1), 16) if hw else 0
        p['av'] = [(int(va, 16), int(n), bytes(int(x, 0) for x in orig.split(',')))
                   for va, n, orig in re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]*)\},\{[^}]*\}\}', body)]
        out.append(p)
    return out


def va_to_off(elf, va):
    phoff, = struct.unpack_from('<Q', elf, 0x20)
    phnum, = struct.unpack_from('<H', elf, 0x38)
    for i in range(phnum):
        typ, = struct.unpack_from('<I', elf, phoff + i * 56)
        off, vaddr = struct.unpack_from('<QQ', elf, phoff + i * 56 + 8)
        fsz, = struct.unpack_from('<Q', elf, phoff + i * 56 + 32)
        if typ == 1 and vaddr <= va < vaddr + fsz:
            return off + va - vaddr
    return -1


def vrhand_work_checked(elf):
    """The work memory a libSceVrHand build's sceVrHandInitialize checks InitializeParam +0x28 against
    (cmp dword [reg+0x28], imm32: 81 /7 disp8), found through its symbol table; 0 if not found."""
    phoff, = struct.unpack_from('<Q', elf, 0x20)
    phnum, = struct.unpack_from('<H', elf, 0x38)
    phs = [struct.unpack_from('<IIQQQQQQ', elf, phoff + i * 56) for i in range(phnum)]

    def at(x):  # a dynamic-table value: a VA inside a loaded segment, else a file offset
        for t, _, off, va, _, fsz, _, _ in phs:
            if t == 1 and va <= x < va + fsz:
                return off + x - va
        return x
    dyn = {}
    for t, _, off, _, _, fsz, _, _ in phs:
        if t == 2:
            for i in range(0, fsz, 16):
                tag, val = struct.unpack_from('<qQ', elf, off + i)
                if tag == 0:
                    break
                dyn.setdefault(tag, val)
    suffix = bytes.fromhex('518D64A635DED8C1E6B039B1C3E55230')
    want = base64.b64encode(hashlib.sha1(b'sceVrHandInitialize' + suffix).digest()[:8][::-1]).decode()[:11].replace('/', '-')
    strs, syms = at(dyn[5]), at(dyn[6])
    for i in range(1, 20000):
        name, _, _, shndx, value, _ = struct.unpack_from('<IBBHQQ', elf, syms + i * 24)
        if name >= dyn.get(10, 1 << 20):
            break
        if shndx and value and elf[strs + name:strs + name + 11].decode('latin1') == want:
            code = elf[va_to_off(elf, value):va_to_off(elf, value) + 0x200]
            for k in range(len(code) - 7):
                if code[k] == 0x81 and 0x78 <= code[k + 1] <= 0x7f and code[k + 2] == 0x28:
                    return struct.unpack_from('<I', code, k + 3)[0]
    return 0


def dumps():
    roots = [Path(p).expanduser() for p in os.environ.get('GVR_FW_DUMPS', '').split(':') if p]
    seen = {}
    for root in roots:
        if not root.exists():
            continue
        for f in root.rglob('*'):
            if f.is_file() and re.search(r'(libSce\w+\.sprx|SceSysAvControl\.elf)$', f.name) and f.stat().st_size < 64 << 20:
                d = f.read_bytes()
                if d[:4] == b'\x7fELF':
                    seen.setdefault(hashlib.sha256(d).hexdigest(), (f, d))
    return seen


def main():
    files = dumps()
    print(f'{len(files)} decrypted libraries found')
    print('PS4 track: core/fw/firmware.h')
    covered = []
    for p in profiles():
        hits = [(lib, files[sha]) for lib, size, sha in p['libs'] if sha in files]
        if not hits:
            print(f'  --   {p["name"]}: no dump here')
            continue
        covered.append(p['name'])
        if not p['av']:
            print(f'  --   {p["name"]}: no AV sites yet, TGOVR saves the files and stops')
        for lib, (f, d) in hits:
            size = next(int(s) for l, s, _ in p['libs'] if l == lib)
            check(len(d) == size, f'{p["name"]} {lib} size {len(d)}')
            if lib == 'libSceVrHand':
                need, give = vrhand_work_checked(d), p['hand_work'] or 0x3c00000
                check(need and give >= need, f'{p["name"]} hand tracking work {give >> 20} MB for the '
                      f'{need >> 20} MB its libSceVrHand checks for')
            if lib == 'libSceHmd2':
                at = va_to_off(d, p['sdk_plt'])
                check(at >= 0 and d[at:at + 6] == p['sdk_orig'], f'{p["name"]} Hmd2 SDK stub at {p["sdk_plt"]:#x}')
                check(va_to_off(d, p['shader_va']) >= 0, f'{p["name"]} Hmd2 shader at {p["shader_va"]:#x}')
    for f, d in files.values():
        if f.name.endswith('SceSysAvControl.elf'):
            match = [p for p in profiles() if p['av'] and all(0 <= va_to_off(d, va) and d[va_to_off(d, va):va_to_off(d, va) + n] == o
                                                  for va, n, o in p['av'])]
            check(bool(match), f'{f.name}: AV sites match profile {", ".join(p["name"] for p in match) or "none"}')
    print(f'  firmware checked from dumps: {", ".join(covered)}')

    print('PC track: pc/ps5xr/runtime/src/vr_exports.h')
    shipped = (ROOT / 'pc/ps5xr/runtime/src/vr_exports.h').read_text()
    tables = {}
    for lib, fw, body in re.findall(r'static const export_sig_t k(libSce\w+)Exports_(\d+)\[\] = \{(.*?)\};', shipped, re.S):
        anchor = re.search(r'k%sAnchor_%s = \{(0x[0-9a-f]+), "(.*?)"\}' % (lib, fw), shipped)
        tables[(lib, int(anchor.group(1), 16), anchor.group(2))] = (fw, dict(re.findall(r'\{"(\w+)", (0x[0-9a-f]+)\}', body)))
    gen = ROOT / 'pc/ps5xr/tools/gen_export_table.py'
    for f, d in files.values():
        lib = re.search(r'(libSceHmd2|libSceVrTracker2)\.sprx$', f.name)
        if not lib:
            continue
        lib = lib.group(1)
        names = sorted({n for (l, _, _), (_, t) in tables.items() if l == lib for n in t})
        tmp = Path(os.environ.get('TMPDIR', '/tmp')) / f'gvr-{lib}.sprx'
        tmp.write_bytes(d)
        out = subprocess.run([sys.executable, '-I', str(gen), '--fw', 'x', str(tmp), *names], capture_output=True, text=True)
        if out.returncode:
            check(False, f'{f.name}: generator failed: {out.stderr.strip()[-200:]}')
            continue
        a = re.search(r'Anchor_x = \{(0x[0-9a-f]+), "(.*?)"\}', out.stdout)
        got = dict(re.findall(r'\{"(\w+)", (0x[0-9a-f]+)\}', out.stdout))
        key = (lib, int(a.group(1), 16), a.group(2))
        if key not in tables:
            print(f'  --   {lib} {hashlib.sha256(d).hexdigest()[:12]}: no shipped table (exports file path)')
            continue
        fw, want = tables[key]
        check(got == want, f'{lib} {hashlib.sha256(d).hexdigest()[:12]} = table {fw}')

    print('gv-tool NIDs: engine/gv_tool.c')
    src = (ROOT / 'engine/gv_tool.c').read_text()
    rows = re.findall(r'\{"libSce\w+\.sprx", "(\w+)", "([A-Za-z0-9+-]{11})"\}', src)
    suffix = bytes.fromhex('518D64A635DED8C1E6B039B1C3E55230')
    wrong = [n for n, nid in rows
             if base64.b64encode(hashlib.sha1(n.encode() + suffix).digest()[:8][::-1]).decode()[:11].replace('/', '-') != nid]
    check(rows and not wrong, f'{len(rows)} NIDs' + (f', wrong: {wrong}' if wrong else ''))
    print('FAILED' if bad else 'all firmware checks pass')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
