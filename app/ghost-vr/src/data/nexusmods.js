// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Mods from Nexus Mods in a PC game on this console: the weapons, maps and fixes players put in a VR game, on top of the way
// Ghost VR runs it. nexus.js talks to Nexus; nexuslayout.js says where a download's files go; this puts them there, with the
// loader they need, and takes them out again.
//   Every file that goes in is listed in <game>/ghostvr-mods.json, the mods in the order they went in. A file of the game's
// own stays beside as <name>.gvmod-orig. When two mods have the same file the later one's counts, as in a mod manager, and
// the earlier one's waits as <name>.gvmod-<number>: taking either out, in any order, leaves the other whole and the game as it was.
//   Paths there are in the game's folder, or start with @locallow, @local, @documents (Windows's own folders in the tile's
// prefix) or @uevr (the profile UEVR reads).
import {FileSystem} from '@ps5-react/core';
import GAMES from './nexusgames.json';
import {gameByKey} from '../catalog/index.js';
import {installInfo} from './console.js';
import {tool} from './engine.js';
import {liveFix, liveFixes} from './fixes.js';
import {fetchAsset, filesUnder, named, releaseWith, unzip} from './install.js';
import {isArchive} from './mods.js';
import {dropFile, fetchFile, filePaths, isHaptics, recipeFile} from './nexus.js';
import {baseOf, fomodPlan, overrideOf, planFiles} from './nexuslayout.js';
import {note} from './state.js';
import {is32Bit, setAddons, uevrPersistentDir, windowsDir, withHeadDpad, withoutFrameLag, writeUevrScripts} from './tiles.js';
import {UEVR_PROFILE} from './uevr.js';

const LIST = 'ghostvr-mods.json';
const ORIGINAL = '.gvmod-orig';   // not install.js's: the two never mix up whose original a file is
const STAGE = '.ghostvr-mod-stage';
const dirOf = path => (path.includes('/') ? path.slice(0, path.lastIndexOf('/')) : '');
const join = (...parts) => parts.filter(Boolean).join('/');
const low = text => String(text).toLowerCase();
const list = path => { try { return FileSystem.readDir(path) || []; } catch { return []; } };
const clear = path => { if (FileSystem.exists(path)) FileSystem.removeTree(path); };

// --- which game is which there --------------------------------------------------------------------

/** A game's line in nexusgames.json ({domain, gid, vr?, tags?, kind?, mark?, to?, bases?, umm?, why?}), or null. */
export const nexusGame = game => (game && (liveFix('nexusgames', game.k) || GAMES[game.k])) || null;
/** Every game of ours with mods there, [{game, there}], in the file's order. */
export const nexusGames = () => Object.entries({...GAMES, ...liveFixes('nexusgames')}).map(([key, there]) => ({game: gameByKey(key), there})).filter(one => one.game);

/** Why a mod isn't for a PS5 whatever its files are, or ''. */
export const notHere = mod => (isHaptics(mod?.name) ? 'It’s for a haptic vest or gun, which needs its maker’s own app on a PC.' : '');

// --- what's in a game ------------------------------------------------------------------------------
// The list: {mods: [entry], originals: [path], held?}. An entry is one downloaded file of a mod ({n, id, gid, file, label, version,
// date, name, by, put, ...}) or a loader ({n, loader, name, put, ...}); `n` counts up and names what waits under another's file.

function readList(root) {
  try {
    const {mods, originals, held} = JSON.parse(FileSystem.readFile(`${root}/${LIST}`));
    if (Array.isArray(mods) && Array.isArray(originals)) return {mods, originals, ...(held ? {held} : {})};
  } catch { /* none yet */ }
  return {mods: [], originals: []};
}

function saveList(root, state) {
  if (!state.mods.length) { clear(`${root}/${LIST}`); return; }
  FileSystem.writeFile(`${root}/${LIST}.tmp`, `${JSON.stringify(state, null, 1)}\n`, {sync: true});
  FileSystem.chmod(`${root}/${LIST}.tmp`, 0o666);
  FileSystem.rename(`${root}/${LIST}.tmp`, `${root}/${LIST}`);
}

/** The Nexus mods in a game here, the last one put in first: [{id, gid, domain, name, by, files: [{id, name, version, date, whole}]}].
 * `whole` is false when some of a file's parts aren't there any more (the game was set up again over them). */
