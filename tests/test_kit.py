#!/usr/bin/env python3
"""The kit for mod makers (tools/make_kit.py): it builds on its own, the sample draws what the made-up headset sees, its log
is LOG.md's, and nothing of this computer or of the private parts is in it. With the payload SDK, the PS5 half compiles."""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
checks = 0


def check(what, good):
    global checks
    if not good:
        sys.exit(f'kit: FAIL {what}')
    checks += 1


def pixels(path):
    magic, size, _, data = path.read_bytes().split(b'\n', 3)
    width, height = map(int, size.split())
    check('the picture', magic == b'P6' and len(data) == width * height * 3)
    return width, height, lambda x, y: tuple(data[3 * (y * width + x):3 * (y * width + x) + 3])


with tempfile.TemporaryDirectory() as folder:
    kit = Path(folder) / 'kit'
    kit.mkdir()
    (kit / 'LICENSE').write_text('kept')
    (kit / 'old.c').write_text('gone')
    subprocess.run([sys.executable, ROOT / 'tools/make_kit.py', kit, '9.8.7'], check=True, capture_output=True)
    check('LICENSE stays, an old file goes', (kit / 'LICENSE').read_text() == 'kept' and not (kit / 'old.c').exists())
    readme = (kit / 'README.md').read_text()
    check('the README is filled in', not re.search(r'\{[A-Z]+\}', readme) and 'version 9.8.7' in readme)
    check('its firmwares', all(readme.count(v) >= 2 for v in ('5.50', '7.20', '10.40', '13.60')) and '9.20' in readme)
    for path in kit.rglob('*'):
        if path.is_file() and path.name != 'LICENSE':
            text = path.read_text()
            check(f'{path.name}: nothing personal', not re.search(r'/Users/|/home/|@gmail', text))
            if path.suffix in ('.c', '.h'):
                check(f'{path.name}: a licence', 'SPDX-License-Identifier: GPL-3.0-or-later' in text)
            for name in re.findall(r'^#include "(.+)"', text, re.M):
                check(f'{path.name}: {name} is there', any((kit / d / name).exists() for d in ('src', 'mac')) or path.name == 'psvr2.c')
    run = subprocess.run(['make', '-C', str(kit), 'run', 'CFLAGS=-O1 -g -Wall -Werror -fsanitize=address,undefined'],
                         capture_output=True, text=True)
    check('make run\n' + run.stdout + run.stderr, run.returncode == 0)
    log = (kit / 'out/hello_vr.txt').read_text().splitlines()
    check('the log\'s head', log[:4] == ['gvmod-log 1', 'mod hello-vr 1.0', 'game - -', 'firmware -'])
    check('the log\'s lines', all(re.match(r'\[ *\d+\.\d{3}\] (info|error|ready|closed): .+', line) for line in log[4:]))
    check('ready and closed, once', [sum(f'] {w}' in line for line in log) for w in ('ready', 'closed', 'error')] == [1, 1, 0])
    check('every frame shown', log[-1].endswith('closed: 90 frames shown'))
    # what the made-up headset sees: the horizon straight ahead, and each ball where that eye's own tangents put it
    width, height, at = pixels(kit / 'out/hello_vr.ppm')
    eye, (far, near, up, down) = width // 2, (1.8418, 0.9472, 1.3290, 1.3290)
    horizon = round(up / (up + down) * height)
    for e in (0, 1):
        left, right = (near, far) if e else (far, near)
        check('sky over floor', at(e * eye + 30, horizon - 20)[2] > 70 and at(e * eye + 30, horizon + 4)[2] < 60)
        for hand, strongest in ((-0.2, 2), (0.2, 0)):
            x = e * eye + round(((hand - (0.0315 if e else -0.0315)) / 0.5 + left) / (left + right) * eye)
            y = round((up + 0.2 / 0.5) / (up + down) * height)
            got = at(x, y)
            check(f'eye {e}: the ball at {x},{y} is {got}', got[strongest] == max(got) and got[strongest] > 100)
    sdk = Path(os.environ.get('PS5_PAYLOAD_SDK', Path.home() / 'ps5sdk/opt/ps5-payload-sdk'))
    if (sdk / 'bin/prospero-clang').exists():
        env = {**os.environ, 'PS5_PAYLOAD_SDK': str(sdk)}
        env.setdefault('LLVM_CONFIG', '/opt/homebrew/opt/llvm@18/bin/llvm-config')
        build = subprocess.run(['make', '-C', str(kit), 'ps5'], env=env, capture_output=True, text=True)
        check('make ps5\n' + build.stderr, build.returncode == 0 and 'warning' not in build.stderr)
print(f'kit: {checks} checks passed')
