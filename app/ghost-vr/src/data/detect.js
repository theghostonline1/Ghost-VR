// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Which VR build a game needs, read from the files in its folder. Works on a `list(path)` that
// returns {name, isDirectory, size} entries, so the same rules run on the console and in tests.
//   openvr_api.dll                       OpenVR, through our OpenComposite
//   openxr_loader.dll                    OpenXR
//   *-Win64-Shipping.exe + Engine/       Unreal, through UEVR (or any program in <Project>/Binaries/Win64)
//   re_chunk_000.pak                     RE Engine, through REFramework
//   a R.E.A.L. VR folder                 R.E.A.L. VR
//   a program R.E.A.L. VR's installer    R.E.A.L. VR, with a build in <data>/mods/realvr (realvr.js)
//   has a setup for
//   an .apk (and its .obb files)         a Quest game, through Venture (quest track): the APK beside
//                                        its OBBs, the way a Quest keeps them (Android/obb/<package>)
// A VR DLL inside Unreal's own plugin folder (Engine/Binaries/ThirdParty) is weak evidence: flat
// Unreal games ship it too, so it only counts when the catalog says the game is native VR.

import {matchRealVr} from './realvr.js';

// Unreal keeps its VR DLLs 6 folders down (Engine/Binaries/ThirdParty/OpenVR/OpenVRv1_x/Win64), one more
// in a release with the game in its own folder (Time Machine VR, report 255: game/Engine/...); at 6 the
// scan never saw the DLL and the game got UEVR.
const MAX_DEPTH = 9;
const MAX_DIRS = 4000;

// Folders that hold what Ghost VR or another tool added, not the game.
// Easy Anti-Cheat's folder (start_protected_game.exe is its launcher): the game page says it can't run.
const EAC_DIR = /^easyanticheat/i;
const SKIP_DIR = /^(\.|__MACOSX$|uevr$|uevr-profile$)/i;
// Installers a release carries beside the game (vcredist, DirectX, OpenAL's oalinst.exe), and a Wine
// prefix's own Windows folder: never the game (report 44 started _Redist/oalinst.exe, report 40 a
// prefix's winedbg.exe).
const NOT_GAME_DIR = /^(_?redist|_?commonredist|directx|__installer|installers?|drive_c|\$recycle\.bin)$/i;
const REAL_VR_DIR = /^r\.?e\.?a\.?l\.?[ _-]?vr$/i;
const REAL_VR_FILE = /^realvr(64)?\.(dll|ini)$/i;
/** A program that comes with a game but is never it (installers, crash reporters, an anti-cheat's own...): the file
 * name of a path. Unreal 5's UEPrereqSetup_x64.exe was picked by hand and started instead of the game (Crisol 684). */
export const helperProgram = path => Boolean(path) && HELPER_EXE.test(String(path).slice(String(path).lastIndexOf('/') + 1));
export const SHIPPING = /-Win(64|GDK)-Shipping\.exe$/i;
// An Unreal program not named <Project>-Win64-Shipping.exe (Assetto Corsa Rally's acr/Binaries/Win64/acr.exe,
// report 439): Unreal's own layout, <Project>/Binaries/Win64 beside the Engine folder, says it all the same.
// Without it the catalog's UEVR wasn't found and an OpenVR DLL in a mod's folder chose OpenComposite.
const UNREAL_BIN = /(^|\/)([^/]+)\/Binaries\/Win(64|GDK)$/;
const unrealProgram = (dir, name) => { const m = UNREAL_BIN.exec(dir); return Boolean(m) && m[2] !== 'Engine' && !HELPER_EXE.test(name); };
const HELPER_EXE = /^(unins|uninst|setup|install|vc_?redist|dxsetup|dxwebsetup|dotnet|ndp\d|crashpad|crashreport|crashhandler|unitycrashhandler|ue\d?prereq|uecrash|easyanticheat|eaanticheat|eac_|steamerrorreporter|steamservice|vrcompositor|reframework|uevrinjector|quicksfv|7z|oalinst|ffmpeg|ffprobe|winedbg|(skse|f4se)\w*_loader)/i;
// A script extender's loader (SKSEVR, F4SEVR) starts the game as a second program, which a tile can't: Skyrim VR 430
// had sksevr_loader.exe picked and sat idle. Our openvr_api.dll starts the extender inside the game itself
// (pc/opencomposite 0011), so the loader stands for the game beside it.
const EXTENDED = {sksevr: 'SkyrimVR.exe', f4sevr: 'Fallout4VR.exe'};
/** The game a script extender's loader starts, as a path in the same folder; null for any other program. */
export function extendedGame(exe) {
  const at = (exe || '').lastIndexOf('/') + 1;
  const game = EXTENDED[/^(\w+)_loader\.exe$/i.exec((exe || '').slice(at))?.[1]?.toLowerCase()];
  return game ? `${exe.slice(0, at)}${game}` : null;
}