export function nexusModsIn(game) {
  const here = installInfo(game);
  if (here?.kind !== 'pc' || !here.path) return [];
  const where = places(here), out = new Map();
  for (const mod of readList(here.path).mods.filter(one => !one.loader && !one.upscaler).reverse()) {
    const key = `${mod.gid}/${mod.id}`;
    if (!out.has(key)) out.set(key, {id: mod.id, gid: mod.gid, domain: mod.domain, name: mod.name, by: mod.by, files: []});
    // a few of its files speak for a mod of thousands
    const few = mod.put.filter((_, index) => index % Math.ceil(mod.put.length / 12) === 0);
    out.get(key).files.push({id: mod.file, name: mod.label, version: mod.version, date: mod.date, choice: mod.choice, whole: few.every(path => there(where, mod, path))});
  }
  return [...out.values()];
}
export const nexusModIn = (game, gid, id) => nexusModsIn(game).find(mod => mod.id === id && mod.gid === gid) || null;

// --- places ---------------------------------------------------------------------------------------

/** Where a game's files are: its folder, and how its paths become the console's. */
function places(here) {
  const tile = here.tile || '';
  const outside = {
    '@locallow': () => windowsDir(tile, 'locallow'), '@local': () => windowsDir(tile, 'local'), '@documents': () => windowsDir(tile, 'documents'),
    '@uevr': () => uevrPersistentDir(tile),
  };
  return {root: here.path, tile, at: path => {
    const [top] = path.split('/');
    if (!outside[top]) return path ? `${here.path}/${path}` : here.path;
    const base = outside[top]();
    return base && `${base}${path.slice(top.length)}`;
  }};
}
const waiting = (target, mod) => `${target}.gvmod-${mod.n}`;
function there(where, mod, path) {
  const target = where.at(path);
  return Boolean(target) && (FileSystem.exists(target) || FileSystem.exists(waiting(target, mod)));
}

/** A folder moved to a place that may be on another drive. */
async function moveTree(from, to) {
  clear(to);
  try { FileSystem.rename(from, to); } catch {
    await tool('copy', {from, to});
    clear(from);
  }
}

/** Paths as the game's own folders spell them (the console tells Paks from paks), each folder read once: mods have thousands. */
function speller(root) {
  const seen = new Map();
  return rel => {
    let at = '';
    for (const part of rel.split('/').filter(Boolean)) {
      const key = low(at);
      if (!seen.has(key)) seen.set(key, new Map(list(at ? `${root}/${at}` : root).map(entry => [low(entry.name), entry.name])));
      const names = seen.get(key);
      if (!names.has(low(part))) names.set(low(part), part);
      at = join(at, names.get(low(part)));
    }
    return at;
  };
}

const has = (mod, path) => mod.put.some(one => low(one) === low(path));
/** Whether Ghost VR's own way to run the game put this file there: it stays. UEVR's profile is the player's to change. */
function isOurs(record, path) {
  return (record.files || []).some(file => baseOf(file.path) !== UEVR_PROFILE && (low(file.path) === low(path) || low(path).startsWith(`${low(file.path)}/`)));
}

/** Puts one file in: `from` is moved there, or `text` written. False for a file that isn't a mod's to change. */
function putIn(where, state, record, mod, {from, text, to}) {
  const target = where.at(to);
  if (!target || isOurs(record, to)) return false;
  if (FileSystem.exists(target)) {
    const last = state.mods.filter(one => one !== mod && has(one, to)).pop();
    if (has(mod, to)) FileSystem.remove(target);
    else if (last) FileSystem.rename(target, waiting(target, last));
    else if (FileSystem.exists(`${target}${ORIGINAL}`)) FileSystem.remove(target);
    else {
      FileSystem.rename(target, `${target}${ORIGINAL}`);
      state.originals.push(to);
    }
  } else FileSystem.mkdir(dirOf(target), {recursive: true});
  if (from) FileSystem.rename(from, target);
  else FileSystem.writeFile(target, text);
  FileSystem.chmod(target, 0o777);
  if (!has(mod, to)) mod.put.push(to);
  return true;
}

