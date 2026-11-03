// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// R.E.A.L. VR's own installer, RealConfig.bat, read as data: Wine here can't run a batch file. Its
// "IF EXIST <program> GOTO install<GAME>" lines say which game a folder is, and that game's section
// says which of the mod's files go into the game's folder. Nothing here names a game, so a newer
// build of the mod brings its own game list.
//   Only copies into the game's folder are taken. Graphics presets and registry imports go to the
// player's profile, the Vulkan games' files to ProgramData, and the NVIDIA and permission helpers
// are Windows programs: none of those apply here.

const RULE = /^IF EXIST (.+?) GOTO install(\w+)$/i;
const COPY = /^(?:IF NOT EXIST "?([^"]+?)"? )?(X?COPY)(?: \/\w)+ "?RealRepo\\([^"]+?)"? "?([^"]+?)"?$/i;
const KEEP = /^FOR \/D \/R %%D IN \(RealRepo\\\*\) DO IF \/I NOT %%~nD==(\w+)/i;

// The mod's main file. The installer names it dxgi.dll beside the game, or leaves it under its own
// name for a launcher of its own to load; a second program can't start here, so that becomes dxgi.dll.
export const REAL_VR_DLL = 'RealVR64.dll';
const PROXY = 'dxgi.dll';

const glob = text => new RegExp(`^${text.replace(/[.+^${}()|[\]\\]/g, '\\$&').replace(/\*/g, '.*').replace(/\?/g, '.')}$`, 'i');
const unquote = text => text.trim().replace(/^"|"$/g, '');
const lines = script => script.split(/\r?\n/).map(line => line.trim());

/** [{need: [RegExp], key}], in the script's order: the first rule a folder meets is its game. */
export function realVrRules(script) {
  const rules = [];
  for (const line of lines(script)) {
    const match = RULE.exec(line);
    if (match) rules.push({need: match[1].split(/ IF EXIST /i).map(name => glob(unquote(name))), key: match[2]});
  }
  return rules;
}

/** The game a folder holds, from the names in it: {key, exe} with the program the rule named first. */
export function matchRealVr(rules, names) {
  for (const rule of rules) {
    const found = rule.need.map(test => names.find(name => test.test(name)));
    if (found.every(Boolean)) return {key: rule.key, exe: found[0]};
  }
  return null;
}

/** One game's section: {folder, copies: [{from, to, tree, ifMissing}]}, `from` under RealRepo and
 * `to` beside the game's program. null when the section puts no RealVR64.dll beside the game. */
export function realVrSection(script, key) {
  const all = lines(script);
  const start = all.findIndex(line => line.toLowerCase() === `:install${key}`.toLowerCase());
  if (start < 0) return null;
  let folder = key;
  const copies = [];
  for (const line of all.slice(start + 1)) {
    if (/^GOTO finish$/i.test(line)) break;
    const keep = KEEP.exec(line);
    if (keep) folder = keep[1];
    const match = COPY.exec(line);
    if (!match) continue;
    const [, ifMissing, verb, source, target] = match;
    const from = source.replace(/\\/g, '/');
    const name = from.split('/').pop();
    // The profile, ProgramData, or a script into RealRepo: not the game's folder.
    if (target.includes('%') || target.includes('\\') || /^RealRepo$/i.test(target)) continue;
    if (/\.(exe|bat|cmd)$/i.test(name)) continue;
    const tree = verb.toUpperCase() === 'XCOPY';
    // XCOPY puts a folder's contents into the target; COPY to "." keeps the file's name.
    const to = tree ? (target === '.' ? '' : target)
      : name.toLowerCase() === REAL_VR_DLL.toLowerCase() ? PROXY : target === '.' ? name : target;
    copies.push({from, to, tree, ifMissing: ifMissing ? unquote(ifMissing) : null});
  }
  if (!copies.some(copy => copy.to === PROXY)) return null;
  return {folder, copies};
}
