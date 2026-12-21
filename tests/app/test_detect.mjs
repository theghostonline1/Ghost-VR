// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// VR method detection over the sample folders beside this file, the same rules the app runs.
import {readdirSync, statSync} from 'node:fs';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';
import {chooseSteamDir, detectGame, extendedGame, helperProgram, questObbs, scanSummary} from '../../app/ghost-vr/src/data/detect.js';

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
// Folders from tester reports (files.txt and install.json, 11-04 and 11-05), as trees in memory: the
// program each one started, and the one it should have.
const tree = spec => {
  const root = {dirs: {}, files: {}};
  for (const [path, size] of Object.entries(spec)) {
    const parts = path.split('/');
    let node = root;
    for (const part of parts.slice(0, -1)) node = node.dirs[part] ??= {dirs: {}, files: {}};
    if (parts.at(-1)) node.files[parts.at(-1)] = size;
  }
  return path => {
    let node = root;
    for (const part of path.split('/').filter(Boolean)) node = node?.dirs[part];
    if (!node) return [];
    return [...Object.keys(node.dirs).map(name => ({name, isDirectory: true, size: 0})),
      ...Object.entries(node.files).map(([name, size]) => ({name, isDirectory: false, size}))];
  };
};
const unity = (dir, game, dll, extra = {}) => ({
  [`${dir}${game}.exe`]: 650752, [`${dir}UnityCrashHandler64.exe`]: 1461640,
  [`${dir}${game}_Data/Plugins/x86_64/${dll}`]: 600000, [`${dir}${game}_Data/globalgamemanagers`]: 1000, ...extra});