/** Takes an entry's files out: what was under each one comes back, another mod's or the game's own. */
function takeOut(where, state, record, mod) {
  const after = state.mods.filter(one => one !== mod);
  const folders = new Set();
  for (const path of [...mod.put].reverse()) {
    const target = where.at(path);
    if (!target) continue;
    const mine = waiting(target, mod);
    if (FileSystem.exists(mine)) { FileSystem.remove(mine); continue; }   // another mod's is on top of it, and stays there
    if (isOurs(record, path)) continue;   // Ghost VR's own since
    if (FileSystem.exists(target)) FileSystem.remove(target);
    const under = after.filter(one => has(one, path) && FileSystem.exists(waiting(target, one))).pop();
    const own = state.originals.findIndex(one => low(one) === low(path));
    if (under) FileSystem.rename(waiting(target, under), target);
    else if (own >= 0) {
      if (FileSystem.exists(`${target}${ORIGINAL}`)) FileSystem.rename(`${target}${ORIGINAL}`, target);
      state.originals.splice(own, 1);
    }
    folders.add(dirOf(path));
  }
  // the folders that held only its files go too, up to the game's
  for (const folder of folders) {
    const top = folder.startsWith('@') ? folder.split('/')[0] : '';
    for (let dir = folder; dir && dir !== top && FileSystem.exists(where.at(dir)) && !list(where.at(dir)).length; dir = dirOf(dir)) FileSystem.remove(where.at(dir));
  }
  state.mods = after;
}

/** Before Steam brings a game up to date: each file of the game's own that a mod stands in for goes back in its place, so Steam
 * compares and updates the real one. releaseMods puts the mods' back on top, and the updated ones under them. */
export function holdMods(root, tile) {
  const state = readList(root);
  if (!state.mods.length || state.held) return;
  const where = places({path: root, tile});
  for (const path of state.originals) {
    const target = where.at(path), top = state.mods.filter(one => has(one, path)).pop();
    if (path.startsWith('@') || !top || !FileSystem.exists(`${target}${ORIGINAL}`)) continue;
    if (FileSystem.exists(target)) FileSystem.rename(target, waiting(target, top));
    FileSystem.rename(`${target}${ORIGINAL}`, target);
  }
  state.held = true;
  saveList(root, state);
}
export function releaseMods(root, tile) {
  const state = readList(root);
  if (!state.held) return;
  const where = places({path: root, tile});
  for (const path of state.originals) {
    const target = where.at(path), top = state.mods.filter(one => has(one, path)).pop();
    if (path.startsWith('@') || !top || !FileSystem.exists(waiting(target, top))) continue;
    if (FileSystem.exists(target)) FileSystem.rename(target, `${target}${ORIGINAL}`);
    FileSystem.rename(waiting(target, top), target);
  }
  delete state.held;
  saveList(root, state);
}

// --- what the game is ------------------------------------------------------------------------------

/** What nexuslayout.js asks about a game. */
function factsOf(here, there) {
  const root = here.path, home = dirOf(here.exe || ''), spell = speller(root);
  const exists = path => path === '' || FileSystem.exists(`${root}/${spell(path)}`);
  // Unity: <program>_Data beside it
  const own = join(home, `${baseOf(here.exe || '').replace(/\.exe$/i, '')}_Data`);
  const data = exists(own) ? spell(own) : (one => (one ? join(home, one.name) : null))(list(join(root, home)).find(entry => entry.isDirectory && /_Data$/i.test(entry.name)));
  // Unreal: the folder that holds Content/Paks, the program's own when it can be told by its place
  const up = /^(.*)\/Binaries\/Win(64|GDK)$/i.exec(home)?.[1];
  const project = data ? null : up !== undefined && exists(join(up, 'Content/Paks')) ? up
    : list(root).filter(entry => entry.isDirectory && entry.name !== 'Engine').map(entry => entry.name).find(name => exists(join(name, 'Content/Paks'))) ?? null;
  const place = text => {
    const known = {'{data}': data, '{project}': project, '{home}': home, '{root}': '', '{locallow}': here.tile && windowsDir(here.tile, 'locallow') ? '@locallow' : null};
    const [top] = text.split('/');
    if (!(top in known)) return text;
    return known[top] === null ? null : join(known[top], text.slice(top.length + 1));
  };
  return {home, data, project, il2cpp: exists(join(home, 'GameAssembly.dll')), umm: Boolean(there.umm), uevr: here.method === 'uevr', words: null, has: exists,
    spelled: spell, place};
}

const WORDS = 'BepInEx|MelonLoader|QModManager|UnityModManager';
/** Which loaders a download's own libraries name. */
async function wordsIn(stage, paths) {
  const found = new Set();
  for (const path of paths.filter(one => /\.dll$/i.test(one)).slice(0, 12)) {
    try { for (const word of (await tool('words', {path: `${stage}/${path}`, words: WORDS})).words) found.add(word); } catch (error) { note(`nexus mod: ${error.message}`); }
  }
  return [...found];
}

