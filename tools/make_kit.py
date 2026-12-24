#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Makes the Ghost VR kit (the public Ghost-VR-Kit repository) out of this tree: the headset code, the firmware tables and
the null headset as Ghost VR uses them, with kit/'s sample, Makefile, README and log format. Nothing is copied by hand, so
a firmware added here is in the next kit.

usage: tools/make_kit.py <folder> [version]     the folder's own LICENSE and .git stay"""
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RT = 'pc/ps5xr/runtime/src/'
FILES = {RT + 'psvr2.c': 'src/psvr2.c', RT + 'psvr2.h': 'src/psvr2.h', RT + 'vr_exports.h': 'src/vr_exports.h',
         RT + 'warp.h': 'src/warp.h', RT + 'xr_log.c': 'src/xr_log.c', RT + 'xr_log.h': 'src/xr_log.h',
         'core/gvr_stats.c': 'src/gvr_stats.c', 'core/gvr_stats.h': 'src/gvr_stats.h', 'core/rumble.h': 'src/rumble.h',
         'core/gaze.h': 'src/gaze.h', 'core/sense_seen.h': 'src/sense_seen.h', 'core/sense_use.h': 'src/sense_use.h',
         'core/dmem_holders.h': 'src/dmem_holders.h',   # mac/psvr2_null.h's direct memory stand-in uses its types (693)
         'core/standin.h': 'src/standin.h',             # psvr2.c's stand-in headset for console runs (CONSOLE-RUNS.md)
         'core/fw/firmware.h': 'firmware/firmware.h', 'tests/pc/psvr2_null.c': 'mac/psvr2_null.c',
         'tests/pc/psvr2_null.h': 'mac/psvr2_null.h', 'kit/src/gv_modlog.h': 'src/gv_modlog.h',
         'kit/sample/hello_vr.c': 'sample/hello_vr.c', 'kit/Makefile': 'Makefile', 'kit/LOG.md': 'LOG.md'}
KEEP = {'.git', 'LICENSE'}
NOTICE = '/* SPDX-License-Identifier: GPL-3.0-or-later\n * Copyright (C) 2026 theghostonline and the people in Ghost VR\'s CONTRIBUTORS.md */\n'


def versions(text, pattern):
    """The firmwares a table names, in order, as '5.50, 7.20, ...'."""
    found = {(int(a), int(b)) for a, b in re.findall(pattern, text)}
    return ', '.join(f'{a}.{b:02d}' for a, b in sorted(found))


def finished(text):
    """firmware.h's profiles with their AV control service sites: one without isn't used yet (6.50)."""
    return '\n'.join(p for p in re.split(r'(?=\.version\s*=)', text) if re.search(r'\{0x[0-9a-f]+,\d+,\{', p))


def headset_firmwares(text):
    """vr_exports.h's own list at its top, which also names the firmwares that share a build."""
    head = text[:text.index('*/')]
    names = versions(head, r'\b(\d{1,2})\.(\d\d)\b')
    tables = {int(n) for n in re.findall(r'klibSceHmd2Exports_(\d+)\[', text)}
    known = {int(a) * 100 + int(b) for a, b in (n.split('.') for n in names.split(', '))}
    return ', '.join(f'{n // 100}.{n % 100:02d}' for n in sorted(known | tables))


def make(out, version):
    out.mkdir(parents=True, exist_ok=True)
    for entry in out.iterdir():
        if entry.name not in KEEP:
            shutil.rmtree(entry) if entry.is_dir() else entry.unlink()
    for source, name in FILES.items():
        text = (ROOT / source).read_text()
        if name.endswith(('.c', '.h')) and 'SPDX-License-Identifier' not in text:
            text = NOTICE + text
        (out / name).parent.mkdir(parents=True, exist_ok=True)
        (out / name).write_text(text)
    readme = (ROOT / 'kit/README.md').read_text()
    for mark, value in {'{HEADSET}': headset_firmwares((ROOT / RT / 'vr_exports.h').read_text()),
                        '{PATCHES}': versions(finished((ROOT / 'core/fw/firmware.h').read_text()), r'\.name\s*=\s*"(\d+)\.(\d\d)"'),
                        '{VERSION}': version}.items():
        readme = readme.replace(mark, value)
    (out / 'README.md').write_text(readme)
    (out / '.gitignore').write_text('out/\n')


if __name__ == '__main__':
    if len(sys.argv) not in (2, 3) or sys.argv[1].startswith('-'):
        sys.exit(__doc__)
    make(Path(sys.argv[1]).expanduser(), sys.argv[2] if len(sys.argv) == 3 else '1.1.0')
    print(f'{len(FILES) + 2} files into {sys.argv[1]}')
