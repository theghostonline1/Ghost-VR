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

The helpers the app sends (lapy, the PKG installer, the RAR unpacker, the relauncher and the browser capture) are
built with the SDK every Ghost VR helper has (engine/helper_sdk.json): PS5 React's own stops at 13.60, and on a newer
firmware its helpers quit before main() ("native networking requires successful console filesystem elevation"). The
eboot keeps PS5 React's SDK.

  build_app.py    -> <PS5 React>/dist/PPSA99480 (engine/ps5_react.py says which PS5 React; needs engine/build_tool.sh and engine/build_kit.sh first)
"""
import subprocess, concurrent.futures
import fcntl
import os
import sys
from pathlib import Path

ENGINE = Path(__file__).resolve().parent
APP = ENGINE.parent / 'app' / 'ghost-vr'
sys.path.insert(0, str(ENGINE))
import ps5_react   # noqa: E402
REACT = ps5_react.folder()
INSTALL = '_Z26ps5_react_install_host_apiP9JSContext'   # ps5_react_install_host_api(JSContext*)
PLAYDEN = ENGINE / 'playden'
OBJECTS = ENGINE / 'out' / 'steam-objects'
THREADS = 'pthread_create'   # gv_steam.cpp gives std::thread a real stack
PAD_READ = 'scePadRead'   # gv_bridge.cpp lays the Sense controllers over PS5 React's DualSense samples

sys.path.insert(0, str(REACT / 'tools'))
sys.path.insert(0, str(ENGINE.parent / 'tools'))
import build_ps5   # noqa: E402
import helper_fw   # noqa: E402
import helper_sdk   # noqa: E402

# The app's helpers, by the file each is built as.
HELPERS = ('pkg-installer.elf', 'relauncher.elf', 'browser-capture.elf')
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


def loft_objects(flags, env, logs):
    """Launcher display only. Do not link the guest runtime or a camera."""
    ps5xr = ENGINE.parent / 'pc/ps5xr'
    runtime = ps5xr / 'runtime/src'
    agc = ENGINE / 'psvr2/agc'
    sources = [ENGINE / 'psvr2/mode.c', ENGINE / 'psvr2/fonts.c', ENGINE / 'psvr2/room.c',
               ENGINE / 'psvr2/session.c', ENGINE / 'psvr2/app_vr.c',
               agc / 'loft_gpu.c', agc / 'eng_agc_shader_header.c', agc / 'eng_agc_writer.c']
    plain = [f for f in flags if f not in ('-fno-exceptions', '-fno-rtti', '-Werror') and not f.startswith('-std=')]
    presenter = logs / 'obj' / 'gv-presenter.o'
    original(mapped([*flags, str(ENGINE / 'psvr2/presenter.cpp'), '-o', str(presenter)]),
             env=env, log=logs / 'compile-gv-presenter.log')
    result = [presenter]
    for source in sources:
        target = logs / 'obj' / f'loft-{source.stem}.o'
        original(mapped([*plain, '-std=gnu11', '-O3', '-ffunction-sections',
                         '-fdata-sections', '-Wno-unreachable-code-generic-assoc',
                         '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-missing-field-initializers',
                         '-I', str(ENGINE.parent / 'core'), '-I', str(PLAYDEN / 'third_party/stb'),
                         '-I', str(agc), '-I', str(runtime), str(source), '-o', str(target)]),
                 env=env, log=logs / f'compile-loft-{source.stem}.log')
        result.append(target)
    return result


def ghost_heap(parts):
    """Keep the pinned platform's allocator, counters, locking and flexible fallback.

    The platform exposes a reserve knob but no hook for a direct backing
    store. Adapt only its initial mapping choice in the app's build folder, and
    only for a start with the loft (psvr2/mode.h): the TV keeps the platform's
    heap. Refuse to silently ship without the choice if that code changes.
    """
    index = parts.index('-c') + 1
    src = Path(parts[index]).read_text()
    loop = '    for (size_t i = 0; i < sizeof hui_heap_sizes / sizeof *hui_heap_sizes; ++i)'
    if src.count(loop) != 1:
        raise SystemExit('PS5 React heap initialization changed. Review the Ghost VR mapping hook.')
    target = Path(parts[parts.index('-o') + 1]).with_name('gv_app_heap.c')
    guard = """    const int gv_loft = gv_loft_wanted() && gv_direct_heap(&hui_heap_base, &hui_heap_size, &hui_heap_mspace);
    if (!gv_loft) gv_loft_refuse();
    if (!gv_loft)