/** What would happen with a file before it's downloaded, from the list of what's in it on Nexus: {refuse} | {choose: [name]} |
 * {loader?, files: how many} | {} when that can only be told with the file here. */
export async function lookInside(game, mod, file, choice) {
  const here = installInfo(game), there = nexusGame(game);
  const why = notHere(mod);
  if (why) return {refuse: why};
  if (!here?.path || !there) return {};
  const {paths, total} = await filePaths(mod.gid, mod.id, file.id, 2000);
  if (!paths.length || paths.length < total || paths.every(path => isArchive(path))) return {};
  const plan = planIt(paths, mod, factsOf(here, there), there, choice);
  if (plan.refuse) return {refuse: plan.refuse};
  if (plan.choose) return {choose: plan.choose.map(one => one.name)};
  return plan.unsure || plan.fomod ? {} : {files: plan.files.length, ...(plan.loader ? {loader: LOADERS[plan.loader].name} : {})};
}

/** The plan, with the player's pick where a download holds several versions. */
function planIt(paths, mod, facts, there, choice) {
  let plan = planFiles({paths, name: mod.name, facts, rule: there});
  const picked = plan.choose?.find(one => one.name === choice);
  if (picked) plan = planFiles({paths: picked.under, name: picked.name || mod.name, facts, rule: there});
  return plan;
}

// --- loaders ---------------------------------------------------------------------------------------

// What most mods need under them. Each comes from its makers' own release, goes in with the first mod that needs it and out
// with the last. BepInEx 5 is for Unity's Mono games, 6 for the ones compiled to C++ (GameAssembly.dll).
const LOADERS = {
  bepinex: {name: 'BepInEx', by: 'the BepInEx team', mark: 'BepInEx/core', repo: 'BepInEx/BepInEx',
    pick: facts => (facts.il2cpp ? {tag: 'v6.0.0-pre.2', asset: 'BepInEx-Unity.IL2CPP-win-x64-6.0.0-pre.2.zip'} : {tag: 'v5.4.23.6', asset: 'BepInEx_win_x64_5.4.23.6.zip'})},
  melon: {name: 'MelonLoader', by: 'Lava Gang', mark: 'MelonLoader', repo: 'LavaGang/MelonLoader', pick: () => ({tag: 'v0.7.3', asset: 'MelonLoader.x64.zip'})},
  ue4ss: {name: 'UE4SS', by: 'the UE4SS team', mark: 'ue4ss', repo: 'UE4SS-RE/RE-UE4SS', pick: () => ({tag: 'v4.0.0', asset: /^UE4SS_v[\d.]+\.zip$/})},
  umm: {name: 'Unity Mod Manager', by: 'newman55'},
};

/** Puts in the loader a mod needs, unless the game has it (its own, or from another mod): its entry is listed first, so a stop
 * halfway takes out what went in. */
async function putLoader(job, kind, ctx, report) {
  const {where, state, record, facts} = ctx;
  const it = LOADERS[kind];
  if (state.mods.some(one => one.loader === kind)) return;
  const mod = {n: nextOf(state), loader: kind, name: it.name, by: it.by, version: '', put: [], overrides: []};
  if (kind === 'umm') {
    if (facts.has(join(facts.data, 'Managed/UnityModManager/UnityModManager.dll'))) return;
    state.mods.push(mod);
    await putUmm(job, mod, ctx, report);
  } else {
    if (facts.has(join(facts.home, it.mark))) return;
    state.mods.push(mod);
    const {tag, asset} = it.pick(facts);
    const has = typeof asset === 'string' ? named(asset) : found => (found.assets || []).find(one => asset.test(one.name)) || null;
    const release = await releaseWith({repo: it.repo, tag}, has, String(asset));
    const file = typeof asset === 'string' ? asset : release.assets.find(one => asset.test(one.name))?.name;
    const zip = await fetchAsset(job, release, file || String(asset), it.repo, report);
    const stage = `${where.root}/${STAGE}-loader`;
    await unzip(job, zip, stage);
    mod.version = release.tag_name;
    for (const path of filesUnder(stage)) if (path.includes('/') || !/\.(txt|md)$/i.test(path)) putIn(where, state, record, mod, {from: `${stage}/${path}`, to: join(facts.home, path)});
    clear(stage);
  }
  mod.overrides = overridesOf(mod, facts.home);
  note(`nexus mod: ${it.name} ${mod.version} for ${record.name || record.key}`);
}

