// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// VR method detection over the sample folders beside this file, the same rules the app runs.
import {readdirSync, statSync} from 'node:fs';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';
import {chooseSteamDir, detectGame} from '../../app/ghost-vr/src/data/detect.js';

const samples = join(dirname(fileURLToPath(import.meta.url)), 'samples');
const list = path => readdirSync(path).map(name => {
  const info = statSync(join(path, name));
  return {name, isDirectory: info.isDirectory(), size: info.size};
});

// [folder, the catalog's type, method, program, folder of steam_api64.dll]
const CASES = [
  ['openvr-native', 'openvr', 'openvr', 'game/bin/win64/hlvr.exe'],
  ['openvr-native', null, 'openvr', 'game/bin/win64/hlvr.exe'],
  ['unity-openvr', 'openvr', 'openvr', 'Game.exe', 'Game_Data/Plugins/x86_64'],
  ['openxr-native', 'openxr', 'openxr', 'Game.exe'],
  ['openxr-native', null, 'openxr', 'Game.exe'],
  ['ue4-flat', 'uevr', 'uevr', 'MyGame/Binaries/Win64/MyGame-Win64-Shipping.exe'],
  ['ue4-flat', null, 'uevr', 'MyGame/Binaries/Win64/MyGame-Win64-Shipping.exe'],
  ['ue4-vr', 'openvr', 'openvr', 'VrGame/Binaries/Win64/VrGame-Win64-Shipping.exe'],
  // Listed as OpenVR, ships OpenXR in Unreal's plugin folder (Roboquest VR): native, not UEVR.
  ['ue4-openxr', 'openvr', 'openxr', 'RoboGame/Binaries/Win64/RoboGame-Win64-Shipping.exe'],
  ['ue4-openxr', null, 'uevr', 'RoboGame/Binaries/Win64/RoboGame-Win64-Shipping.exe'],
  ['re-engine', 'refw', 'refw', 're7.exe'],
  ['re-engine', null, 'refw', 're7.exe'],
  ['re-engine-modded', 'refw', 'refw', 're7.exe'],
  ['re-engine-modded', null, 'refw', 're7.exe'],
  ['real-vr', 'realvr', 'realvr', 'Flat.exe'],
  ['real-vr', null, 'realvr', 'Flat.exe'],
  ['nested', 'openvr', 'openvr', 'My Game v1.2/bin/Game.exe'],
  ['no-vr', 'openvr', null, null],
];

let failed = 0;
for (const [folder, hint, method, exe, steamDir = ''] of CASES) {
  const found = await detectGame(join(samples, folder), list, hint);
  const ok = found.method === method && found.exe === exe && found.steamDir === steamDir;
  if (!ok) failed += 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} ${folder} (${hint}) -> ${found.method} ${found.exe}`);
}
// Easy Anti-Cheat by its folder or its launcher, wherever the program is; none in a game without it.
for (const [folder, eac] of [['eac-folder', true], ['eac-launcher', true], ['openvr-native', false]]) {
  const found = await detectGame(join(samples, folder), list, 'openvr');
  const ok = found.scan.eac === eac;
  if (!ok) failed += 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} ${folder} eac -> ${found.scan.eac}`);
}
// Steam's program for a download (.ghostvr-launch.json) replaces the guess; the Steam DLL of another
// program in the same download (The Lab ships three) isn't this one's.
{
  const found = await detectGame(join(samples, 'steam-multi'), list, 'openvr');
  const dir = chooseSteamDir(found.scan, 'Hub/win64/Hub.exe');
  const ok = dir === '';
  if (!ok) failed += 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} steam-multi Steam's program -> steam_dir '${dir}'`);
}
console.log(failed ? `${failed} of ${CASES.length + 1} failed` : `${CASES.length + 1} cases passed`);
process.exit(failed ? 1 : 0);