"""
    target.write_text('#include "gv_direct_heap.h"\n#include "psvr2/mode.h"\n' + src.replace(loop, guard + loop))
    return [*parts[:index], str(target), *parts[index + 1:], '-I', str(ENGINE)]


def helper_command(parts, env):
    """A helper's build command with the helper SDK in place of PS5 React's; None for any other command."""
    sdk = str(helper_sdk.folder())
    if any(part.endswith('build_filesystem_helper.py') for part in parts) and '--sdk' in parts:
        at = parts.index('--sdk') + 1
        return [*parts[:at], sdk, *parts[at + 1:]], {**(env or os.environ), 'PS5_PAYLOAD_SDK': sdk}
    if Path(parts[0]).name == 'prospero-clang' and '-o' in parts and Path(parts[parts.index('-o') + 1]).name in HELPERS:
        return [f'{sdk}/bin/prospero-clang', *parts[1:]], {**(env or os.environ), 'PS5_PAYLOAD_SDK': sdk}
    return None


def loft_tv(parts):
    """Replace only the TV present step and the render size in a build-local copy of the pinned host."""
    index = parts.index('-c') + 1
    src = Path(parts[index]).read_text()
    edits = {
        'constexpr int width = PS5_REACT_WIDTH, height = PS5_REACT_HEIGHT;': """// The loft's panel is wider than a TV: a start for it draws half as big again (engine/psvr2/mode.h).