const lower = name => name.toLowerCase();
const join = (dir, name) => (dir ? `${dir}/${name}` : name);
const parent = path => (path.includes('/') ? path.slice(0, path.lastIndexOf('/')) : '');

// What a download or copy that isn't finished calls its files until it is: Ziggy's Cosmic Adventures 575 and 654 had all
// 35 of its .pak files as .pak.sndr, and started to a black screen. Some name a finished file they sit beside.
const UNFINISHED = /\.(sndr|crdownload|opdownload|filepart|partial|part|!qb|!ut|bc!|aria2)$/i;
/** Those of a folder's files that aren't there under their real name yet. `.aria2` sits beside a file it's still writing. */
export function unfinishedIn(names) {
  const there = new Set(names.map(lower));
  return names.filter(name => {
    const real = name.replace(UNFINISHED, '');
    return real !== name && /\.\w{1,8}$/.test(real) && (/\.aria2$/i.test(name) || !there.has(lower(real)));
  });
}

/** The games a folder holds when it's a folder of games and not one itself, or []: IRON REBELLION 621 was added from
 * /data/pcvr with 25 other games in it, and its tile started one of those. `keyOf(path)` is the game Ghost VR knows a
 * folder as (its ghostvr.json), if it does. A folder with a program of its own is a game. */
export function gamesInside(root, list, key = null, keyOf = () => null) {
  const entries = list(root);
  const program = entry => !entry.isDirectory && /\.exe$/i.test(entry.name) && !HELPER_EXE.test(entry.name);
  if (entries.some(entry => program(entry) || (entry.isDirectory && (entry.name === 'Engine' || /_Data$/i.test(entry.name))))) return [];
  const known = [], looks = [];
  for (const entry of entries) {
    if (!entry.isDirectory || SKIP_DIR.test(entry.name) || NOT_GAME_DIR.test(entry.name)) continue;
    const is = keyOf(join(root, entry.name));
    if (is && is !== key) known.push(entry.name);
    const inside = list(join(root, entry.name));
    if (is || (inside.some(program) && inside.some(item => (item.isDirectory ? item.name === 'Engine' || /_Data$/i.test(item.name) : lower(item.name) === 'unityplayer.dll'))))
      looks.push(entry.name);
  }
  return known.length && looks.length > 1 ? looks : looks.length > 2 ? looks : [];
}
/** Of those, the one named for a game, or null. */
export function namedLike(folders, name) {
  const plain = text => lower(text).replace(/[^a-z0-9]/g, ''), want = plain(name || '');
  const like = want.length < 4 ? [] : folders.filter(folder => plain(folder).includes(want));
  return like.length === 1 ? like[0] : null;
}

/** Walks the folder breadth first; `pause` lets a long walk give the interface a turn. `realvr` is
 * the rules of a R.E.A.L. VR build on the console (realVrRules), when there is one. */
