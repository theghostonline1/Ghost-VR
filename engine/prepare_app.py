#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare a private build tree for this checkout, without changing another app's dependencies."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

import ps5_react

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'engine/out'
REACT = OUT / 'ps5-react'
KIT = ROOT / 'app/ghost-vr/data/kit'
ZIP = 'Ghost-VR-PPSA99480.zip'
DIGEST = '18566101adb3656b8c6bc2e2637d1a3e78a70f453abb4ecb81dab91dd552839f'


def prepare_kit():
    # Keep a locally built kit intact. Never fill gaps from another version.
    if KIT.exists():
        if not (KIT/'gv-tool.elf').is_file() or not (KIT/'shell.zip').is_file():
            raise SystemExit(f'Incomplete local kit at {KIT}. Move it aside or finish the local kit build.')
        return
    with tempfile.TemporaryDirectory(dir=OUT) as work:
        subprocess.run(['gh', 'release', 'download', 'v1.5.3', '--repo', 'theghostonline1/Ghost-VR',
                        '--pattern', ZIP, '--dir', work], check=True)
        archive = Path(work)/ZIP
        with archive.open('rb') as f:
            if hashlib.file_digest(f, 'sha256').hexdigest() != DIGEST:
                raise SystemExit('Unexpected Ghost VR 1.5.3 archive')
        with zipfile.ZipFile(archive) as z:
            for entry in z.namelist():
                if entry.startswith('PPSA99480/data/kit/'):
                    z.extract(entry, work)
        (Path(work)/'PPSA99480/data/kit').rename(KIT)


def main():
    OUT.mkdir(exist_ok=True)
    if not REACT.exists():
        subprocess.run([sys.executable, ROOT/'engine/ps5_react.py', 'get', REACT], check=True)
    ps5_react.check(REACT)
    ps5_react.check_patch(REACT)
    prepare_kit()
    venv = REACT/'.venv'
    if not venv.exists():
        subprocess.run([sys.executable, '-m', 'venv', venv], check=True)
    subprocess.run([venv/'bin/python', '-m', 'pip', 'install', '-r', 'requirements.txt'], cwd=REACT, check=True)
    if not (REACT/'node_modules/react').exists():
        subprocess.run(['npm', 'ci', '--no-audit', '--no-fund'], cwd=REACT, check=True)
    # Moved upstream repos. Keep the original revisions, dependency patches
    # and archive digests. The normal builder rechecks them before use.
    sys.path.insert(0, str(REACT/'tools'))
    import common
    for name in ('platform', 'filesystemHelperClient'):
        common.LOCK[name]['url'] = common.LOCK[name]['url'].replace('blackbearreloaded/', 'JVK3R/')
        common.dependency(name)
    gl = 'ps5-opengl-sdk-1.0.0.tar.gz'
    target = common.DEPS/gl
    if not target.exists():
        with tempfile.TemporaryDirectory(dir=OUT) as work:
            download = Path(work)/gl
            subprocess.run(['curl', '-fsSL', f'https://github.com/JVK3R/ps5-opengl/releases/download/v1.0.0/{gl}',
                            '-o', download], check=True)
            common.verify(download, common.LOCK['ps5OpenGL']['sha256'])
            download.replace(target)
    common.verify(target, common.LOCK['ps5OpenGL']['sha256'])
    print(f'Build with {venv}/bin/python engine/build_app.py')


if __name__ == '__main__':
    main()