const nextOf = state => state.mods.reduce((most, one) => Math.max(most, one.n), 0) + 1;
const overridesOf = (mod, home) => [...new Set(mod.put.filter(path => dirOf(path) === home).map(path => overrideOf(path)).filter(Boolean))];

/** Unity Mod Manager is set up by a Windows program; this does what it does for one game (its Doorstop way in): its library beside
 * the game's, and the game's own lines of its list. The list says how it starts in each game. */
async function putUmm(job, mod, {where, state, record, facts, there}, report) {
  const part = await recipeFile({nexus: 'site/21', gid: 2295, asset: 'unity ?mod ?manager'});
  const zip = await fetchFile(part, hooksOf(job, report));
  const stage = `${where.root}/${STAGE}-loader`;
  await unzip(job, zip, stage);
  const all = filesUnder(stage), managed = join(facts.data, 'Managed'), to = join(managed, 'UnityModManager');
  const file = name => all.find(path => low(baseOf(path)) === low(name) && !/harmony\/2/i.test(path));
  const config = FileSystem.readFile(`${stage}/${file('UnityModManagerConfig.xml') || ''}`);
  const line = [...config.matchAll(/<GameInfo\b[^>]*\bName="([^"]+)"[\s\S]*?<\/GameInfo>/g)].find(one => one[1] === there.umm)?.[0];
  if (!line) throw new Error(`Unity Mod Manager doesn’t list ${there.umm} any more`);
  const two = /<HarmonyVersion>2/i.test(line) && all.find(path => /harmony\/2[\d.]*\/0harmony\.dll$/i.test(path));
  const want = [[two || file('0Harmony.dll'), '0Harmony.dll'], [file('dnlib.dll'), 'dnlib.dll'], [file('UnityModManager.dll'), 'UnityModManager.dll'], [file('UnityModManager.xml'), 'UnityModManager.xml']];
  if (!facts.has(join(managed, 'System.Xml.dll'))) want.push([file('System.Xml.dll'), 'System.Xml.dll']);
  const missing = want.find(([from]) => !from);
  if (missing || !file('winhttp_x64.dll')) throw new Error(`Unity Mod Manager’s download has no ${missing?.[1] || 'winhttp_x64.dll'}`);
  for (const [from, name] of want) putIn(where, state, record, mod, {from: `${stage}/${from}`, to: join(to, name)});
  putIn(where, state, record, mod, {text: `<?xml version="1.0" encoding="utf-8"?>\n${line}\n`, to: join(to, 'Config.xml')});
  putIn(where, state, record, mod, {text: '<?xml version="1.0" encoding="utf-8"?>\n<Param>\n  <CheckUpdates>0</CheckUpdates>\n  <ShowOnStart>0</ShowOnStart>\n</Param>\n', to: join(to, 'Params.xml')});
  putIn(where, state, record, mod, {from: `${stage}/${file('winhttp_x64.dll')}`, to: join(facts.home, 'winhttp.dll')});
  putIn(where, state, record, mod, {text: `[General]\nenabled = true\ntarget_assembly = ${join(to, 'UnityModManager.dll').slice(facts.home ? facts.home.length + 1 : 0).replace(/\//g, '\\')}\n`, to: join(facts.home, 'doorstop_config.ini')});
  mod.version = part.file.version;
  clear(stage);
  dropFile(zip);
}

// --- Skyrim VR and Fallout 4 VR ----------------------------------------------------------------------

const BETHESDA = {'skyrimvr.exe': {local: 'Skyrim VR'}, 'fallout4vr.exe': {local: 'Fallout4VR', custom: '@documents/My Games/Fallout4VR/Fallout4Custom.ini'}};