export async function scanFolder(root, list, pause = null, realvr = null) {
  const scan = {openvr: [], openxr: [], steam: [], rechunk: null, shipping: [], engine: false, paks: null, realvr: null, steamvrActions: false, unityOpenVr: false,
    realvrGame: null, exes: [], eac: false, apks: [], obbs: [], viveport: null, unfinished: [], walked: 0, cut: false, deep: false};
  const queue = [{dir: '', depth: 0}];
  let walked = 0;
  while (queue.length && walked < MAX_DIRS) {
    const {dir, depth} = queue.shift();
    walked += 1;
    if (pause && walked % 64 === 0) await pause();
    const entries = list(join(root, dir));
    // A Unity player is the program beside its <name>_Data folder (LESSONS: Unity is known by it).
    const dataDirs = new Set(entries.filter(entry => entry.isDirectory && /_Data$/i.test(entry.name))
      .map(entry => lower(entry.name.slice(0, -5))));
    const configs = new Set(entries.filter(entry => !entry.isDirectory && /\.exe\.config$/i.test(entry.name))
      .map(entry => lower(entry.name)));
    for (const name of unfinishedIn(entries.filter(entry => !entry.isDirectory).map(entry => entry.name))) scan.unfinished.push(join(dir, name));
    if (realvr && !scan.realvrGame) {
      const game = matchRealVr(realvr, entries.filter(entry => !entry.isDirectory).map(entry => entry.name));
      if (game) scan.realvrGame = {key: game.key, dir, exe: join(dir, game.exe)};
    }
    for (const entry of entries) {
      const name = entry.name;
      const path = join(dir, name);
      if (entry.isDirectory) {
        if (EAC_DIR.test(name)) scan.eac = true;
        if (REAL_VR_DIR.test(name)) { scan.realvr = scan.realvr ?? path; continue; }
        if (SKIP_DIR.test(name) || NOT_GAME_DIR.test(name)) continue;
        if (name === 'Engine') scan.engine = true;
        if (depth < MAX_DEPTH) queue.push({dir: path, depth: depth + 1});
        else scan.deep = true;
        continue;
      }
      const file = lower(name);
      if (file === 'start_protected_game.exe') scan.eac = true;
      // Unity's OpenVR XR plugin with SteamVR's input actions: the game's controllers are OpenVR's (Vertigo 2 547)
      if (file === 'actions.json' && /(^|\/)StreamingAssets\/SteamVR$/i.test(dir)) scan.steamvrActions = true;
      if (file === 'unitysubsystemsmanifest.json' && /(^|\/)UnitySubsystems\/XRSDKOpenVR$/i.test(dir)) scan.unityOpenVr = true;
      if (file === 'openvr_api.dll') scan.openvr.push(dir);
      else if (file === 'openxr_loader.dll') scan.openxr.push(dir);
      else if (file === 'steam_api64.dll') scan.steam.push(dir);
      // Viveport's DRM: its SDK's licence library beside a game (PLAN M9, research/08-viveport.md).
      else if (file === 'viveport_api64.dll' || file === 'viveport_api.dll') scan.viveport = scan.viveport ?? dir;
      else if (file === 're_chunk_000.pak') scan.rechunk = scan.rechunk ?? dir;
      // Unreal's packed content, <Project>/Content/Paks: the sign of an Unreal game whatever its program is called
      else if (/\.(pak|utoc)$/.test(file) && PAKS_DIR.test(dir)) scan.paks = scan.paks ?? dir;
      else if (REAL_VR_FILE.test(name)) scan.realvr = scan.realvr ?? dir;
      else if (file.endsWith('.apk')) scan.apks.push({path, dir, size: entry.size || 0});
      else if (file.endsWith('.obb')) scan.obbs.push({path, dir, size: entry.size || 0});
      else if (file.endsWith('.exe')) {
        if (SHIPPING.test(name) || unrealProgram(dir, name)) scan.shipping.push(path);
        if (!HELPER_EXE.test(name)) {
          const unity = dataDirs.has(lower(name.slice(0, -4))) ? join(dir, `${name.slice(0, -4)}_Data`) : null;
          // A .NET program (its <name>.exe.config beside it) is a launcher that starts the game as a second
          // process, which Wine here can't do: Assetto Corsa's AssettoCorsa.exe, named for the game, won over
          // acs.exe, the game itself (report 253).
          const dotnet = configs.has(`${file}.config`);
          scan.exes.push({path, dir, size: entry.size || 0, unity, dotnet});
        }
      }
    }
  }
  scan.walked = walked;
  scan.cut = queue.length > 0;
  // An Unreal game whose program sits in its folder, not in <Project>/Binaries/Win64, under its own name: Ace Combat 7's
  // 280 MB Ace7Game.exe beside Game/Content/Paks (Discord 12-06, "No VR files in /data/ghostvr/pc/steam-502500, and it
  // isn't an Unreal or RE Engine game"). The program is the biggest one at or above the project folder.
  if (!scan.shipping.length && scan.paks) {
    const home = parent(parent(parent(scan.paks)));
    const above = scan.exes.filter(exe => !HELPER_EXE.test(exe.path.slice(exe.path.lastIndexOf('/') + 1))
      && (home === '' ? !exe.dir : exe.dir === home || home.startsWith(`${exe.dir}/`) || (!exe.dir && !home)));
    const biggest = [...above].sort((a, b) => (b.size || 0) - (a.size || 0))[0];
    if (biggest) scan.shipping.push(biggest.path);
  }
  return scan;
}

