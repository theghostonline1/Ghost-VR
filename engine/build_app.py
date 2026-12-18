#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""The app for the console: PS5 React's own build of app/ghost-vr, with one object added.

PS5 React gives JavaScript no way to send a payload, which is how anything runs that a title can't do
itself, so engine/gv_bridge.cpp adds globalThis.__ghostvr. It goes in by watching PS5 React's build:
it compiles with the exact flags of a neighbouring source, and the final link takes it, plus a --wrap
that calls it right after PS5 React installs its host API. No PS5 React file changes.

The same goes for Steam: gv_steam.cpp and Playden's Steam client (engine/playden, its C++17 and its
flags) are compiled with that neighbour's flags too, once, and kept in engine/out/steam-objects. They
use PS5 React's curl and OpenSSL, since one eboot can hold one of each.

  build_app.py    -> ps5-react/dist/PPSA99480 (needs engine/build_tool.sh and engine/build_kit.sh first)
"""
import subprocess, concurrent.futures
import fcntl
import os
import sys
from pathlib import Path

ENGINE = Path(__file__).resolve().parent
APP = ENGINE.parent / 'app' / 'ghost-vr'
REACT = Path(os.environ.get('PS5_REACT', Path.home() / 'ps5-react')).resolve()
INSTALL = '_Z26ps5_react_install_host_apiP9JSContext'   # ps5_react_install_host_api(JSContext*)
PLAYDEN = ENGINE / 'playden'
OBJECTS = ENGINE / 'out' / 'steam-objects'
THREADS = 'pthread_create'   # gv_steam.cpp gives std::thread a real stack
PAD_READ = 'scePadRead'   # gv_bridge.cpp lays the Sense controllers over PS5 React's DualSense samples

sys.path.insert(0, str(REACT / 'tools'))
import build_ps5   # noqa: E402

original = build_ps5.run
bridge = {}
# No build machine paths in the eboot (assert messages carry __FILE__): sources under PS5 React, this
# tree and the home folder are named by their place in those instead.
PREFIX_MAP = [f'-ffile-prefix-map={root}=' + name for root, name in
              ((Path.home(), '~'), (ENGINE.parent.resolve(), 'ghost-vr'), (REACT, 'ps5-react'))]


def mapped(command):
    parts = [str(part) for part in command]
    # the compiler may be run through sh (PS5 React's prospero-clang18 wrapper)
    at = next((i for i, part in enumerate(parts[:2]) if 'clang' in Path(part).name), None)
    if at is not None and '-c' in parts:
        parts[at + 1:at + 1] = PREFIX_MAP
    return parts


def steam_objects(flags, env, logs):
    """Playden's sources with the neighbour's flags, rebuilt when a source or header is newer."""
    names = (PLAYDEN / 'FILES').read_text().split()
    sources = [PLAYDEN / name for name in names if name.startswith('src/') and name.endswith('.cpp')]
    sources += [PLAYDEN / 'src/platform/ps5/file_shims.c', PLAYDEN / 'third_party/lzma-sdk/LzmaDec.c',
                PLAYDEN / 'third_party/qrcodegen/qrcodegen.c', PLAYDEN / 'third_party/miniz/miniz.c',
                ENGINE / 'playden_compat/password_crypto.cpp', ENGINE / 'gv_steam.cpp',
                ENGINE / 'gv_showcase.cpp', ENGINE / 'gv_nexus.cpp']
    headers = [path for root in (PLAYDEN, ENGINE / 'playden_compat') for path in root.rglob('*.h')]
    newest_header = max(path.stat().st_mtime for path in [*headers, ENGINE / 'gv_steam.hpp', ENGINE / 'gv_showcase.hpp', ENGINE / 'gv_nexus.hpp'])
    OBJECTS.mkdir(parents=True, exist_ok=True)
    plain = [flag for flag in flags if flag not in ('-Wall', '-Wextra', '-Werror') and not flag.startswith('-std=')]
    includes = ['-w', '-ffunction-sections', '-fdata-sections', '-DPLAYDEN_PLATFORM_PS5=1', '-DZSTD_DISABLE_ASM=1', '-I', str(ENGINE), '-I', str(PLAYDEN / 'src'),
                '-I', str(ENGINE / 'playden_compat'), '-I', str(PLAYDEN / 'third_party/lzma-sdk'),
                '-I', str(PLAYDEN / 'third_party/zstd'), '-I', str(PLAYDEN / 'third_party/stb'),
                '-I', str(PLAYDEN / 'third_party/qrcodegen'), '-I', str(PLAYDEN / 'third_party/miniz')]

    def build(source):
        out = OBJECTS / f'{source.relative_to(ENGINE).as_posix().replace("/", "_")}.o'
        if not out.exists() or out.stat().st_mtime < max(source.stat().st_mtime, newest_header):
            language = ['-std=c++17'] if source.suffix == '.cpp' else ['-std=c11']
            base = [flag for flag in plain if flag not in ('-fno-exceptions', '-fno-rtti')]
            # Playden's sign-in worker guards each step with a try; this target has exceptions off by default.
            if source.suffix == '.cpp':
                base += ['-fcxx-exceptions', '-fexceptions', '-frtti'] if 'try {' in source.read_text(errors='ignore') else ['-fno-exceptions', '-fno-rtti']
            original(mapped([*base, *language, *includes, str(source), '-o', str(out)]), env=env, log=logs / f'steam-{out.stem}.log')
        return out

    with concurrent.futures.ThreadPoolExecutor(6) as pool:
        return list(pool.map(build, sources))


def run(command, env=None, log=None, cwd=None):
    parts = [str(part) for part in command]
    if parts[-3:-2] and parts[-3].endswith('native/ps5/relaunch.cpp') and not bridge:
        out = Path(parts[-1]).with_name('gv_bridge.o')
        logs = Path(parts[-1]).parent.parent
        compile_bridge = [*parts[:-3], '-I', str(ENGINE), str(ENGINE / 'gv_bridge.cpp'), '-o', str(out)]
        original(mapped(compile_bridge), env=env, log=logs / 'compile-gv-bridge.log')
        bridge['object'] = out
        bridge['steam'] = steam_objects(parts[:-3], env, logs)
    if Path(parts[0]).name == 'prospero-lld' and '-T' in parts:
        if not bridge:
            raise SystemExit('PS5 React compiled nothing to take the flags from: update engine/build_app.py')
        at = parts.index('--start-group')
        # --gc-sections as Playden links: std::filesystem's unused paths reach libc++'s locale code,
        # whose libc calls this title's runtime doesn't have.
        parts[at:at] = ['--gc-sections', f'--wrap={INSTALL}', f'--wrap={THREADS}', f'--wrap={PAD_READ}', str(bridge['object']), *map(str, bridge['steam'])]
        command = parts
    return original(mapped(command), env=env, log=log, cwd=cwd)


build_ps5.run = run


def main():
    # the TGOVR build this app ships with, so it can tell when another one is running (tools/tgovr_build.py)
    subprocess.run([sys.executable, '-I', str(ENGINE.parent / 'tools/tgovr_build.py')], check=True)
    (REACT / '.build').mkdir(exist_ok=True)
    with open(REACT / '.build/build.lock', 'w') as lock:
        print('Waiting for the build lock', flush=True)
        fcntl.flock(lock, fcntl.LOCK_EX)
        sys.argv = ['build_ps5.py', '--app-dir', str(APP)]
        build_ps5.main()
        mark_vr_app()


def mark_vr_app():
    """attribute3 0x400, the PS VR2 app flag: libScePad opens the Sense controllers (pad types 3 and 4)
    only for a process that has it (gv_bridge.cpp). Without it the app got 0x80920001 for both
    (console 11-08) and testers' Sense controllers did nothing in it; with it they open. TGOVR gives PS4
    games the same flag (ps4/agent/ps5compat.c appinfo_with_vr2), PC tiles carry it in their param.json."""
    import json
    path = REACT / 'dist' / 'PPSA99480' / 'sce_sys' / 'param.json'
    param = json.loads(path.read_text())
    param['attribute3'] = int(param.get('attribute3') or 0) | 0x400
    path.write_text(json.dumps(param, indent=2) + '\n')
    print(f'param.json: attribute3 {param["attribute3"]:#x} (the Sense controllers open in the app)', flush=True)


if __name__ == '__main__':
    main()
