#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""The shared PC VR runtime, /data/ghostvr/runtime/<name> on the console:

  win/                 Wine, Mesa and OpenAL Soft, with wineopenxr; tile shells load it from here
  pcvr/prefix          the template prefix a game's own prefix is copied from
  pcvr/prefix-update   the prefix's files that follow the runtime (wineopenxr)
  pcvr/steam           the Steam API emulator
  pcvr/ps5xr.ini
  pcvr/addons/<kit>    a game's add-on: rules, mod, files, game, game-defaults (see the title patch)

stage.py already makes all of this for a tile: this runs it once with no game and moves the parts.
"""
import json, os, shutil, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
pc = os.path.dirname(here)
RUNTIMES = {'pw020': [], 'kit012': ['--runtime', os.path.join(pc, 'dl', 'playden-kit-0.12-runtime')]}
# The current one: pc/upstream.json's kit (deps.sh fetches it to dl/<kit zip name>-runtime).
KIT = json.load(open(os.path.join(pc, 'upstream.json')))['kit']
RUNTIMES[KIT['name']] = ['--runtime', os.path.join(pc, 'dl', os.path.basename(KIT['url'])[:-4] + '-runtime')]


def main():
    name, out = sys.argv[1], sys.argv[2]
    stage = os.path.join(out, f'stage-{name}')
    subprocess.run([sys.executable, os.path.join(here, 'stage.py'), '--title-id', 'PPSA99999', '--name', 'Ghost VR runtime',
                    '--label', 'GVR', '--profile', 'runtime', '--tile-exe', 'none.exe',
                    '--eboot', os.path.join(out, 'shell', 'eboot.bin'), '--lapy', os.path.join(out, 'shell', 'lapy.elf'),
                    '--steam', os.path.join(pc, 'dl', 'gbe', 'steam'), '--out', stage, *RUNTIMES[name]], check=True)
    app = os.path.join(stage, 'app', 'PPSA99999')
    runtime = os.path.join(out, 'runtime', name)
    shutil.rmtree(runtime, ignore_errors=True)
    os.makedirs(os.path.join(runtime, 'pcvr'))
    shutil.move(os.path.join(app, 'win'), os.path.join(runtime, 'win'))
    for part in ('prefix', 'prefix-update', 'steam', 'ps5xr.ini'):
        shutil.move(os.path.join(app, 'pcvr', part), os.path.join(runtime, 'pcvr', part))
    kit = os.path.join(runtime, 'pcvr', 'addons', 're7-reloaded')
    shutil.copytree(os.path.join(pc, 'games', 're7', 'reloaded'), kit)
    shutil.copytree(os.path.join(pc, 'games', 're7', 'game'), os.path.join(kit, 'game'))
    shutil.copy(os.path.join(pc, 'nullmedia', 'out', 'MFReadWrite.dll'), os.path.join(kit, 'game'))
    os.makedirs(os.path.join(kit, 'game-defaults'))
    shutil.copy(os.path.join(pc, 'games', 're7', 're2_fw_config.txt'), os.path.join(kit, 'game-defaults'))
    shutil.rmtree(stage)
    print('runtime', runtime)


main()