/** What a scan saw, for app.log when it found nothing to start VR with: Ace Combat 7 (Discord 12-08/12-10) and Hogwarts
 * Legacy (report 501) are Unreal games that said "it isn't an Unreal or RE Engine game", and nothing showed why. */
export function scanSummary(scan) {
  const mb = size => `${Math.round((size || 0) / 1048576)} MB`;
  const exes = [...scan.exes].sort((a, b) => (b.size || 0) - (a.size || 0)).slice(0, 5)
    .map(exe => `${exe.path} ${mb(exe.size)}`);
  return [`${scan.walked} folders${scan.cut ? ` (stopped at ${MAX_DIRS})` : ''}${scan.deep ? ` (some deeper than ${MAX_DEPTH} left out)` : ''}`,
    `Engine folder ${scan.engine ? 'yes' : 'no'}`,
    `Unreal paks ${scan.paks || 'none'}`,
    `Unreal programs ${scan.shipping.length ? scan.shipping.slice(0, 3).join(', ') : 'none'}`,
    `programs ${exes.length ? exes.join(', ') : 'none'}`,
    ...(scan.openvr.length ? [`openvr_api.dll in ${scan.openvr.slice(0, 3).join(', ')}`] : []),
    ...(scan.openxr.length ? [`openxr_loader.dll in ${scan.openxr.slice(0, 3).join(', ')}`] : []),
    ...(scan.apks.length ? [`${scan.apks.length} APK`] : [])].join('; ');
}

const PAKS_DIR = /(^|\/)[^/]+\/Content\/Paks(\/|$)/i;
const inPlugin = dir => /(^|\/)Engine\/Binaries\/ThirdParty(\/|$)/i.test(dir);

/** The methods the files allow, strongest evidence first. */
export function methodsIn(scan) {
  const strong = [];
  const weak = [];
  if (scan.realvr != null || scan.realvrGame) strong.push('realvr');
  if (scan.rechunk != null) strong.push('refw');
  if (scan.openvr.some(dir => !inPlugin(dir))) strong.push('openvr');
  else if (scan.openvr.length) weak.push('openvr');
  if (scan.openxr.some(dir => !inPlugin(dir))) strong.push('openxr');
  else if (scan.openxr.length) weak.push('openxr');
  if (scan.shipping.length && (scan.engine || scan.paks)) strong.push('uevr');
  // An APK is a Quest game, unless the folder is a Windows game that carries one (a companion app).
  if (scan.apks.length && !scan.exes.length && !scan.shipping.length) strong.push('quest');
  return {strong, weak};
}

/** The method for a game: the catalog's type when the files allow it, else the strongest found. */
export function chooseMethod(scan, hint = null) {
  // A community mod isn't in the folder until Ghost VR puts it there: the catalog says it.
  if (hint === 'mod') return 'mod';
  const {strong, weak} = methodsIn(scan);
  // Listed as OpenXR, but Unity's OpenVR XR plugin starts first and the controllers are SteamVR's input actions,
  // which only OpenVR serves: Vertigo 2 (547) drew through OpenXR after "VR_Init initError:
  // VRInitError_Init_PathRegistryNotFound" and its hands lay on the floor ("[SteamVR] Not Initialized (109)").
  if (hint === 'openxr' && scan.steamvrActions && scan.unityOpenVr && strong.includes('openvr')) return 'openvr';
  if (hint && (strong.includes(hint) || weak.includes(hint))) return hint;
  // The catalog knows the game is native VR but can name the other API (Roboquest VR is listed as
  // OpenVR and ships OpenXR in Unreal's plugin folder): its own runtime then, not UEVR over it.
  const native = {openvr: 'openxr', openxr: 'openvr'}[hint];
  if (native && (strong.includes(native) || weak.includes(native))) return native;
  // A native VR game never gets UEVR (or REFramework) over it: without its own VR files found, it has
  // no method (install.js says so) rather than one that shows the game's "no headset" box (report 255).
  if (native) return null;
  return strong[0] || weak[0] || null;
}