/** The game's list of plugins to load: the mods' own lines in it, masters first, every other line as it was. */
function syncPlugins(where, here, plugins, gone) {
  const rule = BETHESDA[low(baseOf(here.exe || ''))];
  const base = rule && where.at(`@local/${rule.local}`);
  if (!base) return;
  const path = `${base}/plugins.txt`;
  let lines = [];
  try { lines = FileSystem.readFile(path).split(/\r?\n/).filter(Boolean); } catch { /* the game makes it at its first start */ }
  const name = line => low(line.replace(/^\*/, '').trim());
  const drop = new Set(gone.map(low)), want = plugins.filter(plugin => !lines.some(line => name(line) === low(plugin)));
  const order = plugin => (/\.esm$/i.test(plugin) ? 0 : 1);
  const next = [...lines.filter(line => !drop.has(name(line))), ...want.sort((a, b) => order(a) - order(b)).map(plugin => `*${plugin}`)];
  FileSystem.mkdir(base, {recursive: true});
  FileSystem.writeFile(path, `${next.join('\r\n')}\r\n`, {sync: true});
  if (!rule.custom) return;
  // Fallout 4 reads loose files once its own ini says so
  const ini = where.at(rule.custom);
  let text = '';
  try { text = FileSystem.readFile(ini); } catch { /* none yet */ }
  if (/^\s*bInvalidateOlderFiles\s*=/im.test(text)) return;
  const add = 'bInvalidateOlderFiles=1\r\nsResourceDataDirsFinal=\r\n';
  text = /^\s*\[Archive\]\s*$/im.test(text) ? text.replace(/^\s*\[Archive\]\s*\r?\n?/im, found => `${found.trimEnd()}\r\n${add}`) : `${text}${text && !text.endsWith('\n') ? '\r\n' : ''}[Archive]\r\n${add}`;
  FileSystem.mkdir(dirOf(ini), {recursive: true});
  FileSystem.writeFile(ini, text, {sync: true});
}

// --- in and out -----------------------------------------------------------------------------------

const hooksOf = (job, report) => ({
  onWait: () => report('download', 0, {wait: 'nexus'}),
  onProgress: (done, total) => report('download', total ? done / total : 0, {bytes: done, total}),
  alive: () => running(job),
  follow: async (task, onChange) => {
    job.stop = () => task.cancel();
    const off = task.subscribe(onChange);
    try { return await task.done; } finally { off?.(); job.stop = null; }
  },
});

/** What a mod needs of the tile, once the list changed. */
function settle(where, state) {
  const all = key => [...new Set(state.mods.flatMap(mod => mod[key] || []))];
  if (where.tile) setAddons(where.tile, all('overrides'), all('settings'));
}

const running = job => { if (job.state !== 'running') throw new Error('Cancelled'); };

// A file's name without its version: "Better Hands v1.4" and "Better Hands v1.5" are one file's versions, "Map pack 1" and
// "Map pack 2" two files.
const plainName = file => low(file.label || file.name).replace(/\bv?\d+(\.\d+)+\w*\b|\bv\d+\b/g, '').replace(/[\s_()-]+/g, ' ').trim();
/** What a file takes the place of in a game: the same one, or its earlier version. */
const replaces = (file, one) => one.file === file.id || plainName(one) === plainName(file);

/** Puts a file of a mod in a game. job.detail: {nexus: {id, gid, domain, name, by, version}, file: one of getFiles', choice?}. The mod's
 * other files stay in beside it; the same file again, or a newer version of it, takes the old one's place. */