const REPORTS = [
  // 74: a modded Beat Saber, IPA's 75 MB ffmpeg.exe was the biggest program
  ['report 74 Beat Saber', 'openxr', 'Beat Saber', unity('', 'Beat Saber', 'openxr_loader.dll',
    {'IPA.exe': 53248, 'IPA/Pending/Libs/ffmpeg.exe': 75211264}), 'Beat Saber.exe'],
  // 63: SUPERHOT VR's OpenVR check tool beside its own openvr_api.dll, and a 136 MB SHVR.exe
  ['report 63 SUPERHOT VR', 'openvr', 'SUPERHOT VR', unity('', 'SUPERHOTVR', 'openvr_api.dll',
    {'hmd_detection/OpenVRHook.exe': 231424, 'hmd_detection/openvr_api.dll': 619472, 'SHVR.exe': 136812888}),
    'SUPERHOTVR.exe'],
  ['report 63, no DLL in _Data', 'openvr', 'SUPERHOT VR', {'SUPERHOTVR.exe': 650752, 'SUPERHOTVR_Data/x': 1,
    'hmd_detection/OpenVRHook.exe': 231424, 'hmd_detection/openvr_api.dll': 619472, 'SHVR.exe': 136812888},
    'SUPERHOTVR.exe'],
  // 44: a folder of three releases, each with _Redist installers; oalinst.exe was started
  ['report 44 Voxel Playground', 'openxr', 'Voxel Playground', {
    'Voxel.Playground/HOW TO RUN GAME!!.txt': 299, 'Voxel.Playground/_Redist/oalinst.exe': 809496,
    'Voxel.Playground/_Redist/vcredist_x64.exe': 5718872, 'Voxel.Playground/_Redist/dotNetFx40_Full_setup.exe': 889416,
    ...unity('Voxel.Playground/VoxelPlayground/', 'VoxelPlayground', 'openxr_loader.dll'),
    ...unity('I.Am.Cat.VR/I.Am.Cat.VR/', 'I Am Cat', 'openxr_loader.dll'),
    ...unity('Clash.of.Chefs.VR/Clash of Chefs VR/', 'Clash of Chefs VR', 'openvr_api.dll')},
    'Voxel.Playground/VoxelPlayground/VoxelPlayground.exe'],
  // 40: all of /data picked, with Wine prefixes and other games in it; a prefix's winedbg.exe was started
  ['report 40 I Am Cat', 'openxr', 'I Am Cat', {
    'prospero-win/prefixes/fake79001/drive_c/windows/syswow64/winedbg.exe': 9000000,
    'prospero-win/prefixes/fake79001/drive_c/windows/syswow64/cmd.exe': 1005070,
    ...unity('ghostvr/pc/steam-1079800/', 'Pistol Whip', 'openvr_api.dll'),
    ...unity('PC VR GAMES/I.Am.Cat.VR/I.Am.Cat.VR/', 'I Am Cat', 'openxr_loader.dll'),
    'PC VR GAMES/I.Am.Cat.VR/_Redist/oalinst.exe': 809496},
    'PC VR GAMES/I.Am.Cat.VR/I.Am.Cat.VR/I Am Cat.exe'],
  // a short folder name inside a longer game name is not that game (bin/ in Robinson)
  ['Robinson, bin/', 'openvr', 'Robinson: The Journey', {'bin/win_x64/Robinson.exe': 50000000,
    'bin/win_x64/openvr_api.dll': 600000, 'tools/bin/Other.exe': 90000000}, 'bin/win_x64/Robinson.exe'],
  // 253: AssettoCorsa.exe is the game's .NET launcher (its .exe.config beside it), named for the game; acs.exe is the game
  ['report 253 Assetto Corsa', 'openvr', 'Assetto Corsa', {'AssettoCorsa.exe': 5364224, 'AssettoCorsa.exe.config': 331,
    'acs.exe': 22890776, 'acs_x86.exe': 21895384, 'acShowroom.exe': 17253888, 'openvr_api.dll': 600000}, 'acs.exe'],
];
// Report 255 (Time Machine VR): the game one folder down, so Unreal's OpenVR DLL is 7 deep; it got UEVR
// over a native OpenVR game. And a native game whose VR DLL isn't there gets no method, never UEVR.
for (const [what, hint, spec, method, exe] of [
  ['report 255 Time Machine VR', 'openvr', {'game/Nautilus/Binaries/Win64/Nautilus-Win64-Shipping.exe': 44181504,
    'game/Engine/Binaries/ThirdParty/OpenVR/OpenVRv1_0_16/Win64/openvr_api.dll': 600000, 'steam_api64.dll': 1},
    'openvr', 'game/Nautilus/Binaries/Win64/Nautilus-Win64-Shipping.exe'],
  // 547 Vertigo 2: listed as OpenXR, ships both; Unity's OpenVR XR plugin and SteamVR's input actions make it OpenVR
  ['report 547 Vertigo 2', 'openxr', {'vertigo2.exe': 1, 'vertigo2_Data/Plugins/x86_64/openvr_api.dll': 1, 'vertigo2_Data/Plugins/x86_64/openxr_loader.dll': 1,
    'vertigo2_Data/UnitySubsystems/XRSDKOpenVR/UnitySubsystemsManifest.json': 1, 'vertigo2_Data/UnitySubsystems/UnityOpenXR/UnitySubsystemsManifest.json': 1,
    'vertigo2_Data/StreamingAssets/SteamVR/actions.json': 1}, 'openvr', 'vertigo2.exe'],
  // ...not with OpenXR's plugin alone beside SteamVR's actions
  ['openxr with SteamVR actions only', 'openxr', {'g.exe': 1, 'g_Data/Plugins/x86_64/openvr_api.dll': 1, 'g_Data/Plugins/x86_64/openxr_loader.dll': 1,
    'g_Data/UnitySubsystems/UnityOpenXR/UnitySubsystemsManifest.json': 1, 'g_Data/StreamingAssets/SteamVR/actions.json': 1}, 'openxr', 'g.exe'],
  // 546 Ziggy's Cosmic Adventures: the root ZiggyGame.exe starts Ziggy/Binaries/Win64/ZiggyGame.exe; the Shipping program
  // beside that stops at "Failed to open descriptor file"
  ['report 546 Ziggy', 'openvr', {'ZiggyGame.exe': 190464, 'Ziggy/Binaries/Win64/ZiggyGame.exe': 177889792,
    'Ziggy/Binaries/Win64/ZiggyGame-Win64-Shipping.exe': 88303104, 'Engine/Binaries/ThirdParty/OpenVR/OpenVRv1_5_17/Win64/openvr_api.dll': 1,
    'Engine/Content/x.pak': 1}, 'openvr', 'Ziggy/Binaries/Win64/ZiggyGame.exe'],
  // 482 Chorus: a 266 KB bootstrap with the Shipping name in the root starts the real one in SpacePrototype/Binaries/Win64
  ['report 482 Chorus', 'uevr', {'Chorus-Win64-Shipping.exe': 266752, 'SpacePrototype/Binaries/Win64/Chorus-Win64-Shipping.exe': 80000000,
    'Engine/Content/x.pak': 1}, 'uevr', 'SpacePrototype/Binaries/Win64/Chorus-Win64-Shipping.exe'],
  ['native OpenVR, no DLL', 'openvr', {'Game/Binaries/Win64/Game-Win64-Shipping.exe': 1, 'Engine/Content/x.pak': 1}, null, null],
  ['flat Unreal, no catalog type', null, {'Game/Binaries/Win64/Game-Win64-Shipping.exe': 1, 'Engine/Content/x.pak': 1}, 'uevr',
    'Game/Binaries/Win64/Game-Win64-Shipping.exe'],
  // 439 Assetto Corsa Rally (UEVR in the catalog): its Unreal program is acr.exe, no -Shipping; an OpenVR mod's DLL in
  // acr/ACR-AFW-v0.1.0 chose OpenComposite there and the game ran flat (loading circle in the headset)
  ['report 439 Assetto Corsa Rally', 'uevr', {'acr/Binaries/Win64/acr.exe': 198984800, 'acr/Binaries/Win64/tbb12.dll': 321024,
    'acr/ACR-AFW-v0.1.0/openvr_api.dll': 600000, 'Engine/Binaries/Win64/CrashReportClient.exe': 1, 'Engine/Content/x.pak': 1,
    'steam_api64.dll': 1}, 'uevr', 'acr/Binaries/Win64/acr.exe'],
  ['Unreal program without -Shipping, no catalog type', null, {'acr/Binaries/Win64/acr.exe': 1, 'Engine/Content/x.pak': 1}, 'uevr',
    'acr/Binaries/Win64/acr.exe'],
  // 565 POOLS: the flat build at the top starts its VR build in POOLSVR/ as a second program and quits: the VR build
  ['report 565 POOLS', 'openxr', {...unity('', 'POOLS', 'openxr_loader.dll'), ...unity('POOLSVR/', 'POOLS', 'openxr_loader.dll'),
    'POOLS.exe': 682040, 'POOLSVR/POOLS.exe': 677432}, 'openxr', 'POOLSVR/POOLS.exe'],
  ['a VR build named VR/, OpenVR', 'openvr', {...unity('', 'G', 'openvr_api.dll'), ...unity('VR/', 'G', 'openvr_api.dll')}, 'openvr', 'VR/G.exe'],
  ['two VR builds: the top one, nothing guessed', 'openxr', {...unity('', 'G', 'openxr_loader.dll'), ...unity('VR/', 'G', 'openxr_loader.dll'),
    ...unity('G_VR/', 'G', 'openxr_loader.dll')}, 'openxr', 'G.exe'],
  ['a same-named copy not marked VR', 'openxr', {...unity('', 'G', 'openxr_loader.dll'), ...unity('Backup/', 'G', 'openxr_loader.dll')}, 'openxr', 'G.exe'],
  ['vr inside a word is no mark (Chevron/)', 'openxr', {...unity('', 'G', 'openxr_loader.dll'), ...unity('Chevron/', 'G', 'openxr_loader.dll')},
    'openxr', 'G.exe'],
  // a real Shipping program still wins over another program in Binaries/Win64
  ['Shipping before a tool beside it', 'uevr', {'G/Binaries/Win64/G-Win64-Shipping.exe': 1, 'G/Binaries/Win64/Ed.exe': 1,
    'Engine/Content/x.pak': 1}, 'uevr', 'G/Binaries/Win64/G-Win64-Shipping.exe'],
  // Ace Combat 7 (Discord 12-06): the 280 MB Ace7Game.exe in the root, its paks in Game/Content/Paks, no Binaries/Win64
  // program: "it isn't an Unreal or RE Engine game"
  ['Ace Combat 7', 'uevr', {'Ace7Game.exe': 293905920, 'Game/Content/Paks/Ace7Game-WindowsNoEditor.pak': 1,
    'Game/Content/Movies/x.usm': 1, 'steam_api64.dll': 1}, 'uevr', 'Ace7Game.exe'],
  ['Ace Combat 7, no catalog type', null, {'Ace7Game.exe': 293905920, 'Game/Content/Paks/Ace7Game-WindowsNoEditor.pak': 1},
    'uevr', 'Ace7Game.exe'],
  // a Unity or other game with a .pak somewhere that isn't <Project>/Content/Paks stays what it was
  ['a .pak outside Content/Paks', null, {'g.exe': 1, 'data/x.pak': 1, 'g_Data/Plugins/x86_64/openvr_api.dll': 1}, 'openvr', 'g.exe'],
  // Source 2's game/bin/win64 isn't Unreal's Binaries/Win64 (case and no Engine folder)
  ['HL:A layout stays OpenVR', null, {'game/bin/win64/hlvr.exe': 1, 'game/bin/win64/openvr_api.dll': 1}, 'openvr',
    'game/bin/win64/hlvr.exe'],
]) {
  const found = await detectGame('', tree(spec), hint, null, null, what);
  const ok = found.method === method && found.exe === exe;
  if (!ok) failed += 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} ${what} -> ${found.method} ${found.exe}`);
}
for (const [what, hint, name, spec, exe] of REPORTS) {
  const found = await detectGame('', tree(spec), hint, null, null, name);
  const ok = found.exe === exe;
  if (!ok) failed += 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} ${what} -> ${found.method} ${found.exe}`);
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
// Where the Steam emulator goes: Unity's Plugins folder (Pistol Whip), Unreal's Steamworks folder
// (Maskmaker, report 51), none for an Unreal-looking DLL of another program.
{
  const cases = [
    ['Pistol Whip', unity('', 'Pistol Whip', 'openvr_api.dll', {'Pistol Whip_Data/Plugins/x86_64/steam_api64.dll': 300000}),
      'Pistol Whip.exe', 'Pistol Whip_Data/Plugins/x86_64'],
    ['report 51 Maskmaker', {'Maskmaker.exe': 200000, 'Maskmaker/Binaries/Win64/Maskmaker-Win64-Shipping.exe': 90000000,
      'Engine/Binaries/ThirdParty/Steamworks/Steamv147/Win64/steam_api64.dll': 260000,
      'Engine/Binaries/ThirdParty/OpenVR/OpenVRv1_5_17/Win64/openvr_api.dll': 600000},
      'Maskmaker/Binaries/Win64/Maskmaker-Win64-Shipping.exe', 'Engine/Binaries/ThirdParty/Steamworks/Steamv147/Win64'],
    ['a Unity game beside an Unreal tool', unity('', 'Game', 'openvr_api.dll', {
      'Tool/Engine/Binaries/ThirdParty/Steamworks/Steamv147/Win64/steam_api64.dll': 1}), 'Game.exe', ''],
  ];
  for (const [what, spec, exe, want] of cases) {
    const found = await detectGame('', tree(spec), 'openvr', null, null, what);
    const dir = chooseSteamDir(found.scan, exe);
    const ok = dir === want;
    if (!ok) failed += 1;
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${what} steam_dir -> '${dir}'`);
  }
}
// Quest games (APK + OBBs), as trees: the APK is the "program"; OBBs beside it go in the plan.
const QUEST = [
  ['Open Brush APK', 'quest', {'OpenBrush_Quest_2.32.0.apk': 247257025}, 'OpenBrush_Quest_2.32.0.apk', []],
  ['no catalog type', null, {'OpenBrush_Quest_2.32.0.apk': 247257025}, 'OpenBrush_Quest_2.32.0.apk', []],
  ['a Quest pull (base.apk + OBB)', 'quest', {'com.camouflaj.manta/base.apk': 90000000,
    'com.camouflaj.manta/split_config.arm64_v8a.apk': 20000000,
    'com.camouflaj.manta/main.350961.com.camouflaj.manta.obb': 4000000000,
    'com.camouflaj.manta/patch.350961.com.camouflaj.manta.obb': 100000000},
    'com.camouflaj.manta/base.apk', ['main.350961.com.camouflaj.manta.obb', 'patch.350961.com.camouflaj.manta.obb']],
  ['Windows game with a companion APK', 'openvr', {...unity('', 'Game', 'openvr_api.dll'), 'Companion.apk': 5000000},
    'Game.exe', []],
];
for (const [label, hint, spec, exe, obbs] of QUEST) {
  const found = await detectGame('', tree(spec), hint);
  const gotObbs = found.method === 'quest' ? questObbs(found.scan, found.exe).sort() : [];
  const ok = found.exe === exe && JSON.stringify(gotObbs) === JSON.stringify(obbs) &&
    (found.method === 'quest') === (hint === 'quest' || hint === null);
  if (!ok) failed += 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} ${label} -> ${found.method} ${found.exe} ${gotObbs.join(',')}`);
}
// Nothing to start VR with: app.log gets what the scan saw (Ace Combat 7 on Discord, Hogwarts Legacy said "it isn't an
// Unreal or RE Engine game" with nothing to show why). A program in a Binaries/Win64 folder with neither an Engine folder
// nor Unreal's paks isn't UEVR's.
{
  const found = await detectGame('', tree({'Game.exe': 300000, 'Tool/Binaries/Win64/Tool.exe': 98000000}), null);
  const said = scanSummary(found.scan);
  const ok = !found.method && said.includes('Engine folder no') && said.includes('Unreal paks none') &&
    said.includes('Unreal programs Tool/Binaries/Win64/Tool.exe') && said.includes('Tool/Binaries/Win64/Tool.exe 93 MB') &&
    /^\d+ folders/.test(said);
  if (!ok) failed += 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} no method: the scan summary says it (${said})`);
}
// ...but with its paks in <Project>/Content/Paks it is Unreal, Engine folder or not (Ace Combat 7, Discord 12-06)
{
  const found = await detectGame('', tree({'Game.exe': 300000, 'Ace7Game/Binaries/Win64/Ace7Game.exe': 98000000,
    'Ace7Game/Content/Paks/Ace7Game-WindowsNoEditor.pak': 1000}), null);
  const ok = found.method === 'uevr' && found.exe === 'Ace7Game/Binaries/Win64/Ace7Game.exe' &&
    scanSummary(found.scan).includes('Unreal paks Ace7Game/Content/Paks');
  if (!ok) failed += 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} Unreal paks without an Engine folder: UEVR (${found.method} ${found.exe})`);
}
// A script extender beside the game (Skyrim VR 430): its loader is never the game, and a picked one stands for the game
{
  const found = await detectGame('', tree({'SkyrimVR.exe': 40000000, 'sksevr_loader.exe': 90000000, 'sksevr_steam_loader.dll': 1, 'openvr_api.dll': 1}), null);
  const ok = found.method === 'openvr' && found.exe === 'SkyrimVR.exe' && extendedGame('sksevr_loader.exe') === 'SkyrimVR.exe'
    && extendedGame('Fallout 4 VR/F4SEVR_loader.exe') === 'Fallout 4 VR/Fallout4VR.exe' && extendedGame('Game_loader.exe') === null
    && extendedGame('SkyrimVR.exe') === null && extendedGame(null) === null;
  if (!ok) failed += 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} a script extender's loader stands for its game (${found.exe})`);
}
// Crisol 684: Unreal 5's prerequisites installer is a helper (the picker lists it last, a pick of it is dropped), the
// game's programs aren't
{
  const ok = helperProgram('Engine/Extras/Redist/en-us/UEPrereqSetup_x64.exe') && helperProgram('UE4PrereqSetup_x64.exe')
    && !helperProgram('CRToiPrototype/Binaries/Win64/CRToiPrototype-Win64-Shipping.exe') && !helperProgram('CrisolTheaterOfIdols.exe')
    && !helperProgram(null) && !helperProgram('');
  if (!ok) failed += 1;
  console.log(`${ok ? 'ok  ' : 'FAIL'} Unreal 5's UEPrereqSetup_x64.exe is a helper, the game's programs aren't`);
}
const total = CASES.length + REPORTS.length + 10 + QUEST.length;
console.log(failed ? `${failed} of ${total} failed` : `${total} cases passed`);
process.exit(failed ? 1 : 0);