/** Letters and digits only, lower case: "I.Am.Cat.VR" and "I Am Cat" meet as "iamcatvr" and "iamcat". */
const squash = text => (text || '').toLowerCase().replace(/[^a-z0-9]/g, '');

/** The programs whose own name or folders carry the game's name, when a folder holds more than one
 * game (report 40 picked /data, report 44 a folder of three games). */
function namedFor(exes, name) {
  const want = squash(name);
  if (want.length < 3) return exes;
  const named = exes.filter(exe => exe.path.split('/').some(part => {
    const got = squash(part.replace(/\.exe$/i, ''));
    // most of the name, so a folder like bin/ isn't Robinson's
    return got.length >= 4 && (got.includes(want) || (want.includes(got) && got.length >= want.length * 0.6));
  }));
  return named.length ? named : exes;
}

/** The program to start. Wine here can't start a second process, so Unreal's small launcher is out:
 * it is always the Shipping program. A Unity game is its player (the program beside <name>_Data):
 * its VR DLL sits in <name>_Data/Plugins with no program there, and the biggest program in the folder
 * was a mod loader's ffmpeg.exe (Beat Saber, report 74) or a VR check tool (SUPERHOT VR's
 * hmd_detection/OpenVRHook.exe, report 63). Otherwise the biggest program beside the method's own file.
 * `name` (the catalog's) picks the game's own programs first. */
export function chooseExe(scan, method, name = null) {
  if (method === 'realvr' && scan.realvrGame) return scan.realvrGame.exe;
  if (method === 'quest') return questApk(scan);
  const found = namedFor(scan.shipping.map(path => ({path})), name).map(exe => exe.path);
  // a real <Project>-Win64-Shipping.exe before another program in Binaries/Win64 (acr.exe has no Shipping beside it)
  const shipping = found.some(path => SHIPPING.test(path)) ? found.filter(path => SHIPPING.test(path)) : found;
  // Unreal's own program sits in <Project>/Binaries/Win64; a program of the same name above it is Unreal's
  // bootstrap, which starts the real one as a second process: Chorus (482) ships a 266 KB root
  // Chorus-Win64-Shipping.exe that failed with "Couldn't start ... SpacePrototype\Binaries\Win64\
  // Chorus-Win64-Shipping.exe ... CreateProcess() returned 32".
  const inBinaries = shipping.filter(path => /(^|\/)Binaries\/Win(64|GDK)\/[^/]+$/i.test(path));
  // ...and the bootstrap starts the program of its own name there: Ziggy's Cosmic Adventures (546) has a root
  // ZiggyGame.exe that starts Ziggy/Binaries/Win64/ZiggyGame.exe; the ZiggyGame-Win64-Shipping.exe beside that
  // stopped at "Failed to open descriptor file ../../../Ziggy/Ziggy.uproject"
  const fileOf = path => path.slice(path.lastIndexOf('/') + 1).toLowerCase();
  const booted = found.filter(path => /(^|\/)Binaries\/Win(64|GDK)\/[^/]+$/i.test(path) && !SHIPPING.test(path)
    && scan.exes.some(exe => !/(^|\/)Binaries\//i.test(exe.path) && fileOf(exe.path) === fileOf(path)
      && path.startsWith(exe.path.includes('/') ? exe.path.slice(0, exe.path.lastIndexOf('/') + 1) : '')));
  if (method !== 'refw' && booted.length) return [...booted].sort((a, b) => a.length - b.length)[0];
  if (method !== 'refw' && inBinaries.length) return [...inBinaries].sort((a, b) => a.length - b.length)[0];
  if (method !== 'refw' && shipping.length) return [...shipping].sort((a, b) => a.length - b.length)[0];
  const home = method === 'refw' ? [scan.rechunk]
    : method === 'openvr' ? scan.openvr
      : method === 'openxr' ? scan.openxr
        : method === 'realvr' ? [parent(scan.realvr || '')] : [];
  // a launcher only when nothing else is there to start
  const native = scan.exes.filter(exe => !exe.dotnet);
  const exes = namedFor(native.length ? native : scan.exes, name);
  const biggest = list => [...list].sort((a, b) => b.size - a.size)[0]?.path || null;
  if (method !== 'refw' && method !== 'realvr') {
    const players = exes.filter(exe => exe.unity);
    const holding = players.filter(exe => home.some(dir => dir === exe.unity || dir.startsWith(`${exe.unity}/`)));
    const found = biggest(holding) || biggest(players.filter(exe => home.includes(exe.dir))) || biggest(players);
    if (found) return (method === 'openvr' || method === 'openxr') && vrBuild(scan, found) || found;
  }
  return biggest(exes.filter(exe => home.includes(exe.dir))) || biggest(exes);
}