export async function installNexusMod(job, game, report) {
  const {nexus: asked, file, choice} = job.detail;
  const here = installInfo(game), rule = nexusGame(game);
  if (here?.kind !== 'pc' || !here.path) throw new Error(`Add ${game.n} to this console first`);
  if (!rule) throw new Error(`Ghost VR doesn’t know how ${game.n}’s mods on Nexus Mods go in`);
  if (notHere(asked)) throw new Error(notHere(asked));
  const root = here.path, stage = `${root}/${STAGE}`, where = places(here);
  if (here.exe && await is32Bit(`${root}/${here.exe}`)) throw new Error('This game is a 32-bit program, and Ghost VR can’t put mods in those yet');
  report('download', 0);
  const path = await fetchFile({...asked, file}, hooksOf(job, report));
  running(job);
  report('unpack', 0);
  releaseMods(root, where.tile);
  const state = readList(root);
  const plugins = state.mods.flatMap(one => one.plugins || []);
  const mod = {n: 0, id: asked.id, gid: asked.gid, domain: asked.domain, file: file.id, label: file.name, version: file.version || asked.version, date: file.date,
    name: asked.name, by: asked.by, choice, put: [], overrides: []};
  let outside = null;
  clear(stage);
  try {
    await openUp(job, path, stage);
    running(job);
    const facts = factsOf(here, rule);
    const plan = await planStage(stage, asked, facts, rule, choice);
    const light = plan.plugins?.find(one => /\.esl$/i.test(one));
    if (light && !facts.has('Data/SKSE/Plugins/skyrimvresl.dll') && !plan.files.some(one => /skyrimvresl\.dll$/i.test(one.to))) throw new Error(`${light} is a light plugin, which the VR game can’t read without Skyrim VR ESL Support. Install that mod first`);
    if (plan.plugins?.length && !where.at('@local')) throw new Error(`Start ${game.n} once, so it makes its list of plugins, then install the mod`);
    report('files', 0);
    if (plan.loader) {
      mod.needs = plan.loader;
      await putLoader(job, plan.loader, {where, state, record: here, facts, there: rule}, report);
      running(job);
    }
    mod.n = nextOf(state);
    const home = facts.home ? `${facts.home}/${UEVR_PROFILE}` : UEVR_PROFILE;
    const files = plan.uevr ? plan.files.map(one => ({...one, to: `${home}/${one.to}`})) : plan.files.map(one => ({...one, to: one.to.startsWith('@') ? one.to : facts.spelled(one.to)}));
    if (plan.uevr) {
      // PS VR2's controllers have no thumbrest for UEVR's d-pad (tiles.js), and UEVR reads its own copy once the game has started
      const config = plan.files.find(one => low(one.to) === 'config.txt')?.from;
      if (config) FileSystem.writeFile(`${stage}/${config}`, withHeadDpad(FileSystem.readFile(`${stage}/${config}`)));
      // and a profile's frozen CVars would replace the r.OneFrameThreadLag 0 we set (tiles.js uevrFrameLagOnce), unless it sets its own
      const cvars = plan.files.find(one => low(one.to) === 'cvars_data.txt')?.from;
      if (cvars) FileSystem.writeFile(`${stage}/${cvars}`, withoutFrameLag(FileSystem.readFile(`${stage}/${cvars}`)));
      const live = where.at('@uevr');
      if (live && FileSystem.exists(live)) {
        outside = `${live}${STAGE}`;
        clear(outside);
        await tool('copy', {from: stage, to: outside});
        files.push(...plan.files.map(one => ({...one, to: `@uevr/${one.to}`})));
      }
    } else if (files.some(one => one.to.startsWith('@'))) {
      // Windows's folders are in the tile's prefix, often on another drive than the game
      const top = where.at(files.find(one => one.to.startsWith('@')).to.split('/')[0]);
      FileSystem.mkdir(top, {recursive: true});
      outside = `${top}/${STAGE}`;
      await moveTree(stage, outside);
    }
    let done = 0;
    for (const one of files) {
      const from = one.from && `${outside && one.to.startsWith('@') ? outside : stage}/${one.from}`;
      putIn(where, state, here, mod, {from, text: one.text, to: one.to});
      done += 1;
      if (done % 50) continue;
      report('files', done / files.length);
      await new Promise(resolve => { setTimeout(resolve, 0); });
      running(job);
    }
    if (!mod.put.length) throw new Error('Nothing in it could go in the game');
    mod.overrides = overridesOf(mod, facts.home);
    if (plan.settings) mod.settings = plan.settings;
    if (plan.plugins?.length) mod.plugins = plan.plugins;
    mod.at = new Date().toISOString().slice(0, 10);
    const older = state.mods.filter(one => one.id === mod.id && one.gid === mod.gid && replaces(file, one));
    state.mods.push(mod);
    for (const one of older) takeOut(where, state, here, one);
    finishUp(where, state, here, rule, plugins);
    if (plan.uevr && where.tile) writeUevrScripts(where.tile);
    dropFile(path);
    note(`nexus mod: ${rule.domain}/${asked.id} file ${file.id} in ${game.k}: ${mod.put.length} files${mod.overrides.length ? `, ${mod.overrides.join(' ')}` : ''}${mod.needs ? `, with ${mod.needs}` : ''}`);
    report('files', 1);
  } catch (error) {
    if (!state.mods.includes(mod)) takeOut(where, state, here, mod);   // what went in so far
    finishUp(where, state, here, rule, plugins);
    throw error;
  } finally {
    for (const folder of [stage, `${stage}-loader`, `${stage}.zip`, outside]) if (folder) clear(folder);
  }
}

/** After a change: loaders no mod needs come out, and the list, the tile and the game's plugin list say what's in. */
function finishUp(where, state, here, rule, plugins) {
  for (const loader of state.mods.filter(mod => mod.loader)) if (!state.mods.some(mod => mod.needs === loader.loader)) takeOut(where, state, here, loader);
  saveList(here.path, state);
  settle(where, state);
  const now = state.mods.flatMap(one => one.plugins || []);
  if (rule?.kind === 'bethesda' && (now.length || plugins.length)) syncPlugins(where, here, now, plugins.filter(name => !now.includes(name)));
}

