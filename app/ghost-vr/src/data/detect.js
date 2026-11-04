// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Which VR build a game needs, read from the files in its folder. Works on a `list(path)` that
// returns {name, isDirectory, size} entries, so the same rules run on the console and in tests.
//   openvr_api.dll                       OpenVR, through our OpenComposite
//   openxr_loader.dll                    OpenXR
//   *-Win64-Shipping.exe + Engine/       Unreal, through UEVR
//   re_chunk_000.pak                     RE Engine, through REFramework
//   a R.E.A.L. VR folder                 R.E.A.L. VR
//   a program R.E.A.L. VR's installer    R.E.A.L. VR, with a build in <data>/mods/realvr (realvr.js)
//   has a setup for
// A VR DLL inside Unreal's own plugin folder (Engine/Binaries/ThirdParty) is weak evidence: flat
// Unreal games ship it too, so it only counts when the catalog says the game is native VR.

import {matchRealVr} from './realvr.js';

const MAX_DEPTH = 6;
const MAX_DIRS = 4000;

// Folders that hold what Ghost VR or another tool added, not the game.
// Easy Anti-Cheat's folder (start_protected_game.exe is its launcher): the game page says it can't run.
const EAC_DIR = /^easyanticheat/i;
const SKIP_DIR = /^(\.|__MACOSX$|uevr$|uevr-profile$)/i;
const REAL_VR_DIR = /^r\.?e\.?a\.?l\.?[ _-]?vr$/i;
const REAL_VR_FILE = /^realvr(64)?\.(dll|ini)$/i;
export const SHIPPING = /-Win(64|GDK)-Shipping\.exe$/i;
const HELPER_EXE = /^(unins|uninst|setup|install|vc_?redist|dxsetup|dxwebsetup|dotnet|ndp\d|crashpad|crashreport|crashhandler|unitycrashhandler|ue\dprereq|uecrash|easyanticheat|eaanticheat|eac_|steamerrorreporter|steamservice|vrcompositor|reframework|uevrinjector|quicksfv|7z)/i;

const lower = name => name.toLowerCase();
const join = (dir, name) => (dir ? `${dir}/${name}` : name);
const parent = path => (path.includes('/') ? path.slice(0, path.lastIndexOf('/')) : '');

/** Walks the folder breadth first; `pause` lets a long walk give the interface a turn. `realvr` is
 * the rules of a R.E.A.L. VR build on the console (realVrRules), when there is one. */
export async function scanFolder(root, list, pause = null, realvr = null) {
  const scan = {openvr: [], openxr: [], steam: [], rechunk: null, shipping: [], engine: false, realvr: null,
    realvrGame: null, exes: [], eac: false};
  const queue = [{dir: '', depth: 0}];
  let walked = 0;
  while (queue.length && walked < MAX_DIRS) {
    const {dir, depth} = queue.shift();
    walked += 1;
    if (pause && walked % 64 === 0) await pause();
    const entries = list(join(root, dir));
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
        if (SKIP_DIR.test(name)) continue;
        if (name === 'Engine') scan.engine = true;
        if (depth < MAX_DEPTH) queue.push({dir: path, depth: depth + 1});
        continue;
      }
      const file = lower(name);
      if (file === 'start_protected_game.exe') scan.eac = true;
      if (file === 'openvr_api.dll') scan.openvr.push(dir);
      else if (file === 'openxr_loader.dll') scan.openxr.push(dir);
      else if (file === 'steam_api64.dll') scan.steam.push(dir);
      else if (file === 're_chunk_000.pak') scan.rechunk = scan.rechunk ?? dir;
      else if (REAL_VR_FILE.test(name)) scan.realvr = scan.realvr ?? dir;
      else if (file.endsWith('.exe')) {
        if (SHIPPING.test(name)) scan.shipping.push(path);
        if (!HELPER_EXE.test(name)) scan.exes.push({path, dir, size: entry.size || 0});
      }
    }
  }
  return scan;
}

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
  if (scan.shipping.length && scan.engine) strong.push('uevr');
  return {strong, weak};
}

/** The method for a game: the catalog's type when the files allow it, else the strongest found. */
export function chooseMethod(scan, hint = null) {
  // A community mod isn't in the folder until Ghost VR puts it there: the catalog says it.
  if (hint === 'mod') return 'mod';
  const {strong, weak} = methodsIn(scan);
  if (hint && (strong.includes(hint) || weak.includes(hint))) return hint;
  // The catalog knows the game is native VR but can name the other API (Roboquest VR is listed as
  // OpenVR and ships OpenXR in Unreal's plugin folder): its own runtime then, not UEVR over it.
  const native = {openvr: 'openxr', openxr: 'openvr'}[hint];
  if (native && (strong.includes(native) || weak.includes(native))) return native;
  return strong[0] || weak[0] || null;
}

/** The program to start. Wine here can't start a second process, so Unreal's small launcher is out:
 * it is always the Shipping program. Otherwise the biggest program beside the method's own file. */
export function chooseExe(scan, method) {
  if (method === 'realvr' && scan.realvrGame) return scan.realvrGame.exe;
  if (method !== 'refw' && scan.shipping.length) return [...scan.shipping].sort((a, b) => a.length - b.length)[0];
  const home = method === 'refw' ? [scan.rechunk]
    : method === 'openvr' ? scan.openvr
      : method === 'openxr' ? scan.openxr
        : method === 'realvr' ? [parent(scan.realvr || '')] : [];
  const biggest = list => [...list].sort((a, b) => b.size - a.size)[0]?.path || null;
  return biggest(scan.exes.filter(exe => home.includes(exe.dir))) || biggest(scan.exes);
}

/** The folder of the program's steam_api64.dll, where the shell puts the Steam emulator: beside the
 * program, else the nearest one inside its folder (Unity keeps it in <Game>_Data/Plugins/x86_64). One
 * outside the program's folder belongs to another program (The Lab ships three), so none then. */
export function chooseSteamDir(scan, exe) {
  const home = parent(exe || '');
  if (scan.steam.includes(home)) return home;
  const inside = scan.steam.filter(dir => !home || dir.startsWith(`${home}/`));
  return inside.sort((a, b) => a.length - b.length)[0] || '';
}

/** All of it at once, for one folder: {method, exe, steamDir, scan}. */
export async function detectGame(root, list, hint = null, pause = null, realvr = null) {
  const scan = await scanFolder(root, list, pause, realvr);
  const method = chooseMethod(scan, hint);
  const exe = method ? chooseExe(scan, method) : null;
  return {method, exe, steamDir: chooseSteamDir(scan, exe), scan};
}