/** A game that ships its VR build as a second copy of the same Unity program, in a folder marked VR under the flat
 * one: the flat program hands VR over by starting the VR build as a second program and quitting, and a tile can't
 * start a second program. POOLS (report 565): Steam's VR entry is "POOLS.exe VR_enabled", the flat POOLS.exe at the
 * top; it ended 7.9 s in on "NativeExeLauncher.LaunchExe failed for path: ...\POOLSVR\POOLS.exe args:
 * disableAutomaticVRModeSwitching" from VRModeSwitcher:OnApplicationQuit. The VR build is started instead, as the
 * flat one would have. Only a Unity player (its own <name>_Data) of the same file name, and only one. */
const VR_FOLDER = /^vr|vr$|[^a-z]vr[^a-z]/i;
export function vrBuild(scan, exe) {
  const me = scan.exes.find(item => item.path === exe);
  if (!me?.unity) return null;
  const file = path => lower(path.slice(path.lastIndexOf('/') + 1));
  const base = me.dir ? `${me.dir}/` : '';
  const builds = scan.exes.filter(item => item.unity && item.path !== exe && file(item.path) === file(exe)
    && item.path.startsWith(base) && item.dir.slice(base.length).split('/').some(part => VR_FOLDER.test(part)));
  return builds.length === 1 ? builds[0].path : null;
}

/** A Quest game's APK: base.apk when there is one (a Quest's own name for it), else the biggest; a split
 * APK's config.*.apk parts are never it. */
export function questApk(scan) {
  const apks = scan.apks.filter(apk => !/(^|\/)(split_)?config\.[^/]*\.apk$/i.test(apk.path));
  return apks.find(apk => /(^|\/)base\.apk$/i.test(apk.path))?.path ||
    [...apks].sort((a, b) => b.size - a.size)[0]?.path || null;
}

/** The OBB files that go with a Quest game's APK: those in its folder. */
export function questObbs(scan, apk) {
  const home = parent(apk || '');
  return scan.obbs.filter(obb => obb.dir === home).map(obb => obb.path.slice(home ? home.length + 1 : 0));
}

/** The folder of the program's steam_api64.dll, where the shell puts the Steam emulator: beside the
 * program, else the nearest one inside its folder (Unity keeps it in <Game>_Data/Plugins/x86_64, Pistol
 * Whip crashed with it left real), else Unreal's own Steamworks folder for an Unreal program (Maskmaker,
 * report 51: the emulator went to the folder top, which nothing loads). One outside the program's folder
 * otherwise belongs to another program (The Lab ships three), so none then. */
const UNREAL_STEAM = /(^|\/)Engine\/Binaries\/ThirdParty\/Steamworks\/[^/]+\/Win64$/i;
export function chooseSteamDir(scan, exe) {
  const home = parent(exe || '');
  if (scan.steam.includes(home)) return home;
  // Unreal's Steamworks folder is an Unreal program's only (a Unity game beside an Unreal tool keeps its own)
  const inside = scan.steam.filter(dir => (!home || dir.startsWith(`${home}/`)) && (SHIPPING.test(exe || '') || !UNREAL_STEAM.test(dir)));
  const shortest = list => [...list].sort((a, b) => a.length - b.length)[0] || '';
  if (inside.length) return shortest(inside);
  return SHIPPING.test(exe || '') ? shortest(scan.steam.filter(dir => UNREAL_STEAM.test(dir))) : '';
}

/** All of it at once, for one folder: {method, exe, steamDir, scan}. `name` is the catalog's. */
export async function detectGame(root, list, hint = null, pause = null, realvr = null, name = null) {
  const scan = await scanFolder(root, list, pause, realvr);
  const method = chooseMethod(scan, hint);
  const exe = method ? chooseExe(scan, method, name) : null;
  return {method, exe, steamDir: chooseSteamDir(scan, exe), scan};
}