/** A download opened in the staging folder; what's only archives inside is opened too, each in a folder of its name. */
async function openUp(job, path, stage) {
  if (!isArchive(path) && !/\.tar$/i.test(path)) {
    await moveTree(dirOf(path), stage);   // one file, in a folder of its own
    clear(`${stage}/done.json`);
    return;
  }
  await unzip(job, path, stage);
  const inner = filesUnder(stage).filter(one => !/\.(txt|md|pdf|png|jpe?g|url)$/i.test(one));
  if (!inner.length || inner.length > 6 || !inner.every(isArchive)) return;
  for (const one of inner) {
    running(job);
    FileSystem.rename(`${stage}/${one}`, `${stage}.zip`);
    await unzip(job, `${stage}.zip`, `${stage}/${one.replace(/\.\w+$/, '')}`);
    clear(`${stage}.zip`);
  }
}

async function planStage(stage, asked, facts, there, choice) {
  const paths = filesUnder(stage);
  let plan = planIt(paths, asked, facts, there, choice);
  if (plan.fomod) {
    // written by Windows tools, often as UTF-16
    const xml = FileSystem.readFile(`${stage}/${plan.fomod}`).replace(/\u0000/g, '').replace(/^[\ufffd\ufeff]+/, '');
    plan = fomodPlan(paths, plan.fomod, xml);
  }
  if (plan.unsure || (facts.data && paths.some(path => /\.dll$/i.test(path)))) plan = planIt(paths, asked, {...facts, words: await wordsIn(stage, paths)}, there, choice);
  if (plan.refuse || plan.unsure) throw new Error(plan.refuse || 'Ghost VR can’t tell which loader it needs');
  if (plan.choose) throw new Error(`There are several in it: ${plan.choose.map(one => one.name).slice(0, 6).join(', ')}. Pick one on the mod’s page`);
  return plan;
}

/** Takes a mod out of a game: job.detail {nexus: {id, gid, name}, file?}, one of its files or all of them. */
export async function removeNexusMod(job, game, report) {
  const here = installInfo(game), {nexus: {gid, id}, file} = job.detail;
  if (here?.kind !== 'pc' || !here.path) return;
  report('remove', 0.1);
  const where = places(here);
  releaseMods(here.path, where.tile);
  const state = readList(here.path), plugins = state.mods.flatMap(one => one.plugins || []);
  for (const mod of state.mods.filter(one => !one.loader && one.id === id && one.gid === gid && (!file || one.file === file.id)).reverse()) takeOut(where, state, here, mod);
  finishUp(where, state, here, nexusGame(game), plugins);
  note(`nexus mod: ${id} out of ${game.k}`);
  report('remove', 1);
}

/** Something of Ghost VR's own among a game's files (upscaling.js), kept in the same list: `act` gets what it needs to put files
 * in and take them out, then the list and the tile are saved as they are, also when it stopped halfway. */
export async function inMods(game, act) {
  const here = installInfo(game);
  if (here?.kind !== 'pc' || !here.path) throw new Error(`Add ${game.n} to this console first`);
  const where = places(here);
  releaseMods(here.path, where.tile);
  const state = readList(here.path);
  try {
    return await act({here, state, spelled: speller(here.path), overridesOf,
      entry: more => ({n: nextOf(state), put: [], overrides: [], ...more}),
      putIn: (mod, one) => putIn(where, state, here, mod, one), takeOut: mod => takeOut(where, state, here, mod)});
  } finally {
    saveList(here.path, state);
    settle(where, state);
  }
}

/** Every mod out of a game whose folder is the player's own and stays (jobs.js, before Remove puts the rest back). */
export function removeNexusMods(game) {
  const here = installInfo(game);
  if (here?.kind !== 'pc' || !here.path) return;
  const where = places(here);
  releaseMods(here.path, where.tile);
  const state = readList(here.path);
  for (const mod of [...state.mods].reverse()) takeOut(where, state, here, mod);
  saveList(here.path, state);
}

/** The file to offer instead of one that's in: a newer version of it, or the mod's only main file when its page has the old one
 * no more. Null when there's none. */
export function newerFile(had, files) {
  if (!had || !files?.length) return null;
  const same = files.filter(file => file.id !== had.id && plainName(file) === plainName(had) && file.date > (had.date || 0)).sort((a, b) => b.date - a.date)[0];
  const main = files.filter(file => file.kind === 0);
  return same || (!files.some(file => file.id === had.id) && main.length === 1 && main[0].date > (had.date || 0) ? main[0] : null);
}