const bool loft_start = gv_loft_started();
const int width = loft_start ? GV_LOFT_WIDTH : PS5_REACT_WIDTH, height = loft_start ? GV_LOFT_HEIGHT : PS5_REACT_HEIGHT;""",
        '  GlPresenter presenter;': '  GlPresenter presenter;\n  bool was_mirroring = false;',
        '      ok = gpu ? canvas.flush() && presenter.draw_texture': """
      const bool mirroring = gv_home_immersive();
      if (mirroring) {
        // HMD2 owns TV presentation. Continue React commits and input at 60 Hz.
        was_mirroring = true;
      } else if (was_mirroring && !gpu) {
        was_mirroring = false;
        ok = presenter.draw(er_software_framebuffer(), display.width(), display.height());
      } else ok = gpu ? canvas.flush() && presenter.draw_texture""",
        '      ok = ok && display.swap();': """      if (!mirroring) ok = ok && display.swap();
      else {
        const auto remaining = 16667 - static_cast<std::int64_t>(hui::sys::monotonic_us() - now);
        if (remaining > 0) usleep(static_cast<unsigned>(remaining));
      }""",
        '  ps5_react_stop_images();': '  gv_home_shutdown();\n  ps5_react_stop_images();',
    }
    for old, new in edits.items():
        if src.count(old) != 1:
            raise SystemExit(f'PS5 React TV hook changed: {old}')
        src = src.replace(old, new)
    target = Path(parts[parts.index('-o') + 1]).with_name('gv_native_host.cpp')
    target.write_text('#include "psvr2/loft.h"\n#include "psvr2/mode.h"\n#include <cstdint>\n#include <unistd.h>\n' + src)
    return [*parts[:index], str(target), *parts[index + 1:], '-I', str(ENGINE)]


def run(command, env=None, log=None, cwd=None):
    parts = [str(part) for part in command]
    if '-c' in parts and parts[parts.index('-c') + 1].endswith('/native/ps5/native_host.cpp'):
        return original(mapped(loft_tv(parts)), env=env, log=log, cwd=cwd)
    if '-c' in parts and parts[parts.index('-c') + 1].endswith('/runtime/app_heap.c'):
        return original(mapped(ghost_heap(parts)), env=env, log=log, cwd=cwd)
    helper = helper_command(parts, env)
    if helper:
        return original(mapped(helper[0]), env=helper[1], log=log, cwd=cwd)
    if parts[-3:-2] and parts[-3].endswith('native/ps5/relaunch.cpp') and not bridge:
        out = Path(parts[-1]).with_name('gv_bridge.o')
        logs = Path(parts[-1]).parent.parent
        compile_bridge = [*parts[:-3], '-I', str(ENGINE), str(ENGINE / 'gv_bridge.cpp'), '-o', str(out)]
        original(mapped(compile_bridge), env=env, log=logs / 'compile-gv-bridge.log')
        bridge['object'] = out
        bridge['loft'] = loft_objects(parts[:-3], env, logs)
        bridge['steam'] = steam_objects(parts[:-3], env, logs)
    if Path(parts[0]).name == 'prospero-lld' and '-T' in parts:
        if not bridge:
            raise SystemExit('PS5 React compiled nothing to take the flags from: update engine/build_app.py')
        at = parts.index('--start-group')
        # --gc-sections as Playden links: std::filesystem's unused paths reach libc++'s locale code,
        # whose libc calls this title's runtime doesn't have.
        parts[at:at] = ['--gc-sections', '--wrap=main', '--wrap=er_get_layers', '--wrap=er_runtime_shutdown',
                        '--wrap=er_register_assets', '--wrap=er_font_register',
                        *map(str, bridge['loft']), f'--wrap={INSTALL}', f'--wrap={THREADS}', f'--wrap={PAD_READ}', str(bridge['object']), *map(str, bridge['steam'])]
        command = parts
    return original(mapped(command), env=env, log=log, cwd=cwd)


build_ps5.run = run
rar_worker = build_ps5.build_rar_worker


def build_rar_worker(output, compiler, flags, libraries, env):
    sdk = helper_sdk.folder()
    return rar_worker(output, [sdk / 'bin/prospero-clang++'], flags, libraries, {**env, 'PS5_PAYLOAD_SDK': str(sdk)})


build_ps5.build_rar_worker = build_rar_worker


def loft_fonts():
    """The interface's letters at the loft's sizes, beside the room: made here, since the app reads them as a file
    (psvr2/fonts.h) and only on a start for the loft."""
    script = ENGINE.parent / 'tools/loft/pack_fonts.mjs'
    out = APP / 'data/loft/fonts.bin'
    made_from = [script, APP / 'assets.config.js', APP / 'src/ui/sizes.js', *(APP / 'assets').glob('*.ttf')]
    if not (APP / 'data/loft/twilight.bin').is_file():
        raise SystemExit('Missing the room, app/ghost-vr/data/loft/twilight.bin (engine/psvr2/README.md says how it is made)')
    if not out.is_file() or out.stat().st_mtime < max(path.stat().st_mtime for path in made_from):
        subprocess.run(['node', str(script), str(build_ps5.DEPS / 'embeddedReact'), str(out)], check=True)


def main():
    ps5_react.check(REACT)
    loft_fonts()
    # Share the title SDK only when its verified pin is identical to the helpers'.
    if build_ps5.LOCK['sdk']['sha256'] == helper_sdk.PIN['sha256']:
        os.environ.setdefault('GV_HELPER_SDK', str(build_ps5.DEPS / 'sdk/ps5-payload-sdk'))
    # the TGOVR build this app ships with, so it can tell when another one is running (tools/tgovr_build.py)
    generator = ENGINE.parent / 'tools/tgovr_build.py'
    if generator.exists():
        subprocess.run([sys.executable, '-I', str(generator)], check=True)
    elif not (APP / 'src/data/tgovr_build.json').is_file():
        raise SystemExit('Missing TGOVR build metadata')
    (REACT / '.build').mkdir(exist_ok=True)
    with open(REACT / '.build/build.lock', 'w') as lock:
        print('Waiting for the build lock', flush=True)
        fcntl.flock(lock, fcntl.LOCK_EX)
        sys.argv = ['build_ps5.py', '--app-dir', str(APP)]
        build_ps5.main()
        mark_vr_app()
        late = [f"{name}: {', '.join(firmware)}" for name, firmware in helper_fw.check([REACT / 'dist/PPSA99480']) if firmware]
        if late:
            raise SystemExit("build_app: helpers that don't start on every firmware:\n  " + '\n  '.join(late))
        print('every helper in the app knows every firmware in engine/helper_sdk.json', flush=True)


def mark_vr_app():
    """What the console has to know about the app before it runs.

    attribute3 0x400 is the PS VR2 app flag: libScePad opens the Sense controllers (pad types 3 and 4) only for a
    process that has it (gv_bridge.cpp). Without it the app got 0x80920001 for both (console 11-08) and testers' Sense
    controllers did nothing in it; with it they open. TGOVR gives PS4 games the same flag (ps4/agent/ps5compat.c
    appinfo_with_vr2), PC tiles carry it in their param.json.

    attribute 0x62000000 is for Twilight Loft: with 0 there, Hmd2 reported the headset as not worn (pc/vrtitle/stage.py).
    The VR-only bit (attribute3 0x800) and the one for hand tracking (0x4000000), which the tiles carry too, stay out:
    this app is for the TV first. Gran Turismo 7, for both, has 0x20000000 and 0xc44444."""
    import hashlib
    import json
    import zipfile
    path = REACT / 'dist' / 'PPSA99480' / 'sce_sys' / 'param.json'
    param = json.loads(path.read_text())
    param['attribute'] = int(param.get('attribute') or 0) | 0x62000000
    param['attribute3'] = int(param.get('attribute3') or 0) | 0x80440
    path.write_text(json.dumps(param, indent=2) + '\n')
    # PS5 React writes its archive and receipt before this title-specific
    # step. Keep all three deliverables in sync, then verify the final one.
    dist = REACT / 'dist'
    receipt_file = dist / 'PPSA99480.receipt.json'
    receipt = json.loads(receipt_file.read_text())
    receipt['files']['sce_sys/param.json'] = hashlib.sha256(path.read_bytes()).hexdigest()
    receipt_file.write_text(json.dumps(receipt, indent=2) + '\n')
    with zipfile.ZipFile(dist / 'PPSA99480.zip', 'w', zipfile.ZIP_DEFLATED) as package:
        for name in sorted(receipt['files']):
            package.write(dist / 'PPSA99480' / name, 'PPSA99480/' + name)
    original([sys.executable, REACT / 'tools/verify.py', 'PPSA99480'])
    print(f'param.json: attribute {param["attribute"]:#x}, attribute3 {param["attribute3"]:#x}', flush=True)


if __name__ == '__main__':
    main()
