// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A PC game's own Home tile. Each tile is the one shell title (app/kit shell.zip) with the game's
// param.json, art and entry.ini, and its own copy of the shared runtime's Wine: the console's drives
// have no hard links, so a tile costs about 414 MB. ShadowMount registers the folder: it takes only
// PPSA, CUSA, LAPY and FAKE title IDs, so tiles are FAKE79000 to FAKE79999, and its API is plain
// HTTP on 127.0.0.1:10101.
//   publish: entry, art, shell, Wine, art into sce_sys, param.json, allow-list, registration.
//   remove:  drop ShadowMount's manual source so it can't find the folder again, move the folder to
//            the trash, take the title out of the console's inventory, then delete, last the
//            allow-list line. Saves stay: they live in the Wine prefix, which the game's next tile takes
//            back (keepPrefix, takeKeptPrefix).
import {Archives, Downloads, FileSystem, Http, Platform} from '@ps5-react/core';
import {coverOf, loadHero} from '../art.js';
import {typeOf} from '../theme.js';
import {DATA_DIR, note, prefs} from './state.js';
import {makeEntry, entryIni, paramJson, withSteamOnline, gameData, programHome, addonFor, addonLines, OLD_WINEDEBUG, WINEDEBUG, OVERRIDES_ADDED, SETTINGS_ADDED, RUNTIME, runtimeFor, VENTURE, VENTURE_EXE,
  DXVK_CONF, DXVK_ENV, OLD_DXVK_ENV, QUEST_RATE, OLD_QUEST_RATE, REFW_CAP} from './entry.js';
import {tool} from './engine.js';
import {extendedGame, helperProgram, scanFolder} from './detect.js';
import {gameBySteam, gameByKey} from '../catalog/index.js';
import {UEVR_BASE, UEVR_PROFILE, UEVR_WHOSE, nextConfig, uevrPack, withTopSettings, withoutTopSettings} from './uevr.js';
import {needSpace} from './drives.js';
import {STREAM_ENV, streams, streamingGames} from './remote.js';
import {pictureScale, withPictureScale, withVentureNames} from './picture.js';
import {handOffset, handTurn, withHandOffset, withHandTurn} from './handangle.js';
import {pictureWidth, withPictureWidth} from './picturewidth.js';
import {refreshTextures, withPlayersTextures} from './textures.js';
import {upscalingOf} from './upscalerstate.js';
import {eyesInTurns, turboOnce} from './vrset.js';
import {devicesIn} from './unityvr.js';
import {syncEyes} from './eyes.js';
import {syncFirstPerson} from './firstperson.js';
import {syncGraphics, unrealLinesOf} from './graphics.js';
import RELEASE from './runtimes.json';
import {directCalls, isOnline, sweepOnline} from './steamonline.js';
import {lastRunEnd, lastRunFacts} from './reports.js';
import {cleanArgs} from './launchfile.js';
import {refreshQuestStorage} from './queststorage.js';
import {subscribeMeta} from './meta.js';

const ON_CONSOLE = Platform.OS === 'ps5';
export const HOMEBREW = ON_CONSOLE ? '/data/homebrew' : `${DATA_DIR}/homebrew`;
export const GAMES = `${DATA_DIR}/games`;
const RUNTIMES = `${DATA_DIR}/runtime`;
const ALLOW_LIST = `${DATA_DIR}/title-rule/allow-list`;
const TRASH = `${DATA_DIR}/trash`;
// prospero-win's Wine prefixes, one per profile (a tile's profile is its number in lower case).
const PREFIXES = '/data/prospero-win/prefixes';
const SHELL = '/app0/data/kit/shell.zip';
const SHADOWMOUNT = 'http://127.0.0.1:10101';
const FIRST = 79000;
const LAST = 79999;
const SCAN_WAIT_MS = 20000;

const titleOf = number => `FAKE${number}`;
const later = ms => new Promise(resolve => { setTimeout(resolve, ms); });
const names = path => { try { return FileSystem.readDir(path).map(entry => entry.name); } catch { return []; } };

// --- ShadowMountPlus -----------------------------------------------------------------------------

// A PC game's Home tile comes from ShadowMount+ (MANUAL: a requirement). When it isn't running the player only got
// "Http.request: Could not connect to server" and an install that never finished (Half-Life: Alyx 412).
export const SHADOWMOUNT_DOWN = 'ShadowMount+ isn’t running, and Ghost VR makes each PC game’s Home tile through it. '
  + 'Load ShadowMount+ from Payload Manager, then try again.';
async function shadowMount(route, body = {}) {
  let response;
  try {
    response = await Http.request(`${SHADOWMOUNT}${route}`, {method: 'POST', body: JSON.stringify(body),
      headers: {'Content-Type': 'application/json'}, maxBytes: 1024 * 1024});
  } catch (error) {
    if (/connect|refused|reset/i.test(error?.message || '')) throw new Error(SHADOWMOUNT_DOWN);
    throw error;
  }
  return response.json();
}

/** absent, pending, ready or collision, as Playden reads ShadowMount's list. */
export async function registration(title) {
  const list = await shadowMount('/api/v1/games');
  if (list.status !== 0 || !Array.isArray(list.games)) throw new Error('ShadowMount gave no game list');
  const source = `${HOMEBREW}/${title}`;
  const rows = list.games.filter(game => game.title_id === title);
  if (rows.length > 1) return 'collision';
  const row = rows[0];
  if (!row) return 'absent';
  // A removed title's row stays behind; with no source left it counts as gone.
  if (!row.managed && row.path === source && row.source_type === 'folder' && !row.installed && !row.mounted &&
      !row.source_available) return 'absent';
  // Our own folder is ours however ShadowMount came to list it: its folder scan often installs a new
  // manual entry a second time and drops the manual mark (LESSONS, first console batch), and calling
  // that a collision stopped every reinstall of the game (report 70, "Another title already uses
  // FAKE79002" for Blade and Sorcery's own tile; FAKE79000 the same in that log).
  if (row.path !== source) return 'collision';
  return row.installed && row.source_available && row.source_type === 'folder' ? 'ready' : 'pending';
}

export async function register(title) {
  const state = await registration(title);
  if (state === 'collision') throw new Error(`Another title already uses ${title}`);
  if (state !== 'absent') return state;
  const added = await shadowMount('/api/v1/manual/add', {path: `${HOMEBREW}/${title}`});
  if (added.status !== 0) throw new Error(`ShadowMount refused the tile (${added.status})`);
  await shadowMount('/api/v1/scan').catch(() => null);   // it rescans by itself anyway
  const end = Date.now() + SCAN_WAIT_MS;
  while (Date.now() < end) {
    await later(1000);
    if ((await registration(title)) === 'ready') return 'ready';
  }
  return 'pending';
}

// --- title IDs -----------------------------------------------------------------------------------

/** A tile number nothing uses: no folder of ours or the console's, and no row in ShadowMount's list,
 * which keeps rows for titles whose folders are gone or elsewhere (report 70: "Another title already
 * uses FAKE79002" on a new install, where only the folders had been checked). Nor a number whose Wine
 * prefix is still there: a tile's prefix is named after it and outlives Remove (the game's saves are in
 * it), and the shell only sets a prefix up when there is none, so a new game would start in the old
 * one's registry and files (11-08: a Quest game reusing FAKE79004 got a prefix without PS5XR). */
async function freeTitle() {
  const taken = new Set([...names(GAMES), ...names(HOMEBREW), ...names('/user/app'),
    ...names(PREFIXES).filter(name => /^fake79\d{3}$/.test(name)).map(name => name.toUpperCase())]);
  try {
    const list = await shadowMount('/api/v1/games');
    for (const row of Array.isArray(list?.games) ? list.games : []) if (row?.title_id) taken.add(row.title_id);
  } catch (error) {
    note(`tile number: ShadowMount's list unread (${error?.message || error}), folders only`);
  }
  for (let number = FIRST; number <= LAST; number += 1) if (!taken.has(titleOf(number))) return titleOf(number);
  throw new Error('Every Ghost VR tile number is in use');
}

export const gameTitles = () => names(GAMES).filter(name => /^FAKE79\d{3}$/.test(name));

// --- saves over a Remove -------------------------------------------------------------------------
// Most PC games keep their saves in Windows's user folders (Narcosis in AppData/LocalLow/Honor Code, Stray in
// AppData/Local/Hk_project), the Steam emulator its own in Program Files (x86)/Steam/userdata, Unity games often in
// the registry: all in the tile's prefix. Remove leaves the prefix, but freeTitle never hands its number out again,
// so the same game installed again got a new number and an empty prefix (w10, 12-21: TMNT's save gone after a
// Remove and a new install to move it from a USB drive). A Remove now writes which game the prefix was, and the
// game's next new tile takes it back, before anything of Ghost VR's goes into its own.

/** Written into a tile's own prefix at Remove: {key, name, tile, removed}, and {taken_by, taken} once a tile took it. */
export const PREFIX_GAME = 'ghostvr-game.json';
const SAVE_ROOTS = ['AppData/Local', 'AppData/LocalLow', 'AppData/Roaming', 'Documents', 'Saved Games'];
const NOT_SAVES = new Set(['Microsoft', 'Temp', 'openvr', 'UnrealVRMod', 'My Music', 'My Pictures', 'My Videos', 'Downloads']);

/** The folders in a prefix where a game can have left its saves, for the log: AppData/LocalLow/Honor Code, Steam userdata 366870. */
export function savesIn(prefix) {
  const user = `${prefix}/drive_c/users/prospero`;
  const found = SAVE_ROOTS.flatMap(root => names(`${user}/${root}`).filter(name => !NOT_SAVES.has(name)).map(name => `${root}/${name}`));
  for (const app of names(`${prefix}/drive_c/Program Files (x86)/Steam/userdata/0`)) found.push(`Steam userdata ${app}`);
  return found.length > 8 ? [...found.slice(0, 8), `${found.length - 8} more`] : found;
}

/** At Remove, before the tile's files go: its own prefix (not a shared one such as re7's) says which game it was. */
export function keepPrefix(title) {
  const entry = textOf(`${GAMES}/${title}/entry.ini`);
  const value = key => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(entry)?.[1]?.trim() || '';
  const profile = value('profile') || title.toLowerCase();
  const record = readJson(`${GAMES}/${title}/game.json`) || {};
  const name = record.name || value('name') || title;
  const prefix = `${PREFIXES}/${profile}`;
  if (profile !== title.toLowerCase()) return note(`remove ${title} (${name}): its prefix ${profile} is the game's by name and stays its own`);
  if (!FileSystem.exists(prefix)) return note(`remove ${title} (${name}): no prefix (never started)`);
  if (!record.key) return note(`remove ${title} (${name}): prefix ${profile} kept, without the game's key (no game.json)`);
  try {
    FileSystem.writeFile(`${prefix}/${PREFIX_GAME}`, `${JSON.stringify({key: record.key, name, tile: title, removed: new Date().toISOString()})}\n`, {sync: true});
  } catch (error) {
    return note(`remove ${title} (${name}): prefix ${profile} kept, its game not written: ${error?.message || error}`);
  }
  const saves = savesIn(prefix);
  note(`remove ${title} (${name}): prefix ${profile} kept for the game's next install (${saves.length ? saves.join(', ') : 'nothing in its Windows folders'})`);
}

/** A new tile of a game takes the prefix its last Remove kept (keepPrefix): the newest, renamed to the tile's own
 * profile, so the game finds its saves and settings where it left them. Its name if one was taken. */
export function takeKeptPrefix(title, game) {
  const own = title.toLowerCase();
  const target = `${PREFIXES}/${own}`;
  const profile = /^profile[ \t]*=[ \t]*(.*)$/m.exec(textOf(`${GAMES}/${title}/entry.ini`))?.[1]?.trim() || own;
  if (profile !== own || FileSystem.exists(target)) return null;
  const inUse = new Set(gameTitles().map(name => name.toLowerCase()));
  const kept = names(PREFIXES).filter(name => /^fake79\d{3}$/.test(name) && name !== own && !inUse.has(name))
    .map(name => ({name, mark: readJson(`${PREFIXES}/${name}/${PREFIX_GAME}`)}));
  const its = kept.filter(({mark}) => mark?.key === game.k).sort((a, b) => String(b.mark.removed).localeCompare(String(a.mark.removed)));
  if (!its.length) {
    // what a lost save would need answered: prefixes a Remove left before this version don't say whose they were
    const unknown = kept.filter(({mark}) => !mark?.key).map(({name}) => name);
    if (unknown.length) note(`saves: ${title} (${game.n}) starts a new prefix; prefixes of removed games that don't say which game: ${unknown.slice(0, 12).join(', ')}`);
    return null;
  }
  const [{name, mark}] = its;
  try {
    FileSystem.rename(`${PREFIXES}/${name}`, target);
  } catch (error) {
    note(`saves: ${title} (${game.n}) starts a new prefix, ${name} (removed ${String(mark.removed).slice(0, 10)}) didn't move: ${error?.message || error}`);
    return null;
  }
  try {
    FileSystem.writeFile(`${target}/${PREFIX_GAME}`, `${JSON.stringify({...mark, taken_by: title, taken: new Date().toISOString()})}\n`, {sync: true});
  } catch { /* the move is what counts */ }
  const saves = savesIn(target);
  note(`saves: ${title} (${game.n}) takes prefix ${name}, the game's since its Remove on ${String(mark.removed).slice(0, 10)} (${saves.length ? saves.join(', ') : 'nothing in its Windows folders'})`);
  return name;
}

// --- publish -------------------------------------------------------------------------------------

const textOf = path => { try { return FileSystem.readFile(path); } catch { return ''; } };

/** The picture at `url`, kept beside the address it came from: a re-add can be a different game. */
async function fetchArt(url, destination) {
  const source = `${destination}.url`;
  if (url && FileSystem.exists(destination) && textOf(source) === url) return destination;
  if (FileSystem.exists(destination)) FileSystem.remove(destination);
  if (FileSystem.exists(source)) FileSystem.remove(source);
  if (!url) return '';
  try {
    await Downloads.enqueue({url, destination, rejectHtml: true}).done;
    FileSystem.writeFile(source, url);
    return destination;
  } catch (error) {
    note(`tile art ${url}: ${error.message}`);
    return '';
  }
}

// On 14.23 what gv-tool wrote (a tile's art, a runtime fix) is a payload's, and the app may not chmod it (EPERM,
// tests/fw1423); gv-tool leaves its own 0777, so one already open to everyone is done.
function openUp(path) {
  try {
    FileSystem.chmod(path, 0o777);
  } catch (error) {
    if ((FileSystem.stat(path)?.mode & 0o777) !== 0o777) throw error;
  }
}

/** Every file and folder under `folder` open to every user and executable (see OPEN_MARK); the count. */
function openTree(folder) {
  let count = 0;
  openUp(folder);
  for (const entry of FileSystem.readDir(folder)) {
    const path = `${folder}/${entry.name}`;
    if (entry.isDirectory) count += openTree(path);
    else { openUp(path); count++; }
  }
  return count;
}

/** Runtimes whose files aren't open to the games yet, opened (once each: the mark). */
export function openRuntimes() {
  const done = [];
  for (const name of names(RUNTIMES).filter(name => !name.includes('.'))) {
    const root = `${RUNTIMES}/${name}`;
    if (!FileSystem.exists(`${root}/win`) || FileSystem.exists(`${root}/${OPEN_MARK}`)) continue;
    const count = openTree(root);
    FileSystem.writeFile(`${root}/${OPEN_MARK}`, String(count), {sync: true});
    done.push(`${name} (${count})`);
  }
  if (done.length) note(`runtime files opened to the games: ${done.join(', ')}`);
  return done;
}

/** The mods' downloads (install.js), writable for the app again when they aren't: Ghost VR ran as another user before a
 * firmware update, or an older one made the folder 0755, and only a payload may open another user's folder. RESIDENT EVIL 7
 * on 14.23 (12-28): "fs.mkdir /data/ghostvr/mods/REFramework-nightly/...: Permission denied", and no mod could be added. */
export async function openMods() {
  const mods = `${DATA_DIR}/mods`;
  const shut = path => { const mode = FileSystem.stat(path)?.mode; return mode !== undefined && (mode & 0o777) !== 0o777; };
  if (!FileSystem.exists(mods)) return 0;
  const inside = names(mods).map(name => `${mods}/${name}`).filter(path => FileSystem.stat(path)?.isDirectory !== false);
  if (![mods, ...inside].some(shut)) return 0;
  const {opened = 0} = await tool('open', {path: mods});
  if (opened) note(`mods folder opened: ${opened}`);
  return opened;
}

/** The folders the app makes that a game's tile writes in, opened to every user; the ones it opened. Ghost VR made
 * them 0755 before PS5 React made new folders 0777 (shared_files.hpp), and on 14.23 nobody is root for the others:
 * a tile that isn't the app's user couldn't write its logs, shader cache, prefix or marks there, and gv-tool
 * couldn't lay a file in them (tests/fw1423). TGOVR's folder is in here too: made by the app first (a game's settings),
 * TGOVR couldn't make its log or anything else in it (issue 20). A folder the app doesn't own stays as it is. */
export function openSharedFolders() {
  const opened = [];
  const open = path => {
    const mode = FileSystem.stat(path)?.mode;
    if (mode === undefined || (mode & 0o777) === 0o777) return;
    try {
      FileSystem.chmod(path, 0o777);
      opened.push(path);
    } catch { /* not the app's */ }
  };
  // a folder and the ones between it and `top`
  const down = (top, rel) => {
    let path = top;
    for (const part of rel.split('/')) open(path = `${path}/${part}`);
  };
  for (const folder of [DATA_DIR, GAMES, '/data/prospero-win', '/data/prospero-win/logs', '/data/prospero-win/cache', PREFIXES]) open(folder);
  for (const folder of ['', '/titles', '/mods', '/profiles']) open(`/data/tgovr${folder}`);
  for (const title of names('/data/tgovr/titles')) open(`/data/tgovr/titles/${title}`);
  for (const title of names(GAMES)) down(GAMES, `${title}/art`);
  for (const name of names(PREFIXES).filter(item => !item.includes('.'))) {
    const prefix = `${PREFIXES}/${name}`;
    open(prefix);
    for (const rel of [PREFIX_SYSTEM32, `${OPENVR_RUNTIME}/bin`, OPENVR_PATHS]) down(prefix, rel);
  }
  if (opened.length) note(`folders opened to the games: ${opened.length} (${opened.slice(0, 6).join(', ')}${opened.length > 6 ? ', ...' : ''})`);
  return opened;
}

// A title's files open to every user, as the console's services need them. gv-tool leaves win/ so.
function openToAll(folder) {
  openUp(folder);
  for (const entry of FileSystem.readDir(folder)) {
    if (entry.name === 'win') continue;
    const path = `${folder}/${entry.name}`;
    if (entry.isDirectory) openToAll(path);
    else if (entry.name.startsWith('.ps5-react')) FileSystem.remove(path);   // the unpacker's receipts
    else openUp(path);
  }
}

/** The tile an install of this game left without its record: Ghost VR closed while it waited for Home to show the
 * tile, which starting the game from there does (The Thrill of the Fight 2, console 12-28). The tile worked, the app
 * didn't list the game, and adding it again made a second tile. Null when there is none. */
export function unfinishedTile(game) {
  return gameTitles().find(title => !FileSystem.exists(`${GAMES}/${title}/game.json`)
    && /^name[ \t]*=[ \t]*(.*)$/m.exec(textOf(`${GAMES}/${title}/entry.ini`))?.[1].trim() === game.n) || null;
}

/** Makes or refreshes the game's tile; resolves with its title ID. A new tile that fails leaves nothing behind. A game
 * counts as installed once game.json is there: written before Home shows the tile, as the app can close from then on. */
export async function publishTile(game, record, progress) {
  const title = record.tile || unfinishedTile(game) || await freeTitle();
  try {
    await buildTile(game, record, title, progress);
    try {
      listTilesInIndex([title]);
    } catch (error) {
      note(`profiles.lst: ${error?.message || error}`);
    }
    return title;
  } catch (error) {
    if (!record.tile) {
      for (const path of [`${GAMES}/${title}`, `${HOMEBREW}/${title}`]) await tool('rmtree', {path}).catch(() => null);
      await tool('allow', {list: ALLOW_LIST, titles: gameTitles().join(' ')}).catch(() => null);
    }
    throw error;
  }
}

function mergeInto(from, to) {
  FileSystem.mkdir(to, {recursive: true});
  for (const entry of FileSystem.readDir(from)) {
    const source = `${from}/${entry.name}`, target = `${to}/${entry.name}`;
    if (entry.isDirectory && FileSystem.exists(target)) mergeInto(source, target);
    else FileSystem.rename(source, target);
  }
}

// Fixes made after the runtime parts on the release, laid over what players already have as the app
// starts (and before a tile is made), so a fix costs a small file instead of the whole runtime or a game's
// reinstall: PS5XR (kit runtime-fix.zip, engine/build_kit.sh) over each runtime and each tile's own copy of
// it, and our OpenComposite over the copy install.js put in each OpenVR game's folder. FIX names the level;
// a folder's mark says which it has.
const FIX = '1.5.5-1';
const FIX_ZIP = '/app0/data/kit/runtime-fix.zip';
// The fix zip's ntdll/<size>/ntdll.prx replaces a runtime's ntdll.prx of exactly that many bytes (the one
// a release shipped), so a build it wasn't made from is never touched (pc/vrtitle/patch_ntdll_unregister.py).
const NTDLL = 'win/wine/lib/wine/x86_64-unix';
// A runtime the unpacker wrote has every file 0666 (PS5 React's archives.cpp), and a title can't load a
// module without an execute bit: 0.9.10's shared Wine then failed every PC game on such a console with
// `load_prx failed due to 0xd` / rtld's "mount flag / attribute error" (reports 133-156). The mark says
// a runtime's files are open to the games.
const OPEN_MARK = '.ghostvr-open';
const OC_ZIP = '/app0/data/kit/opencomposite.zip';
const OC32_ZIP = '/app0/data/kit/opencomposite32.zip';
// install.js keeps a game file our own replaced under this name
const ORIGINAL = '.ghostvr-orig';
const UEVR_LOADER_ZIP = '/app0/data/kit/uevr-loader.zip';
const REFW_ZIP = '/app0/data/kit/refw-settings.zip';
// our own UEVR scripts, a folder per game (pc/uevr, uevrpacks.json `kit`)
// The Quest runtime's shim (quest/jitmap/ghostvr_jitmap.dll), newer than the one in Venture's download
const QUEST_FIX_ZIP = '/app0/data/kit/quest-fix.zip';
const UEVR_SCRIPTS_ZIP = '/app0/data/kit/uevr-scripts.zip';
const REFW_SETTINGS = 'reframework/autorun/ps5vr_settings.lua';
const REFW_PLUGIN = 'gvr_window.dll'; // REFramework's menu in the headset (pc/refw/gvr_window.c, install.js REFW_PLUGIN)
const UEVR_DIR = /(^|\/)uevr$/;
const FIX_MARK = '.ghostvr-fix';
const OPENVR_DLL = /(^|\/)openvr_api\.dll$/i;
// Unreal 4.10's OpenVR 0.9.11 folder: OpenComposite answers that SDK's interface versions when its ini says so (536)
export const OPENVR_0911 = /(^|\/)OpenVRv0\.9\.11(\/|$)/i;

/** Adds `openvr0911 = on` to an opencomposite.ini that lacks it; true when it wrote. */
/** A DLL's machine type is 32-bit x86. Unreadable counts as no. */
export async function is32Bit(path) {
  try { return (await tool('api', {path})).machine === 0x14c; } catch { return false; }
}

/** A program of the game's folder is a .NET one (it imports mscoree.dll), which the kit's Wine can't start: it has no
 * Mono (VRChat 705, "Wine Mono is not installed"). true or false; null when it couldn't be read, or gv-tool is older
 * than the check. */
export async function dotnetProgram(dir, exe) {
  try {
    const api = await tool('api', {path: `${dir}/${exe}`});
    return api && typeof api.dotnet === 'boolean' ? api.dotnet : null;
  } catch { return null; }
}

const listDir = path => { try { return FileSystem.readDir(path) || []; } catch { return []; } };

/** The 32-bit openvr_api.dll files an older app left in an OpenVR game (no 32-bit OpenComposite before
 * 1.0.21: Home Sweet Home 515, Qantas VR 394): each is kept as the original and recorded in game.json, so
 * the 32-bit OpenComposite goes in its place and an uninstall puts it back. Returns their paths. */
export async function openVr32Left(title, scan = dir => scanFolder(dir, listDir)) {
  const file = `${GAMES}/${title}/game.json`;
  const record = readJson(file);
  if (!record?.dir || !OPENVR_METHODS.has(record.method)) return [];
  const files = record.files || [];
  const found = [];
  for (const dir of (await scan(record.dir)).openvr) {
    const rel = dir ? `${dir}/openvr_api.dll` : 'openvr_api.dll';
    const path = `${record.dir}/${rel}`;
    if (files.some(entry => entry.path === rel) || !await is32Bit(path)) continue;
    if (!FileSystem.exists(`${path}${ORIGINAL}`)) FileSystem.rename(path, `${path}${ORIGINAL}`);
    files.push({path: rel, original: true});
    const ini = dir ? `${dir}/opencomposite.ini` : 'opencomposite.ini';
    if (!FileSystem.exists(`${record.dir}/${ini}`)) {
      FileSystem.writeFile(`${record.dir}/${ini}`, `${['haptics = on', ...(gameData(record.key)?.opencomposite || [])].join('\n')}\n`, {sync: true});
      files.push({path: ini, original: false});
    }
    found.push(rel);
  }
  if (found.length) FileSystem.writeFile(file, `${JSON.stringify({...record, files})}\n`, {sync: true});
  return found;
}

export function markOpenVr0911(ini) {
  const text = textOf(ini);
  if (/^openvr0911[ \t]*=/m.test(text)) return false;
  FileSystem.writeFile(ini, `${text}${text && !text.endsWith('\n') ? '\n' : ''}openvr0911 = on\n`, {sync: true});
  return true;
}

const readJson = path => { try { return JSON.parse(FileSystem.readFile(path)); } catch { return null; } };

/** The cache's unpacked kits from an earlier fix level (each is named <part>-<level>): the runtime fix alone is about
 * 10 MB a level and nothing took them away. Showcase thumbnails (clips) and anything not named so stay. */
export const staleStages = (names, fix = FIX) => names.filter(name => /-\d+\.\d+\.\d+-\d+$/.test(name) && !name.endsWith(`-${fix}`));

/** Removes the cache's stale unpacked kits; their names. */
export function pruneStages() {
  const stale = staleStages(names(`${DATA_DIR}/cache`));
  for (const name of stale) {
    try {
      FileSystem.removeTree(`${DATA_DIR}/cache/${name}`);
    } catch (error) {
      note(`cache: ${name}: ${error?.message || error}`);
    }
  }
  if (stale.length) note(`cache: took away ${stale.join(', ')} (earlier fix levels)`);
  return stale;
}

/** The kit zip unpacked once into the cache. */
async function staged(zip, name, maxBytes = 64 * 1024 * 1024) {
  const stage = `${DATA_DIR}/cache/${name}-${FIX}`;
  if (!FileSystem.exists(stage) || !names(stage).some(entry => !entry.startsWith('.'))) {
    if (FileSystem.exists(stage)) FileSystem.removeTree(stage);
    FileSystem.mkdir(`${DATA_DIR}/cache`, {recursive: true});
    await Archives.extract({sources: [zip], destination: stage, maxBytes}).done;
    // The unpacker's receipts would be copied along into a game's folder.
    for (const entry of names(stage)) if (entry.startsWith('.ps5-react')) FileSystem.remove(`${stage}/${entry}`);
  }
  return stage;
}

// Stream from PC (remote/client): the "Ghost VR Stream from PC" title, PPSA99492, ships in the kit (sfpc.zip,
// the whole title folder) and goes to /data/homebrew the first time its Settings row is used, or when this
// app carries a newer one (SFPC names the level, the folder's mark says which it has). ShadowMount lists it
// like a tile so the console can start it; the app doesn't put it on its own Home.
export const SFPC_TITLE = 'PPSA99492';
const SFPC = '0.9.17-4';
const SFPC_ZIP = '/app0/data/kit/sfpc.zip';
const SFPC_MARK = '.ghostvr-sfpc';

/** Puts the Stream from PC title in place and has ShadowMount list it; 'ready', 'pending' or 'preview'. */
export async function installStreamFromPc() {
  if (!ON_CONSOLE) return 'preview';
  const dir = `${HOMEBREW}/${SFPC_TITLE}`;
  if (textOf(`${dir}/${SFPC_MARK}`).trim() !== SFPC || !FileSystem.exists(`${dir}/eboot.bin`)) {
    if (!FileSystem.exists(SFPC_ZIP)) throw new Error('This app has no Stream from PC title in it');
    const stage = await staged(SFPC_ZIP, `sfpc-${SFPC}`, 160 * 1024 * 1024);
    FileSystem.mkdir(dir, {recursive: true});
    await tool('copy', {from: stage, to: dir});   // gv-tool copies a folder into a folder
    FileSystem.writeFile(`${dir}/${SFPC_MARK}`, SFPC, {sync: true});
    note(`stream from pc: title ${SFPC} placed`);
  }
  return register(SFPC_TITLE);
}

// Stream to headset's capture helper (remote/capture, gv-capture.elf): a game can't run Avcap2 itself, so it
// asks Payload Manager to start the helper, and Payload Manager starts only what sits in its own folder. The
// fix zip carries it (capture/); it goes there, with the meta.json Payload Manager's own upload writes,
// whenever a tile streams and the copy there isn't this fix's. A newer one replaces a running helper's file
// only; the helper ends by itself a minute after the last game.
export const CAPTURE_DIR = '/data/pldmgr/payloads/local/gv-capture';
const CAPTURE_ELF = 'gv-capture.elf';
export async function placeCaptureHelper(root = '', stageOf = () => (FileSystem.exists(FIX_ZIP) ? staged(FIX_ZIP, 'runtime-fix') : null)) {
  if (!streamingGames().length) return false;
  const dir = `${root}${CAPTURE_DIR}`;
  const mark = `${dir}/${FIX_MARK}`;
  if (FileSystem.exists(`${dir}/${CAPTURE_ELF}`) && FileSystem.exists(mark) && FileSystem.readFile(mark).trim() === FIX) return false;
  if (!FileSystem.exists(`${root}/data/pldmgr/payloads`)) {
    note('stream: no Payload Manager on this console, so a streaming game can\'t start its capture helper');
    return false;
  }
  const stage = await stageOf();
  if (!stage || !FileSystem.exists(`${stage}/capture/${CAPTURE_ELF}`)) return false;
  FileSystem.mkdir(dir, {recursive: true});
  await tool('copy', {from: `${stage}/capture`, to: dir});   // gv-tool copies a folder into a folder
  if (!FileSystem.exists(`${dir}/meta.json`)) {
    const at = new Date().toISOString().replace(/\.\d+Z$/, '+0000');
    FileSystem.writeFile(`${dir}/meta.json`, `${JSON.stringify({schema: 2, kind: 'local', filename: CAPTURE_ELF, installed_at: at,
      origin: 'web_upload', origin_detail: 'Ghost VR'}, null, 2)}\n`, {sync: true});
  }
  FileSystem.writeFile(mark, FIX, {sync: true});
  note(`stream: capture helper ${FIX} placed for Payload Manager`);
  return true;
}

/** The fix's ntdll folder for the shipped ntdll.prx in `folder` (a runtime or a tile's copy), by its size;
 * null when the file there is no build the fix was made from (or already the patched one). */
export function ntdllFor(stage, folder) {
  return unixFixFor(stage, folder, 'ntdll');
}

/** The Wine Unix modules the fix can replace: ntdll's thread table fix, winebus with the special controllers
 * (pc/winebus), wineserver that lets go of mapped files (pc/wineserver, Koikatsu 354), wineps5 with the
 * microphone (pc/wineps5, Waltz of the Wizard 330), wowprospero, which runs 32-bit games' code, with the prefixes a
 * processor ignores (pc/wowprospero, Alien: Isolation 760). */
export const UNIX_FIXES = ['ntdll', 'winebus', 'wineserver', 'wineps5', 'wowprospero'];

/** The Wine PE modules the fix can replace, each only in the build it was made from: winedmo.dll on FFmpeg (pc/winedmo:
 * the kit's winedmo has no Unix half, so every Media Foundation movie failed and Space Channel 5 456 froze on its
 * tutorial video) and ntdll with patch 1900 (pc/wine-kit: the hosted driver threads get their TLS, so REFramework's
 * dinput8 runs on kit028; it read its TLS through a NULL vector on the gamepad driver thread on every kit since 0985).
 * Built for kit028 (the 12-11 choice: no kit036 yet); a full strip of the build without our patch gives the kit's own
 * ntdll.dll but its timestamp, checksum and build id. user32 with 1901 is not here: the kit's user32 comes from another
 * Wine build (a million bytes differ even stripped), so ours is held for a console run. The Visual C++ runtimes with
 * 1902 (task groups and tasks, which were stubs: Fallout 4 VR 587 ended at New Game on msvcr110's
 * _AsyncTaskCollection) export everything the kit's do; tests/pc/winetasks compares them with Microsoft's. */
const CRT_FIXES = ['msvcr100', 'msvcr110', 'msvcr120', 'concrt140', 'msvcp110', 'msvcp120', 'msvcp140'].map(name => `${name}.dll`);
// Wine's media sources with winedmo: one that asks for the stream that waits (pc/winedmo/srcsnk). The kit's own took
// what came and kept it, and a sound track that ends before its picture had the rest of the film decoded into memory
// (Arcade Paradise 653). The same three files in every kit.
const MEDIA_SOURCES = ['mfmp4srcsnk', 'mfasfsrcsnk', 'mfsrcsnk'].map(name => ['x86_64-windows', `${name}.dll`]);
// Wine's audio resampler (pc/winedmo/dmo): 48 kHz sound keeps its times, or a movie with it fails (Tin Can VR 624). 64-bit,
// as winedmo.dll is.
// Wine's video decoders without Direct3D for a program that calls them itself (pc/wine-kit/patch_d3d_manager.py): its
// pictures stay in memory, as a decoder's without a graphics card's help on a PC. Handed out in D3D11 textures, a staging
// copy of one failed in DXVK and Unreal 5's Electra player died with its movie (G-Rebels 686). Media Foundation's own
// players keep the textures, which D3D12 games need. 64-bit, every kit's (engine/build_kit.sh makes them).
const DECODERS = [['x86_64-windows', 'winegstreamer.dll']];
export const PE_FIXES = [['x86_64-windows', 'winedmo.dll'], ['x86_64-windows', 'resampledmo.dll'], ...MEDIA_SOURCES, ...DECODERS, ...['x86_64-windows', 'i386-windows'].flatMap(arch => ['ntdll.dll', ...CRT_FIXES].map(name => [arch, name]))];
const PE_DIR = 'win/wine/lib/wine';

/** stage/pe/<arch>/<name>/<size>/<name> for the runtime whose own <arch>/<name> has that size, else null. Our own
 * earlier builds get the same file as the kit's: same.txt beside the sizes has "<their size> <the kit's size>" lines. */
export function peFixFor(stage, folder, arch, name) {
  const size = FileSystem.stat(`${folder}/${PE_DIR}/${arch}/${name}`)?.size;
  if (!size) return null;
  const home = `${stage}/pe/${arch}/${name}`;
  const same = textOf(`${home}/same.txt`).split('\n').map(line => line.trim().split(' ')).find(([from]) => from === String(size));
  const from = `${home}/${same?.[1] || size}`;
  return FileSystem.exists(`${from}/${name}`) ? from : null;
}

/** Patches a runtime's own Windows DLLs in place, whichever kit's they are. kernelbase.dll: a program can read its own
 * memory through a handle it opened on itself (engine/gv_ownmem.h): the server asks ptrace, which a PS5 program may
 * not use on itself, and GizmoVR 537 stayed black because it couldn't ask for its own name. The same for writing
 * (engine/gv_ownwrite.h): hook libraries and mod loaders change code with WriteProcessMemory. ntdll.dll: UEVR's and
 * REFramework's code scans no longer walk into the PS5's own modules, which ends the game (engine/gv_unixcall.h,
 * RESIDENT EVIL 7 533). Mesa's libgallium_wgl.dll (win/mesa-zink, which the shell copies into an OpenGL game's prefix
 * at each start): an OpenGL ES 3.2 context may be asked for, its version table stopped at 3.1 (engine/gv_gles32.h,
 * Silent Hill 3 Quest VR 738). Answers the ones patched now; one that can't be is left as it was, with a note. */
const MESA_DIR = 'win/mesa-zink';
const DLL_PATCHES = [['ownmem', 'x86_64-windows', 'kernelbase.dll'], ['ownmem', 'i386-windows', 'kernelbase.dll'],
  ['ownwrite', 'x86_64-windows', 'kernelbase.dll'], ['ownwrite', 'i386-windows', 'kernelbase.dll'],
  ['unixcall', 'x86_64-windows', 'ntdll.dll'],
  ['gles32', 'x86_64-windows', 'libgallium_wgl.dll', MESA_DIR], ['gles32', 'i386-windows', 'libgallium_wgl.dll', MESA_DIR]];
export async function patchDlls(folder) {
  const done = [];
  for (const [verb, arch, name, dir = PE_DIR] of DLL_PATCHES) {
    const path = `${folder}/${dir}/${arch}/${name}`;
    if (!FileSystem.exists(path)) continue;
    try {
      const {patched, code, reason} = await tool(verb, {path});
      if (patched) done.push([arch, name]);
      else if (code !== 1) note(`runtime: ${path}: ${reason}`);
    } catch (error) {
      note(`runtime: ${path}: ${error?.message || error}`);
    }
  }
  return done;
}

/** A Wine Unix module the fix carries only for the builds it was made for (stage/<name>/<size>/<name>.prx,
 * by the size of the one the runtime has); other runtimes keep theirs. */
export function unixFixFor(stage, folder, name) {
  const size = FileSystem.stat(`${folder}/${NTDLL}/${name}.prx`)?.size;
  return size && FileSystem.exists(`${stage}/${name}/${size}/${name}.prx`) ? `${stage}/${name}/${size}` : null;
}

/** The add-ons (RESIDENT EVIL 7's VR Reloaded) the fix has newer files for, of those a runtime has: each folder of the
 * fix's addons/ and where it goes. A tile's start brings the game's own copy up to the runtime's (the shell's
 * tile_addon_setup), so a script that got faster doesn't cost players the runtime again. */
export function addonFixesFor(stage, folder) {
  return names(`${stage}/addons`).filter(name => FileSystem.exists(`${folder}/pcvr/addons/${name}/rules`))
    .map(name => [`${stage}/addons/${name}`, `${folder}/pcvr/addons/${name}`]);
}

/** Runtimes and tiles without this level's PS5XR; games without its OpenComposite (OpenVR), settings
 * script (RE Engine, pc/refw/ps5vr_settings.lua) or UEVR settings (uevr.js withTopSettings). */
function behind() {
  const runtimes = [...names(RUNTIMES).filter(name => !name.includes('.')).map(name => `${RUNTIMES}/${name}`),
    ...gameTitles().map(title => `${HOMEBREW}/${title}`)]
    .filter(folder => FileSystem.exists(`${folder}/win`) && textOf(`${folder}/win/${FIX_MARK}`) !== FIX);
  const games = gameTitles().filter(title => textOf(`${GAMES}/${title}/${FIX_MARK}`) !== FIX).map(title => {
    const record = readJson(`${GAMES}/${title}/game.json`);
    const paths = (record?.files || []).map(file => file.path).filter(path => FileSystem.exists(`${record.dir}/${path}`));
    const dlls = paths.filter(path => OPENVR_DLL.test(path));
    // a level down too (RE2 #115: the program under RESIDENT EVIL 2 DX12/, REFramework beside it)
    const refw = paths.find(path => path === REFW_SETTINGS || path.endsWith(`/${REFW_SETTINGS}`)) || null;
    const uevr = paths.filter(path => UEVR_DIR.test(path)).map(path => path.replace(UEVR_DIR, '').replace(/\/$/, ''));
    // an OpenVR game with no OpenComposite recorded: a 32-bit one an older app left alone (openVr32Left)
    const left32 = !dlls.length && OPENVR_METHODS.has(record?.method);
    return {title, dir: record?.dir, dlls, refw, uevr, left32, own: ownGraphics(title)};
  }).filter(game => game.dlls.length || game.refw || game.uevr.length || game.left32);
  return {runtimes, games};
}

// The game's own graphics settings for a UEVR game instead of its highest (user 11-08: highest for every Unreal game,
// the default): Assetto Corsa Rally 487 set its graphics to low in the game and still ran 22 fps, as our block in
// user_script.txt runs after the game's own settings at every start. A mark in the tile's folder says the player
// picked the game's own; its user_script.txt files then have no block of ours.
const OWN_GRAPHICS = 'graphics-own';
export const ownGraphics = title => Boolean(title) && FileSystem.exists(`${GAMES}/${title}/${OWN_GRAPHICS}`);

/** The folders above each uevr folder Ghost VR placed for a game (its record's files), '' for the game's top. */
export const uevrHomes = record => (record?.files || []).map(file => file.path)
  .filter(path => UEVR_DIR.test(path) && FileSystem.exists(`${record.dir}/${path}`))
  .map(path => path.replace(UEVR_DIR, '').replace(/\/$/, ''));

/** The folder UEVR reads a tile's files from: UnrealVRMod/<program> in its prefix, which the shell fills from the
 * game's uevr-profile only where a file is missing (pc/vrtitle 0001 tile_uevr_profile), so a later change of ours
 * goes there too. null when the tile names no program. */
export function uevrPersistentDir(title) {
  const text = textOf(`${GAMES}/${title}/entry.ini`);
  const value = key => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text)?.[1]?.trim() || '';
  const program = value('exe').split(/[\\/]/).pop().replace(/\.[^.]*$/, '');
  return program ? `${PREFIXES}/${value('profile') || title.toLowerCase()}/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/${program}` : null;
}

/** Writes every UEVR profile's user_script.txt of a tile's game as its choice says, and the copy UEVR reads once the
 * game has started; how many it wrote. */
export function writeUevrScripts(title, record = readJson(`${GAMES}/${title}/game.json`)) {
  const own = ownGraphics(title), upscaling = upscalingOf(title), inTurns = eyesInTurns(title), lines = unrealLinesOf(title);
  const homes = record ? uevrHomes(record) : [];
  const folders = homes.map(home => `${record.dir}/${home ? `${home}/` : ''}${UEVR_PROFILE}`);
  const persistent = homes.length ? uevrPersistentDir(title) : null;
  if (persistent && FileSystem.exists(persistent)) folders.push(persistent);
  for (const folder of folders) {
    FileSystem.mkdir(folder, {recursive: true});
    const file = `${folder}/user_script.txt`;
    const text = FileSystem.exists(file) ? FileSystem.readFile(file) : '';
    FileSystem.writeFile(file, own && !lines.length ? withoutTopSettings(text) : withTopSettings(text, upscaling.on ? upscaling.has?.[0] : '', inTurns, lines, own), {sync: true});
  }
  return folders.length;
}

// PS VR2's Sense controllers have no thumbrest, which UEVR's d-pad needs by default ("Right Thumbrest + Left Joystick";
// PS5XR answers thumbrest touch false): Pacific Drive 489 had no d-pad. UEVR's method for controllers without one is
// the head gesture: the left controller held by the left side of the head (a pulse says so), the left stick is the
// d-pad. Set once per tile (a mark), in the game's profile and in the copy UEVR reads, so a later pick in UEVR's own
// menu stays.
const DPAD_MARK = '.ghostvr-uevr-dpad';
export const UEVR_DPAD = 'VR_DPadShiftingMethod=4';
export const withHeadDpad = text => (/^VR_DPadShiftingMethod=.*$/m.test(text || '') ? text.replace(/^VR_DPadShiftingMethod=.*$/m, UEVR_DPAD)
  : `${text || ''}${text && !text.endsWith('\n') ? '\n' : ''}${UEVR_DPAD}\n`);

/** The head-gesture d-pad in a UEVR tile's config.txt files, once; true when it wrote them now. */
export function uevrDpadOnce(title, record = readJson(`${GAMES}/${title}/game.json`)) {
  const mark = `${GAMES}/${title}/${DPAD_MARK}`;
  const homes = record ? uevrHomes(record) : [];
  if (!homes.length || FileSystem.exists(mark)) return false;
  const folders = homes.map(home => `${record.dir}/${home ? `${home}/` : ''}${UEVR_PROFILE}`);
  const persistent = uevrPersistentDir(title);
  if (persistent && FileSystem.exists(persistent)) folders.push(persistent);
  for (const folder of folders) {
    FileSystem.mkdir(folder, {recursive: true});
    const file = `${folder}/config.txt`;
    FileSystem.writeFile(file, withHeadDpad(FileSystem.exists(file) ? FileSystem.readFile(file) : ''), {sync: true});
  }
  FileSystem.writeFile(mark, `${UEVR_DPAD}\n`, {sync: true});
  return true;
}

// UEVR games shook with the head, a heartbeat's worth too (Ace Combat 7 and Stray, 12-18), which native PC VR games don't:
// Unreal's r.OneFrameThreadLag (default 1) lets the game thread work on the next frame while the render thread draws this
// one, and setting it to 0 in UEVR's CVars tab stopped the shaking in Ace Combat 7, the heartbeat one too (12-23). That tab
// keeps what it sets in cvars_data.txt as <module>_<name>=<value> (UEVR src/mods/vr/CVarManager.cpp get_key_name; this one
// is CVarData(L"Engine", L"r.OneFrameThreadLag") in CVarManager.hpp) and sets it again at every engine tick. Once per tile,
// in the game's profile and in the copy UEVR reads, as the d-pad above: a profile's own line, or the player's later one
// from UEVR's tab (1 for the frames it can cost a game the CPU holds back), stays.
const FRAME_LAG_MARK = '.ghostvr-uevr-framelag';
export const UEVR_NO_FRAME_LAG = 'Engine_r.OneFrameThreadLag=0';
export const withoutFrameLag = text => (/^Engine_r\.OneFrameThreadLag[ \t]*=/m.test(text || '') ? text
  : `${text || ''}${text && !text.endsWith('\n') ? '\n' : ''}${UEVR_NO_FRAME_LAG}\n`);

/** r.OneFrameThreadLag 0 in a UEVR tile's cvars_data.txt files, once; true when it wrote them now. */
export function uevrFrameLagOnce(title, record = readJson(`${GAMES}/${title}/game.json`)) {
  const mark = `${GAMES}/${title}/${FRAME_LAG_MARK}`;
  const homes = record ? uevrHomes(record) : [];
  if (!homes.length || FileSystem.exists(mark)) return false;
  const folders = homes.map(home => `${record.dir}/${home ? `${home}/` : ''}${UEVR_PROFILE}`);
  const persistent = uevrPersistentDir(title);
  if (persistent && FileSystem.exists(persistent)) folders.push(persistent);
  for (const folder of folders) {
    FileSystem.mkdir(folder, {recursive: true});
    const file = `${folder}/cvars_data.txt`;
    const text = FileSystem.exists(file) ? FileSystem.readFile(file) : '';
    const next = withoutFrameLag(text);
    if (next !== text) FileSystem.writeFile(file, next, {sync: true});
  }
  FileSystem.writeFile(mark, `${UEVR_NO_FRAME_LAG}\n`, {sync: true});
  return true;
}

/** Brings the files UEVR reads for a tile up to the setup just laid beside its game (install.js): the shell only fills in
 * what is missing there. Another mod's or another maker's profile is moved aside whole, so nothing of the old one runs
 * beside the new one. The same one's next version (a pack with a `rev`) replaces the scripts and plugins, and the settings
 * its player never changed; `last` is what the version before it said (install.js laidProfile).
 * 'new', 'updated' or null (nothing to bring, or not started yet). */
export async function syncUevrProfile(title, record, last = null) {
  const persistent = record ? uevrPersistentDir(title) : null;
  const home = uevrHomes(record)[0];
  if (!persistent || home == null || !FileSystem.exists(persistent)) return null;
  const laid = `${record.dir}/${home ? `${home}/` : ''}${UEVR_PROFILE}`;
  const whose = folder => textOf(`${folder}/${UEVR_WHOSE}`).trim() || UEVR_BASE;
  if (whose(laid) !== whose(persistent)) {
    const aside = `${persistent}.before`;
    if (FileSystem.exists(aside)) FileSystem.removeTree(aside);
    FileSystem.rename(persistent, aside);
    for (const mark of [DPAD_MARK, FRAME_LAG_MARK]) if (FileSystem.exists(`${GAMES}/${title}/${mark}`)) FileSystem.remove(`${GAMES}/${title}/${mark}`);
    note(`uevr: ${title} takes the profile of ${whose(laid)}, the earlier one is in ${aside}`);
    return 'new';
  }
  const files = record.uevr?.files;
  if (!files) return null;
  // A script the new version no longer has would still run. Not after a failed download, when it's only missing here.
  for (const file of record.uevr.missing?.length ? [] : last?.files || []) {
    if (/^(scripts|plugins)\//.test(file) && !FileSystem.exists(`${laid}/${file}`) && FileSystem.exists(`${persistent}/${file}`)) FileSystem.remove(`${persistent}/${file}`);
  }
  for (const folder of new Set(files.filter(file => file.includes('/')).map(file => file.slice(0, file.indexOf('/'))))) {
    // data/ is where scripts keep what the player set in them
    if (folder !== 'data') await tool('copy', {from: `${laid}/${folder}`, to: `${persistent}/${folder}`});
  }
  const config = textOf(`${persistent}/config.txt`), cameras = textOf(`${laid}/cameras.txt`);
  if (last?.config && config) {
    const fix = prefs.fixesUsed?.[record.key];   // a shared fix on top of the profile (sharefix.js), and the d-pad we set
    const next = nextConfig(config, last.config, textOf(`${laid}/config.txt`), [UEVR_DPAD.split('=')[0], ...Object.keys((fix?.where === title && fix.set.uevr) || {})]);
    if (next !== config) FileSystem.writeFile(`${persistent}/config.txt`, next, {sync: true});
  }
  if (last?.cameras && cameras && textOf(`${persistent}/cameras.txt`) === last.cameras) FileSystem.writeFile(`${persistent}/cameras.txt`, cameras, {sync: true});
  return 'updated';
}

/** Our own scripts for a UEVR game (its pack's `kit`) over the game's profile and the copy UEVR reads; true when laid. */
export async function layUevrScripts(title, record, scripts) {
  const kit = record?.key ? uevrPack({k: record.key})?.kit : null;
  const homes = kit ? uevrHomes(record) : [];
  if (!homes.length || !FileSystem.exists(`${scripts}/${kit}`)) return false;
  const folders = homes.map(home => `${record.dir}/${home ? `${home}/` : ''}${UEVR_PROFILE}`);
  const persistent = uevrPersistentDir(title);
  if (persistent && FileSystem.exists(persistent)) folders.push(persistent);
  for (const folder of folders) {
    FileSystem.mkdir(folder, {recursive: true});
    await tool('copy', {from: `${scripts}/${kit}`, to: `${folder}/scripts`});
  }
  return true;
}

/** The game page's switch: the game's own graphics settings (true) or its highest (false), from its next start. */
export function setOwnGraphics(title, own) {
  const mark = `${GAMES}/${title}/${OWN_GRAPHICS}`;
  if (own) FileSystem.writeFile(mark, 'own\n', {sync: true});
  else if (FileSystem.exists(mark)) FileSystem.remove(mark);
  const wrote = writeUevrScripts(title);
  note(`graphics: ${title} ${own ? 'the game\u2019s own settings' : 'highest'} (${wrote} UEVR script${wrote === 1 ? '' : 's'})`);
  return own;
}

/** The folders where install.js put our UEVR loader (version.dll beside the game's program, the uevr folder's parent):
 * the fix lays the kit's copy over it, so a loader change reaches games installed before it (1.0.10's watch,
 * Returnal 374). */
export function uevrLoaderDirs(game) {
  return (game?.uevr || []).map(home => `${game.dir}${home ? `/${home}` : ''}`).filter(dir => FileSystem.exists(`${dir}/version.dll`));
}

// Ghostrunner 687: a game that only delay-loads version.dll was handed Wine's own, which Media Foundation's audio device
// (mmdevapi, loaded from system32 by COM for the intro movie) had loaded first, and UEVR never started. The same loader in
// the tile prefix's system32 is what either path loads (pc/uevr_loader: it forwards to kernelbase there, starts UEVR
// once, and only when the game's folder has our loader). A mark says the copy is ours, to take it out when the tile
// stops being a UEVR one. The prefix's first-start copy only adds missing files, so one laid before it stays.
const PREFIX_SYSTEM32 = 'drive_c/windows/system32';
const PREFIX_LOADER_MARK = 'version.dll.ghostvr';

/** Lays the UEVR loader of `dirs` (uevrLoaderDirs) in a UEVR tile's prefix system32, or takes ours out of any other
 * tile's; true when it laid it. */
export async function placeUevrLoaderInPrefix(title, dirs) {
  const text = textOf(`${GAMES}/${title}/entry.ini`);
  const value = key => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text)?.[1]?.trim() || '';
  const sys = `${PREFIXES}/${value('profile') || title.toLowerCase()}/${PREFIX_SYSTEM32}`;
  if (value('method') !== 'uevr' || !dirs.length) {
    if (FileSystem.exists(`${sys}/${PREFIX_LOADER_MARK}`)) {
      if (FileSystem.exists(`${sys}/version.dll`)) FileSystem.remove(`${sys}/version.dll`);
      FileSystem.remove(`${sys}/${PREFIX_LOADER_MARK}`);
    }
    return false;
  }
  FileSystem.mkdir(sys, {recursive: true});
  await tool('copy', {from: dirs[0], to: sys, names: 'version.dll'});
  FileSystem.writeFile(`${sys}/${PREFIX_LOADER_MARK}`, 'Ghost VR\'s UEVR loader (pc/uevr_loader)\n', {sync: true});
  return true;
}

// Valve's own openvr_api.dll anywhere in an OpenVR game (a plugin's, a mod's, a copy in a folder install.js
// didn't swap) reaches our OpenComposite as it reaches SteamVR on a PC: the tile's prefix has SteamVR's
// openvrpaths.vrpath naming a runtime folder whose bin/vrclient_x64.dll is OpenComposite (tests/oc/run.sh:
// Valve's DLL, the path, frames to the runtime). OpenVR games only: in a UEVR or OpenXR game the engine's own
// SteamVR plugin would find a runtime too and start a second VR session beside the game's.
const OPENVR_METHODS = new Set(['openvr', 'realvr', 'mod']);
const OPENVR_RUNTIME = 'drive_c/ghostvr/openvr';
const OPENVR_PATHS = 'drive_c/users/prospero/AppData/Local/openvr';
export const OPENVR_PATHS_JSON = `${JSON.stringify({config: ['C:\\ghostvr\\openvr\\config'], external_drivers: null,
  jsonid: 'vrpathreg', log: ['C:\\ghostvr\\openvr\\logs'], runtime: ['C:\\ghostvr\\openvr'], version: 1}, null, 2)}\n`;

/** Puts OpenComposite (the staged kit folder `oc`) in an OpenVR tile's prefix as its OpenVR runtime; false for
 * other methods. The game's own opencomposite.ini goes with it (OpenComposite reads it beside its DLL). */
export async function placeOpenVrRuntime(game, oc, oc32 = null) {
  const text = textOf(`${GAMES}/${game.title}/entry.ini`);
  const value = key => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text)?.[1]?.trim() || '';
  if (!OPENVR_METHODS.has(value('method'))) return false;
  const prefix = `${PREFIXES}/${value('profile') || game.title.toLowerCase()}`;
  const bin = `${prefix}/${OPENVR_RUNTIME}/bin`;
  FileSystem.mkdir(bin, {recursive: true});
  await tool('copy', {from: oc, to: bin});   // gv-tool copies a folder into a folder
  if (FileSystem.exists(`${bin}/vrclient_x64.dll`)) FileSystem.remove(`${bin}/vrclient_x64.dll`);
  FileSystem.rename(`${bin}/openvr_api.dll`, `${bin}/vrclient_x64.dll`);
  // a 32-bit game's OpenVR looks for bin/vrclient.dll
  if (oc32) {
    await tool('copy', {from: oc32, to: bin});
    if (FileSystem.exists(`${bin}/vrclient.dll`)) FileSystem.remove(`${bin}/vrclient.dll`);
    FileSystem.rename(`${bin}/openvr_api.dll`, `${bin}/vrclient.dll`);
  }
  const dll = game.dlls[0] || '';
  const ini = `${game.dir}/${dll.includes('/') ? `${dll.slice(0, dll.lastIndexOf('/'))}/` : ''}opencomposite.ini`;
  if (FileSystem.exists(ini)) FileSystem.writeFile(`${bin}/opencomposite.ini`, FileSystem.readFile(ini), {sync: true});
  FileSystem.mkdir(`${prefix}/${OPENVR_PATHS}`, {recursive: true});
  FileSystem.writeFile(`${prefix}/${OPENVR_PATHS}/openvrpaths.vrpath`, OPENVR_PATHS_JSON, {sync: true});
  return true;
}

// prospero-win's launcher index: when it is there the shell offers only the profiles it names, so a
// tile's own profile went unseen and the shell opened its launcher instead of the game (report 58,
// "library ... listed_by=2 entries=0", Google Earth VR on a console that had used prospero-win).
const PROFILE_INDEX = '/data/prospero-win/profiles/profiles.lst';

/** Every Ghost VR tile's profile named in prospero-win's index, if the console has one. */
export function listTilesInIndex(titles = gameTitles()) {
  if (!FileSystem.exists(PROFILE_INDEX)) return [];
  const text = textOf(PROFILE_INDEX);
  const listed = new Set(text.split('\n').map(line => line.trim()).filter(Boolean));
  const add = titles.map(title => {
    const line = textOf(`${GAMES}/${title}/entry.ini`).split('\n').find(row => /^profile\s*=/.test(row));
    const profile = (line ? line.slice(line.indexOf('=') + 1).trim() : '') || title.toLowerCase();
    return `${profile}.profile`;
  }).filter(name => /^[a-z0-9_-]+\.profile$/.test(name) && !listed.has(name));
  if (!add.length) return [];
  const unique = [...new Set(add)];
  FileSystem.writeFile(PROFILE_INDEX, `${text}${text && !text.endsWith('\n') ? '\n' : ''}${unique.join('\n')}\n`, {sync: true});
  note(`profiles.lst: listed ${unique.join(', ')}`);
  return unique;
}

/** Tiles made with an older class winedebug get the current one: entry.ini is read at every start
 * and written only when the tile is made. A line someone set by hand is left alone. */
// A PC game's sound goes to the player's voice port, which the system plays only in the headset (or on
// the DualSense with nothing plugged into the headset); PW_VR_AUDIO=tv keeps the main port, the TV and
// the headset (the shell, pw_audio_ps5.c). Settings > Game sound on the TV too (gvmlx, dek8504: no sound
// without earbuds in the headset).
export const TV_SOUND = 'PW_VR_AUDIO=tv';

/** Each tile's [env] says TV_SOUND when the setting is on, and not when it's off. */
export function refreshSound(titles = gameTitles(), on = !!prefs.tvSound) {
  const done = [];
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    if (!text) continue;
    const lines = text.split('\n');
    const has = lines.some(line => line.trim() === TV_SOUND);
    if (has === on || (has && streams(title))) continue; // a streaming game keeps its sound on the main port (remote.js)
    let next;
    if (on) {
      const at = lines.findIndex(line => line.trim() === '[env]');
      next = at < 0 ? [...lines.filter((l, i) => l || i < lines.length - 1), '[env]', TV_SOUND, ''] : [...lines.slice(0, at + 1), TV_SOUND, ...lines.slice(at + 1)];
    } else {
      next = lines.filter(line => line.trim() !== TV_SOUND);
    }
    FileSystem.writeFile(path, next.join('\n'), {sync: true});
    done.push(title);
  }
  if (done.length) note(`sound on the TV ${on ? 'on' : 'off'}: ${done.join(', ')}`);
  return done;
}

/** A class's [env] line for its tiles made before it, unless theirs names a value of its own. */
function addClassEnv(titles, method, line) {
  const done = [], key = line.slice(0, line.indexOf('=') + 1);
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    if (/^method[ \t]*=[ \t]*(\S*)[ \t]*$/m.exec(text)?.[1] !== method || text.split('\n').some(l => l.startsWith(key))) continue;
    const next = /^\[env\][ \t]*$/m.test(text) ? text.replace(/^\[env\][ \t]*$/m, `[env]\n${line}`) : `${text.replace(/\n*$/, '\n')}\n[env]\n${line}\n`;
    FileSystem.writeFile(path, next, {sync: true});
    done.push(title);
  }
  return done;
}

/** Quest tiles made before QUEST_RATE get it, and the ones with the rate Ghost VR gave them before it; a tile with a rate
 * of its own keeps that. */
export function refreshQuestRate(titles = gameTitles()) {
  const done = addClassEnv(titles, 'quest', QUEST_RATE);
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`, text = textOf(path);
    if (/^method[ \t]*=[ \t]*(\S*)[ \t]*$/m.exec(text)?.[1] !== 'quest' || !text.split('\n').includes(OLD_QUEST_RATE)) continue;
    FileSystem.writeFile(path, text.split('\n').map(line => line === OLD_QUEST_RATE ? QUEST_RATE : line).join('\n'), {sync: true});
    done.push(title);
  }
  if (done.length) note(`quest games at 60, shown at 120: ${done.join(', ')}`);
  return done;
}

/** A tile's [env] VENTURE_<NAME> lines (Picture size on a Quest game before 1.4.14) get the name the shell's parser takes,
 * PW_VENTURE_<NAME>: with the old one the profile was refused and prospero-win's library showed instead of the game
 * (740 741). The new ghostvr_jitmap.dll (quest-fix.zip) gives Venture its own name back. */
export function refreshVentureNames(titles = gameTitles()) {
  const done = [];
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    if (!/^[ \t]*VENTURE_/m.test(text)) continue;
    const next = withVentureNames(text);
    if (next === text) continue;
    FileSystem.writeFile(path, next, {sync: true});
    done.push(title);
  }
  if (done.length) note(`venture names: ${done.join(', ')}`);
  return done;
}

/** RE Engine tiles made before 1.4.17 start at 2000x2040 per eye too (REFW_CAP). */
export function refreshRefwCap(titles = gameTitles()) {
  const done = addClassEnv(titles, 'refw', REFW_CAP);
  if (done.length) note(`RE Engine picture size from 2000x2040: ${done.join(', ')}`);
  return done;
}

/** Class overrides added since a tile was made (OVERRIDES_ADDED), put on its overrides line once. */
export function refreshOverrides(titles = gameTitles()) {
  const done = [];
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    const next = text.replace(/^overrides\s*=\s*(.*)$/m, (line, value) => {
      const missing = OVERRIDES_ADDED.filter(add => !value.split(/[;,]/).some(part => part.startsWith(add.split('=')[0] + '=') || part === add.split('=')[0]));
      return missing.length ? `overrides = ${[value.trim(), ...missing].filter(Boolean).join(';')}` : line;
    });
    if (next !== text) {
      FileSystem.writeFile(path, next, {sync: true});
      done.push(title);
    }
  }
  if (done.length) note(`overrides ${OVERRIDES_ADDED.join(';')}: ${done.join(', ')}`);
  return done;
}

/* Serious Engine (Croteam: Serious Sam VR, Serious Sam 3 VR: BFE, The Talos Principle VR) reads the display driver's
 * version at start through the AMD GPU Services library it ships (Bin/x64/amd_ags_x64.dll, AGS 5.0.x, 107520 bytes). On the
 * console that copy finds no AMD Windows driver ('Failed to load module L"atiadlxx.dll"; status=c0000135', the game: "AMD AGS
 * initialization failed: Failed initializing AGS context (error: 4)", AGS_ERROR_MISSING_DLL), the engine logs "Version:
 * 0.0.0.1003" and "Driver version: 1003 (required: 1100)" and opens "Display driver is too old or version cannot be
 * determined" (reports 570 651 762 767 768; the title answers it since shell 0013, but the version stays unknown). The
 * runtime's own AGS (prospero-win patch 1042, Proton's) answers as a recent driver: under the Mac's Wine AMD's 5.0.6 copy
 * returns 4 and the built-in 0 with Radeon Software 99.10.2 (tests/win/ags). The console loaded the game's copy (+loaddll
 * ': native', 767; setupapi keeps the built-in out of the system folders), so the tile asks for it by name. Not known yet:
 * whether the console's Wine finds the built-in when asked (the next report's +loaddll line says ': builtin' or ': native'),
 * and whether the engine's version check reads AGS (its "Driver version: N" line then says). */
export const SERIOUS_AGS = 'amd_ags_x64=b,n';

/** A Serious Engine game: its content is packed in Croteam's .gro archives, in Content/ (The Talos Principle VR's
 * CachedShaders_D3D11.gro) or a folder down (Serious Sam 3 VR's Content/SeriousSam2017/00_All.gro). */
export function seriousEngine(dir) {
  const gro = entry => !entry.isDirectory && /\.gro$/i.test(entry.name);
  const top = listDir(`${dir}/Content`);
  return top.some(gro) || top.some(entry => entry.isDirectory && listDir(`${dir}/Content/${entry.name}`).some(gro));
}

/** A Serious Engine tile whose game ships AMD's AGS beside its program gets SERIOUS_AGS on its overrides line, once, unless
 * the line already names amd_ags_x64 (the player's or a game's own choice). */
export function refreshSeriousAgs(titles = gameTitles()) {
  const done = [];
  const value = (text, key) => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text)?.[1]?.trim() || '';
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    const dir = value(text, 'dir'), exe = value(text, 'exe');
    if (!dir || value(text, 'method') === 'quest') continue;
    const exeDir = exe.includes('/') ? `${dir}/${exe.slice(0, exe.lastIndexOf('/'))}` : dir;
    if (!FileSystem.exists(`${exeDir}/amd_ags_x64.dll`) || !seriousEngine(dir)) continue;
    const next = text.replace(/^overrides[ \t]*=[ \t]*(.*)$/m, (line, list) => (list.split(/[;,]/).some(part => /^amd_ags_x64(=|$)/i.test(part.trim()))
      ? line : `overrides = ${[list.trim(), SERIOUS_AGS].filter(Boolean).join(';')}`));
    if (next !== text) {
      FileSystem.writeFile(path, next, {sync: true});
      done.push(title);
    }
  }
  if (done.length) note(`Serious Engine ${SERIOUS_AGS}: ${done.join(', ')}`);
  return done;
}

/** RE Engine tiles made before 1.0.3 whose program sits a level down start it in its own folder
 * (entry.js programHome): dir, exe and steam_dir rewritten once; the game's own files don't move. */
export function refreshProgramHome(titles = gameTitles()) {
  const done = [];
  const value = (text, key) => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text)?.[1]?.trim() || '';
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    if (!text) continue;
    const home = programHome(value(text, 'method'), value(text, 'dir'), value(text, 'exe'), value(text, 'steam_dir'), value(text, 'launcher'));
    if (!home) continue;
    const next = text.replace(/^dir[ \t]*=.*$/m, `dir = ${home.dir}`).replace(/^exe[ \t]*=.*$/m, `exe = ${home.exe}`)
      .replace(/^steam_dir[ \t]*=.*$/m, `steam_dir = ${home.steam_dir}`);
    if (next === text) continue;
    FileSystem.writeFile(path, next, {sync: true});
    done.push(title);
  }
  if (done.length) note(`RE Engine programs start in their own folder: ${done.join(', ')}`);
  return done;
}

/** Tiles made with a script extender's loader as the program (Skyrim VR 430's sksevr_loader.exe) start the game itself,
 * with the extender inside it (detect.js extendedGame). The record follows, and its stub check runs again: the game's
 * own program was never looked at. */
export function refreshExtended(titles = gameTitles()) {
  const done = [];
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    const value = key => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text)?.[1]?.trim() || '';
    const game = extendedGame(value('exe'));
    if (!game || !FileSystem.exists(`${value('dir')}/${game}`)) continue;
    FileSystem.writeFile(path, text.replace(/^exe[ \t]*=.*$/m, () => `exe = ${game}`), {sync: true});
    const record = readJson(`${GAMES}/${title}/game.json`);
    if (record) {
      const next = {...record, exe: extendedGame(record.exe) || record.exe, picked_exe: extendedGame(record.picked_exe) || record.picked_exe, stub_check: 0};
      FileSystem.writeFile(`${GAMES}/${title}/game.json`, `${JSON.stringify(next)}\n`, {sync: true});
    }
    done.push(title);
  }
  if (done.length) note(`script extenders start inside their game: ${done.join(', ')}`);
  return done;
}

/** Tiles made with a .NET launcher as the program start the Unity player beside it, as an install now does (install.js):
 * VRChat 705's tile started Steam's entry launch.exe, which stopped at "Wine Mono is not installed" (the kit's Wine has
 * no Mono), and VRChat.exe never ran. The player is the one <name>.exe with its <name>_Data in the launcher's folder,
 * itself not a .NET program. Not over the player's own pick. Each game's record is looked at once (dotnet_check); its
 * stub check runs again, as for an extender, on the program it starts now. */
export const DOTNET_CHECK = 1;
export async function refreshDotnet(titles = gameTitles(), isDotnet = dotnetProgram) {
  const done = [];
  for (const title of titles) {
    const recordPath = `${GAMES}/${title}/game.json`;
    const record = readJson(recordPath);
    if (!record?.dir || !record.exe || record.method === 'quest' || /\.apk$/i.test(record.exe) || (record.dotnet_check || 0) >= DOTNET_CHECK) continue;
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    const value = key => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text)?.[1]?.trim() || '';
    const dir = value('dir'), exe = value('exe');
    if (!text || !dir || !exe || !FileSystem.exists(`${dir}/${exe}`)) continue;
    let player = null;
    const dotnet = record.picked_exe ? false : await isDotnet(dir, exe);
    if (dotnet === null) continue;   // looked at again at the next start
    if (dotnet) {
      const inner = exe.includes('/') ? exe.slice(0, exe.lastIndexOf('/') + 1) : '';
      const here = listDir(`${dir}/${inner}`.replace(/\/$/, ''));
      const files = new Set(here.filter(item => !item.isDirectory).map(item => item.name.toLowerCase()));
      const players = here.filter(item => item.isDirectory && /_Data$/i.test(item.name))
        .map(item => `${item.name.slice(0, -5)}.exe`).filter(name => files.has(name.toLowerCase()) && !helperProgram(name))
        .map(name => here.find(item => item.name.toLowerCase() === name.toLowerCase()).name);
      if (players.length === 1 && await isDotnet(dir, `${inner}${players[0]}`) === false) player = `${inner}${players[0]}`;
      note(`program ${title}: ${exe} is a .NET program, which can't start here (no Mono): ${player ? `${player} instead` : `no single Unity player beside it (${players.join(', ') || 'none'})`}`);
    }
    if (player) FileSystem.writeFile(path, text.replace(/^exe[ \t]*=.*$/m, () => `exe = ${player}`), {sync: true});
    const base = name => name.slice(name.lastIndexOf('/') + 1);
    const swap = name => (player && name && base(name) === base(exe) ? `${name.slice(0, name.length - base(name).length)}${base(player)}` : name);
    const next = {...record, exe: swap(record.exe), dotnet_check: DOTNET_CHECK, ...(player ? {stub_check: 0} : {})};
    FileSystem.writeFile(recordPath, `${JSON.stringify(next)}\n`, {sync: true});
    if (player) done.push(title);
  }
  if (done.length) note(`.NET launchers: the game's own program starts: ${done.join(', ')}`);
  return done;
}

/** The add-on's files out of a game's folder, as the shell takes them out when the add-on is off (pc/vrtitle 0001
 * tile_addon_setup): each file its pcvr-addon-files.txt names, except the mod's settings files (the kit's "keep"
 * rules) and the kit's own game files, then the list. The shell only does this while the entry has an [addon]
 * section, so the app does it before the section goes. False when the game's folder isn't there (a USB drive out). */
export function takeAddonOut(dir, kitDir) {
  if (!dir || !FileSystem.exists(dir)) return false;
  const list = `${dir}/pcvr-addon-files.txt`;
  if (!FileSystem.exists(list)) return true;
  const keep = textOf(`${kitDir}/rules`).split('\n').map(line => /^keep[ \t]+(\S.*?)[ \t]*$/.exec(line)?.[1]).filter(Boolean);
  const under = (rel, path) => rel === path || rel.startsWith(`${path.replace(/\/$/, '')}/`);
  for (const rel of textOf(list).split(/\r?\n/)) {
    if (!rel || rel.startsWith('/') || rel.includes('..') || keep.some(path => under(rel, path))) continue;
    if (FileSystem.exists(`${kitDir}/game/${rel}`)) continue;
    try { if (FileSystem.exists(`${dir}/${rel}`)) FileSystem.remove(`${dir}/${rel}`); } catch { /* the shell's next pass */ }
  }
  FileSystem.remove(list);
  return true;
}

/** A tile's [addon] section as its install's REFramework build allows (entry.js addonFor): out once REFramework is
 * the stable release's build for an older type database (report 364), its files taken out of the game's folder
 * first (takeAddonOut), back when the nightly is there again. Other sections stay. */
export function refreshAddon(titles = gameTitles()) {
  const done = [];
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    let record;
    try { record = JSON.parse(textOf(`${GAMES}/${title}/game.json`)); } catch { record = null; }
    if (!text || !record?.key) continue;
    const want = addonFor(gameData(record.key), record.version);
    const has = /^\[addon\][ \t]*$/m.test(text);
    if (!!want === has) continue;
    let next;
    if (has) {
      const value = key => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text)?.[1]?.trim() || '';
      const kit = /^\[addon\][ \t]*$[\s\S]*?^kit[ \t]*=[ \t]*(.*)$/m.exec(text)?.[1]?.trim() || '';
      if (!takeAddonOut(value('dir'), `${RUNTIMES}/${value('runtime')}/pcvr/addons/${kit}`)) continue;
      const lines = text.replace(/\n+$/, '').split('\n');
      const at = lines.findIndex(line => /^\[addon\][ \t]*$/.test(line));
      let end = at + 1;
      while (end < lines.length && !/^\[/.test(lines[end])) end++;
      while (end - 1 > at && lines[end - 1] === '') end--;
      lines.splice(at, end - at);
      if (at > 0 && lines[at - 1] === '' && (at === lines.length || lines[at] === '')) lines.splice(at - 1, 1);
      next = `${lines.join('\n')}\n`;
    } else {
      next = `${[text.replace(/\n+$/, ''), ...addonLines(want)].join('\n')}\n`;
    }
    FileSystem.writeFile(path, next, {sync: true});
    done.push(`${title} ${want ? 'on' : 'off'}`);
  }
  if (done.length) note(`add-on by REFramework build: ${done.join(', ')}`);
  return done;
}

/** The performance view for every game at once (core/perf.h prf_everywhere): PS5XR (PC and Quest games) and TGOVR (PS4
 * games) look at this file while they run, and its first letter says how much: "fps" = frames a second, anything else
 * everything (up to 1.3 it switched the resolution view on, with "resolution" in it). A game's own setting is the
 * `perf` of data/vrset.js; the larger of the two counts. */
const PERF_FILE = `${DATA_DIR}/osd`;
export const PERF_WORDS = ['off', 'frames a second', 'everything'];
export function perfView() {
  if (!FileSystem.exists(PERF_FILE)) return 0;
  try { return String(FileSystem.readFile(PERF_FILE)).startsWith('f') ? 1 : 2; } catch { return 2; }
}
export const nextPerfView = (level, by = 1) => (level + by + PERF_WORDS.length) % PERF_WORDS.length;
/** The game page's words for its Performance view when the switch for every game shows more than the game's own, as
 * core/perf.h prf_level counts them (the larger wins); null when the game's own counts. w28: a Quest game's page said
 * "off" while the view stayed in front of the player, and nothing on the page said why. The game's 3 (a controller turned
 * over) shows the view only while one is, so the switch counts over it. */
export function perfOverWords(own, every = perfView()) {
  const mine = own >= 3 ? 0 : own;
  return every > mine ? `${PERF_WORDS[every]}, from Settings` : null;
}
export function setPerfView(level) {
  if (level) FileSystem.writeFile(PERF_FILE, level === 1 ? 'fps\n' : 'everything\n', {sync: true});
  else if (FileSystem.exists(PERF_FILE)) FileSystem.remove(PERF_FILE);
  note(`performance view in every game: ${PERF_WORDS[level]}`);
  return perfView();
}

/** Rumble in games (report 405): the Sense controllers' strength as a percent of the game's own, in the file
 * TGOVR reads when a PS VR game starts and PS5XR at a PC game's first rumble (core/rumble.h). No file = 100.
 * Native PS VR2 games send their own values straight (Horizon CotM: force feedback x 255), as Ghost VR passes
 * a game's, so a game made for the Move can feel stronger than its PS VR2 version: the player picks. */
const RUMBLE_FILE = `${DATA_DIR}/rumble.txt`;
export const RUMBLE_STEPS = [100, 75, 50, 25, 0];
export function rumbleStrength() {
  try {
    const n = Number.parseInt(String(FileSystem.readFile(RUMBLE_FILE)).trim(), 10);
    return Number.isInteger(n) ? Math.max(0, Math.min(100, n)) : 100;
  } catch { return 100; }
}
export function setRumbleStrength(pct) {
  if (pct >= 100) { if (FileSystem.exists(RUMBLE_FILE)) FileSystem.remove(RUMBLE_FILE); }
  else FileSystem.writeFile(RUMBLE_FILE, `${Math.max(0, Math.round(pct))}\n`, {sync: true});
  note(`rumble in games ${pct >= 100 ? 100 : Math.max(0, Math.round(pct))}%`);
  return rumbleStrength();
}
/** The next step a press goes to (100, 75, 50, 25, off, 100 ...); a value set by hand goes back to 100. */
export const nextRumble = pct => RUMBLE_STEPS[(RUMBLE_STEPS.indexOf(pct) + 1) % RUMBLE_STEPS.length];

/** The launch line the Source VR mods ask for: Portal 2 VR (Gistix/portal2vr) and the Left 4 Dead 2 VR it comes from
 * (sd805/l4d2vr) are a bin/d3d9.dll that ends the game at once when -insecure isn't on the line (dllmain.cpp:
 * `if (!insecureEnabled) ExitProcess(0)`). Portal 2, report 622: "closed by itself 3.0 s in", args empty. The rest is
 * from both README files: their drawing hooks need the game's queued and antialiased rendering off. */
const SOURCE_VR = '-insecure -window -novid +mat_motion_blur_percent_of_screen_max 0 +mat_queue_mode 0 +mat_vsync 0 +mat_antialias 0 +mat_grain_scale_override 0 -width 1280 -height 720';
export function sourceVrArgs(dir, args = '') {
  if (/(^|\s)-insecure(\s|$)/i.test(args)) return '';   // the player's own launch line, or ours
  const mod = ['bin/d3d9.dll', 'VR/SteamVRActionManifest/action_manifest.json'].every(file => FileSystem.exists(`${dir}/${file}`));
  if (!mod) return '';
  return FileSystem.exists(`${dir}/left4dead2`) ? `${SOURCE_VR} +crosshair 0` : SOURCE_VR;
}

/** Unity's own VR, for a game that doesn't start in it: boot.config has VR off or a first device other than
 * OpenVR, and it carries OpenVR's plugin. On a PC the game then turns VR on through something a PS5 hasn't got:
 * Paper Beast (332, also 80 and 282) logged `XR Enabled=False`, `OculusVRSystem::IsAvailable=True`, never loaded
 * openvr_api.dll and sat on its loading screen with the sound playing. -vrmode OpenVR is Unity's own switch. */
function unityVrSwitch(dir, exe, method, args) {
  if (method !== 'openvr' || !exe) return '';
  const source = sourceVrArgs(dir, args);
  if (source || /(^|\s)-vrmode(\s|$)/i.test(args)) return source;
  const data = `${dir}/${exe.replace(/\.exe$/i, '')}_Data`;
  const boot = textOf(`${data}/boot.config`);
  if (!['Plugins/openvr_api.dll', 'Plugins/x86_64/openvr_api.dll'].some(file => FileSystem.exists(`${data}/${file}`))) return '';
  // Unity 5 has no boot.config. It stops at "None" in its list, and goes past Meta's device, whose plugin it refuses
  // here ("Security error. This plugin is invalid!", VR Benchmark Kanojo 34), to the next one. BeacHouSeX (611, 5.5.0f3)
  // refused that plugin and never came to openvr_api.dll.
  if (!boot) {
    const devices = devicesIn(textOf(`${data}/globalgamemanagers`));
    const none = devices.indexOf('None');
    return none >= 0 && devices.indexOf('OpenVR') > none ? '-vrmode OpenVR' : '';
  }
  const on = /^vr-enabled=1\s*$/m.test(boot);
  const first = /^vr-device-list=([^,\r\n]*)/m.exec(boot)?.[1]?.trim().toLowerCase();
  return on && first === 'openvr' ? '' : '-vrmode OpenVR';
}

/** Unity's log for a game built without one (boot.config `nolog=`): Synth Riders 737, 577 and 610 ("hands work but no
 * button"), VR Kanojo 636 and 763 and Gunman Contracts 572 sent no Player.log, the one place a game's own script errors
 * are in. -logFile wins over nolog (Unity 2019.4.40f1's own Windows player under Wine: no log with nolog alone, one with
 * both). The path has no spaces, and reports.js unityLog reads it. The player's own -logFile or -nolog stays theirs. */
const UNITY_LOG = '-logFile C:/users/prospero/AppData/LocalLow/Player.log';
function unityLogArg(dir, exe, args) {
  if (!exe || /(^|\s)-(logfile|nolog)(\s|$)/i.test(args)) return '';
  return /^nolog=/m.test(textOf(`${dir}/${exe.replace(/\.exe$/i, '')}_Data/boot.config`)) ? UNITY_LOG : '';
}

/** What a Unity or Source game's launch line lacks, '' when nothing: its VR switch and its log. */
export function unityVrArg(dir, exe, method, args = '') {
  return [unityVrSwitch(dir, exe, method, args), unityLogArg(dir, exe, args)].filter(Boolean).join(' ');
}

/** Unreal's -hmd= (which VR plugin it starts) turned to the one the install serves: Steam's VR entry for Into the
 * Radius (report 434) is "-hmd=SteamVr", Ghost VR installed the OpenXR runtime for it, and Unreal started its SteamVR
 * plugin with no OpenVR there, never loaded openxr_loader.dll and stayed on its loading screen. OpenXRHMD is the
 * OpenXR plugin's module name, SteamVR the SteamVR plugin's. Anything else is left as it is. */
const HMD_ARG = /(^|\s)-hmd=(\S+)/i;
const HMD_FOR = {openxr: 'OpenXRHMD', openvr: 'SteamVR'};
export function hmdArgFor(method, args = '') {
  const want = HMD_FOR[method];
  const have = HMD_ARG.exec(args || '')?.[2];
  if (!want || !have || !/^(steamvr|openxr|openxrhmd)$/i.test(have) || have.toLowerCase() === want.toLowerCase()) return args;
  return args.replace(HMD_ARG, `$1-hmd=${want}`);
}

/** A tile's own launch arguments: its record's custom_args (a picked shortcut or .bat, or the game page). */
export function customArgsOf(title) {
  return readJson(`${GAMES}/${title}/game.json`)?.custom_args || '';
}

/** The game page's Launch arguments (Discord suggestion 1572174627155873842, impurfect): the player's own arguments
 * in both records (kept through a reinstall, as the picked program is) and on the tile's args line after Ghost VR's
 * own, which stay as they are; '' takes them off. True when the tile has a record. */
export function setCustomArgs(title, text) {
  const home = `${GAMES}/${title}`;
  const record = readJson(`${home}/game.json`);
  if (!record) return false;
  const was = record.custom_args || '', now = cleanArgs(text);
  if (now === was) return true;
  const next = {...record, custom_args: now || undefined};
  FileSystem.writeFile(`${home}/game.json`, `${JSON.stringify(next)}\n`, {sync: true});
  // the copy in the game's folder (install.js GAME_FILE), which a reinstall reads
  const beside = record.dir ? `${record.dir}/ghostvr.json` : null;
  if (beside && FileSystem.exists(beside)) {
    const {tile, ...rest} = next;
    FileSystem.writeFile(beside, `${JSON.stringify({...rest, tile: tile || title}, null, 2)}\n`, {sync: true});
  }
  for (const path of [`${home}/entry.ini`, `${HOMEBREW}/${title}/entry.ini`]) {
    const ini = textOf(path);
    if (!ini) continue;
    const changed = ini.replace(/^args[ \t]*=[ \t]*(.*)$/m, (line, value) => {
      let base = value.trim();
      if (was && (base === was || base.endsWith(` ${was}`))) base = base.slice(0, base.length - was.length).trim();
      return `args = ${[base, now].filter(Boolean).join(' ')}`;
    });
    if (changed !== ini) FileSystem.writeFile(path, changed, {sync: true});
  }
  note(`launch arguments ${title}: ${now || '(none)'}${was ? ` (were ${was})` : ''}`);
  return true;
}

/** What the Nexus mods in a game need from its tile (nexusmods.js): DLL overrides for their loaders, and settings the shell writes
 * before a start. Kept in both records, so a reinstall makes its new tile with them too (entry.js). */
export function setAddons(title, overrides, settings) {
  const home = `${GAMES}/${title}`;
  const record = readJson(`${home}/game.json`);
  if (!record) return false;
  const parts = text => String(text || '').split(';').map(one => one.trim()).filter(Boolean);
  const wasOver = parts(record.addon_overrides), wasSet = record.addon_settings || [];
  const next = {...record, addon_overrides: overrides.join(';') || undefined, addon_settings: settings.length ? settings : undefined};
  FileSystem.writeFile(`${home}/game.json`, `${JSON.stringify(next)}\n`, {sync: true});
  const beside = record.dir ? `${record.dir}/ghostvr.json` : null;
  if (beside && FileSystem.exists(beside)) {
    const {tile, ...rest} = next;
    FileSystem.writeFile(beside, `${JSON.stringify({...rest, tile: tile || title}, null, 2)}\n`, {sync: true});
  }
  for (const path of [`${home}/entry.ini`, `${HOMEBREW}/${title}/entry.ini`]) {
    const ini = textOf(path);
    if (!ini) continue;
    let text = ini.replace(/^overrides[ \t]*=[ \t]*(.*)$/m, (line, value) => {
      const base = parts(value);
      for (const one of wasOver) if (base.lastIndexOf(one) >= 0) base.splice(base.lastIndexOf(one), 1);
      return `overrides = ${[...base, ...overrides].join(';')}`;
    });
    const lines = text.split('\n').filter(line => !wasSet.includes(line.trim()) || settings.includes(line.trim()));
    const missing = settings.filter(one => !lines.some(line => line.trim() === one));
    const at = lines.findIndex(line => line.trim() === '[settings]');
    if (missing.length && at >= 0) lines.splice(at + 1, 0, ...missing);
    else if (missing.length) lines.push(...(lines.at(-1) ? [''] : []), '[settings]', ...missing, '');
    text = lines.join('\n');
    if (text !== ini) FileSystem.writeFile(path, text, {sync: true});
  }
  return true;
}

/** Windows's own folders for a tile's game, in its prefix: AppData/LocalLow, AppData/Local, Documents. Null before its first start,
 * which makes the prefix. */
export function windowsDir(title, name) {
  const text = textOf(`${GAMES}/${title}/entry.ini`);
  const profile = /^profile[ \t]*=[ \t]*(.*)$/m.exec(text)?.[1]?.trim() || title.toLowerCase();
  const user = `${PREFIXES}/${profile}/drive_c/users/prospero`;
  return FileSystem.exists(user) ? `${user}/${{locallow: 'AppData/LocalLow', local: 'AppData/Local', documents: 'Documents'}[name]}` : null;
}

/** Steam's VR entry arguments (the catalog's `l`) on a tile made without them: before 0.9.10 a folder of
 * the player's own got none without a Steam sign-in (Paper Beast, report 80, needs -store steam). Only a
 * tile with an empty args line that starts the same program. Then Unity's VR switch and its log for a game that
 * needs them, or a Source VR mod's launch line (unityVrArg), added to whatever the line holds. */
export function refreshLaunchArgs(titles = gameTitles(), lookup = gameBySteam) {
  const done = [];
  const base = path => (path || '').split('/').pop().toLowerCase();
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    const appid = /^steam_appid[ \t]*=[ \t]*(\d+)/m.exec(text)?.[1];
    const exe = /^exe[ \t]*=[ \t]*(.*)$/m.exec(text)?.[1]?.trim();
    const [steamExe, args] = Array.isArray(appid && lookup(appid)?.l) ? lookup(appid).l : [];
    if (!args || !exe || base(exe) !== base(steamExe)) continue;
    const next = text.replace(/^args[ \t]*=[ \t]*$/m, `args = ${args}`);
    if (next !== text) {
      FileSystem.writeFile(path, next, {sync: true});
      done.push(`${title} (${args})`);
    }
  }
  if (done.length) note(`Steam launch arguments: ${done.join(', ')}`);
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    const field = name => new RegExp(`^${name}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text)?.[1]?.trim() || '';
    if (/(^|\s)-hmd=/i.test(customArgsOf(title))) continue;  // the player's own -hmd= stays theirs
    const args = hmdArgFor(field('method'), field('args'));
    if (args === field('args')) continue;
    FileSystem.writeFile(path, text.replace(/^args[ \t]*=.*$/m, `args = ${args}`), {sync: true});
    note(`Unreal's VR plugin for ${field('method')}: ${title} (${args})`);
    done.push(`${title} (${args})`);
  }
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    const field = name => new RegExp(`^${name}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text)?.[1]?.trim() || '';
    const extra = unityVrArg(field('dir'), field('exe'), field('method'), field('args'));
    if (!extra) continue;
    // before the player's own arguments, which setCustomArgs takes off the line's end
    const have = field('args'), own = customArgsOf(title);
    const ours = own && (have === own || have.endsWith(` ${own}`)) ? have.slice(0, have.length - own.length).trim() : have;
    const args = [ours, extra, ours === have ? '' : own].filter(Boolean).join(' ');
    FileSystem.writeFile(path, text.replace(/^args[ \t]*=.*$/m, () => `args = ${args}`), {sync: true});
    note(`${extra.startsWith('-insecure') ? "The Source VR mod's launch line" : extra === UNITY_LOG ? "Unity's own log" : 'Unity VR switch'}: ${title} (${args})`);
    done.push(`${title} (${args})`);
  }
  return done;
}

/** Class settings added since a tile was made (SETTINGS_ADDED: REFramework's first-person mode) and
 * the game's own data lines (RE2's AFR: REFramework's second-eye render drops Leon's body, console
 * 11-08), put in its [settings] once; a line the tile has for that file and key stays as it is. */
export function refreshSettings(titles = gameTitles(), data = gameData) {
  const done = [];
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    const method = /^method[ \t]*=[ \t]*(\S+)/m.exec(text)?.[1];
    const lines = text.split('\n');
    const at = lines.findIndex(line => line.trim() === '[settings]');
    const has = line => lines.some((l, i) => i > at && l.trim().startsWith(line.slice(0, line.indexOf('=') + 1)));
    const appid = /^steam_appid[ \t]*=[ \t]*(\d+)/m.exec(text)?.[1];
    const wanted = [...(SETTINGS_ADDED[method] || []), ...(appid ? data(`steam:${appid}`)?.settings || [] : [])];
    const missing = [...new Set(wanted)].filter(line => at < 0 || !has(line));
    if (!missing.length) continue;
    const next = at < 0 ? [...lines.filter((l, i) => l || i < lines.length - 1), '[settings]', ...missing, '']
      : [...lines.slice(0, at + 1), ...missing, ...lines.slice(at + 1)];
    FileSystem.writeFile(path, next.join('\n'), {sync: true});
    done.push(title);
  }
  if (done.length) note(`settings added: ${done.join(', ')}`);
  return done;
}

/** DXVK's options file the tiles name (entry.js DXVK_ENV) kept current, and tiles made before it get
 * that line instead of the old DXVK_CONFIG one. A line someone changed by hand is left alone. */
export function refreshDxvk(titles = gameTitles(), conf = `${DATA_DIR}/dxvk.conf`) {
  if (textOf(conf) !== DXVK_CONF) {
    FileSystem.writeFile(conf, DXVK_CONF, {sync: true});
    FileSystem.chmod(conf, 0o644);
    note(`dxvk.conf: ${DXVK_CONF.trim().split('\n').join(', ')}`);
  }
  const done = [];
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    const next = text.split('\n').map(line => (line.trim() === OLD_DXVK_ENV ? DXVK_ENV : line)).join('\n');
    if (next !== text) {
      FileSystem.writeFile(path, next, {sync: true});
      done.push(title);
    }
  }
  if (done.length) note(`dxvk options from dxvk.conf: ${done.join(', ')}`);
  return done;
}

// Wine's exception trace (code, address, registers, each handler it tried), for one game's launches after Wine
// ended its last run on an exception nothing caught: those reports carried only "Unhandled page fault on write
// access to 0000000000000000 at address 00000001414C8526 ... no debugger" (DOOM VFR 408), and Wine here can't
// start a debugger (a second process). Off again after a run that ends any other way.
export const SEH_TRACE = ',+seh';

/* An Unreal game catches its own crash, shows its box (its crash reporter can't start here) and the run ends from
 * the system menu, so Wine never says "unhandled" and the next start had no exception trace: Bodycam 527 crashed on a
 * null call three times (its CrashContext names only Bodycam-Win64-Shipping+0x281a5e1). A crash record Unreal wrote
 * that this app hasn't seen (AppData/Local/<Project>/Saved/Crashes/<folder>/ in the prefix, or <Project>/Saved/Crashes
 * in the game's folder) counts as a crashed run. The ones seen are kept in the tile's folder. */
const CRASHES_SEEN = '.unreal-crashes';
export function newUnrealCrash(title) {
  const text = textOf(`${GAMES}/${title}/entry.ini`);
  const value = key => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text)?.[1]?.trim() || '';
  if (!text) return false;
  const local = `${PREFIXES}/${value('profile') || title.toLowerCase()}/drive_c/users/prospero/AppData/Local`;
  const roots = [...names(local).map(project => `${local}/${project}/Saved/Crashes`),
    ...(value('dir') ? names(value('dir')).map(project => `${value('dir')}/${project}/Saved/Crashes`) : [])];
  const found = roots.flatMap(root => names(root).filter(folder => FileSystem.exists(`${root}/${folder}/CrashContext.runtime-xml`))
    .map(folder => `${root}/${folder}`));
  const seenPath = `${GAMES}/${title}/${CRASHES_SEEN}`;
  const seen = new Set(textOf(seenPath).split('\n').filter(Boolean));
  const fresh = found.filter(path => !seen.has(path));
  if (fresh.length) {
    try { FileSystem.writeFile(seenPath, `${found.join('\n')}\n`, {sync: true}); } catch { /* next time */ }
  }
  return fresh.length > 0;
}

export function refreshWinedebug(titles = gameTitles(), runEnd = lastRunEnd, unrealCrash = newUnrealCrash) {
  const done = [];
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    let end;
    try { end = runEnd(title); } catch { end = null; }
    try { if (end !== 'unhandled' && unrealCrash(title)) end = 'early'; } catch { /* as before */ }
    const next = text.replace(/^winedebug\s*=\s*(.*)$/m, (line, value) => {
      const was = value.trim();
      /* an old default, or an old default with the exception trace, is the current one (with it) */
      const now = OLD_WINEDEBUG.includes(was) ? WINEDEBUG
        : OLD_WINEDEBUG.some(old => was === `${old}${SEH_TRACE}`) ? `${WINEDEBUG}${SEH_TRACE}` : was;
      if ((end === 'unhandled' || end === 'early') && now === WINEDEBUG) return `winedebug = ${WINEDEBUG}${SEH_TRACE}`;
      if (end === 'clean' && now === `${WINEDEBUG}${SEH_TRACE}`) return `winedebug = ${WINEDEBUG}`;
      return now === value.trim() ? line : `winedebug = ${now}`;
    });
    if (next !== text) {
      FileSystem.writeFile(path, next, {sync: true});
      done.push(title);
    }
  }
  if (done.length) note(`winedebug ${WINEDEBUG}: ${done.join(', ')}`);
  return done;
}

// A console's thread keeps its core until it blocks. Games whose threads wait for one another in a loop can so keep every
// core from the thread they wait for, for good: Fallout 4 VR after New Game (674, 682, 688). The shell sees that ("the
// title's loop had no turn", 1.4.5) and since 1.4.6 leaves turns.txt beside entry.ini, which makes the next start's threads
// take turns, as Windows' do. A freeze under 1.4.5 is only in its log, so its mark is made here.
export const TURNS = 'turns.txt';
const STARVED = /the title's loop had no turn for \d+ ms, (\d+)\.\d cores busy meanwhile/;
export function refreshTurns(titles = gameTitles(), runOf = title => lastRunFacts(title)?.text) {
  const done = [];
  for (const title of titles) {
    const mark = `${GAMES}/${title}/${TURNS}`;
    if (FileSystem.exists(mark)) continue;
    let found;
    try { found = STARVED.exec(runOf(title) || ''); } catch { continue; }
    if (!found || Number(found[1]) < 10) continue;
    FileSystem.writeFile(mark, `${found[0]}\n`, {sync: true});
    done.push(title);
  }
  if (done.length) note(`threads take turns: ${done.join(', ')}`);
  return done;
}

// A game whose GPU stops at one place (Stray 759 and 633, "always crash in the same place") leaves radv's report, 10 s
// after the GPU last moved: "radv/ps5: GPU stall: submission 615284 words 1996-3878 did not finish: 37 draws, 0
// dispatches, 55 DMA". The system then ends the title, as the GPU can't stop for it: "suspendPoint timeout 200msec
// (615285)", GPU_FAULT_SUSPENDPOINT_TIMEOUT_IN_RUN_ASYNC in the tile's ends file, the number radv's "AGC has not returned
// from submitting 615285" names. That gives the stuck work as a range, not the draw. The kits' radv (PS5_Mesa
// winsys/ps5, kits 0.28 to 0.48) has RADV_PS5_TRACE: a mark after each draw, and its stall report then names the draw
// that didn't finish ("submission N draw X at word W ... did not finish"), its programs, and whether its index buffer
// and descriptor tables are mapped ("NOT MAPPED"). 8 words a draw, so only from the start after a run that stopped so;
// a run that ends clean takes it out again. A tile the system closed (no end line) keeps it.
export const GPU_TRACE = 'RADV_PS5_TRACE=1';
const GPU_STOPPED = /radv\/ps5: GPU stall: |radv\/ps5: the GPU has not reached submission /;
const GPU_TIMEOUT = /GPU_FAULT_SUSPENDPOINT_TIMEOUT|suspendPoint timeout/;
const ENDS = '/data/ghostvr/ends';
const ENV_ROOM = 12;   // the shell's PW_GAME_DEBUG_ENV_MAX (pc/vrtitle 0001): it drops the lines past it
const envCount = lines => {
  const at = lines.findIndex(line => line.trim() === '[env]');
  if (at < 0) return 0;
  let n = 0;
  for (const line of lines.slice(at + 1)) {
    if (/^\s*\[/.test(line)) break;
    if (line.trim() && !/^\s*[;#]/.test(line)) n++;
  }
  return n;
};

/** Whether a run stopped on the GPU: radv said so in it, or the system's record of how that run's pid ended (the
 * tile's ends file, ps4/payload/tile_ends.c) names the GPU's suspend point timeout. */
export function gpuStopped(run, ends = '') {
  if (!run) return false;
  if (GPU_STOPPED.test(run)) return true;
  const pid = /PW_REPORT\/1 .*?\bpid=(\d+)/.exec(run)?.[1];
  if (!pid || !ends) return false;
  const blocks = String(ends).split(/^(?===\s)/m);
  const mine = blocks.filter(block => new RegExp(`^==\\s+\\S+\\s+pid\\s+${pid}\\s+ended`).test(block)).pop();
  return Boolean(mine && GPU_TIMEOUT.test(mine));
}

export function refreshGpuTrace(titles = gameTitles(), runOf = title => lastRunFacts(title),
  endsOf = title => textOf(`${ENDS}/${title}.txt`)) {
  const on = [], off = [], full = [];
  for (const title of titles) {
    const path = `${GAMES}/${title}/entry.ini`;
    const text = textOf(path);
    if (!text) continue;
    let facts, ends;
    try { facts = runOf(title); } catch { facts = null; }
    if (!facts?.text) continue;
    try { ends = endsOf(title) || ''; } catch { ends = ''; }
    const lines = text.split('\n');
    const has = lines.some(line => line.trim() === GPU_TRACE);
    const stopped = gpuStopped(facts.text, ends);
    let next = null;
    if (stopped && !has) {
      if (envCount(lines) >= ENV_ROOM) { full.push(title); continue; }
      const at = lines.findIndex(line => line.trim() === '[env]');
      next = at < 0 ? [...lines.filter((l, i) => l || i < lines.length - 1), '', '[env]', GPU_TRACE, '']
        : [...lines.slice(0, at + 1), GPU_TRACE, ...lines.slice(at + 1)];
      on.push(title);
    } else if (!stopped && has && facts.end === 'clean') {
      next = lines.filter(line => line.trim() !== GPU_TRACE);
      off.push(title);
    }
    if (next) FileSystem.writeFile(path, next.join('\n'), {sync: true});
  }
  if (on.length) note(`gpu trace on (the last run's GPU stopped; its next stop names the draw): ${on.join(', ')}`);
  if (off.length) note(`gpu trace off (a clean run): ${off.join(', ')}`);
  if (full.length) note(`gpu trace: no room in [env] (${ENV_ROOM} lines): ${full.join(', ')}`);
  return [...on, ...off];
}

// Wine 11.17's wininet (the kit012 runtime) changed a handle's list of children from many threads
// at once with no lock and crashed walking it: Google Earth VR, reports 52, 55, 66, "Unhandled page
// fault ... at wininet.dll+0x36ef5", inside invalidate_handle, after many refused connections.
// pc/winefix builds the same source with the list locked. Only the runtime's own library copy is
// replaced, told by its size (pw020's Wine has another build); Wine loads a builtin from there, not
// from the prefix's system32 (console 11-06: patched prefix copy, stock library copy -> the stock
// image 0x63000 in the game).
const WININET_ZIP = '/app0/data/kit/wininet-fix.zip';
const WININET_STOCK = 371726;

const sizeOf = (dir, name) => {
  try { return FileSystem.readDir(dir).find(entry => entry.name === name)?.size ?? -1; } catch { return -1; }
};

/** The runtimes' and tiles' Wine library folders holding kit012's stock wininet.dll. */
export function wininetTargets() {
  return [...names(RUNTIMES).filter(name => !name.includes('.')).map(name => `${RUNTIMES}/${name}`),
    ...gameTitles().map(title => `${HOMEBREW}/${title}`)].map(folder => `${folder}/win/wine/lib/wine/x86_64-windows`)
    .filter(dir => sizeOf(dir, 'wininet.dll') === WININET_STOCK);
}

async function applyWininetFix() {
  const targets = wininetTargets();
  if (!targets.length || !FileSystem.exists(WININET_ZIP)) return;
  const stage = await staged(WININET_ZIP, 'wininet-fix');
  for (const dir of targets) await tool('copy', {from: stage, to: dir});
  note(`wininet fix: ${targets.length} copies (${targets.map(dir => dir.split('/').slice(0, 5).join('/')).join(', ')})`);
}

// prospero-win moves on (pc/upstream.json, tools/upstream): a tile follows the runtime its method is on
// in this release (entry.js RUNTIME). The runtime downloads in the background as the app starts; a tile
// changes runtime, and only then takes the kit's shell (built for that runtime's Wine), once the runtime
// is all in, so a stopped download leaves every tile as it was. Runtimes no tile names any more go
// afterwards (about 800 MB each).
const lineOf = (text, key) => new RegExp(`^${key}[ \\t]*=[ \\t]*(\\S+)`, 'm').exec(text)?.[1];
const runtimeReady = name => FileSystem.exists(`${RUNTIMES}/${name}/win/wine/lib/wine/x86_64-unix/ntdll.prx`);
/** Whether the runtime PC games use is all here. */
export const runtimeHere = () => runtimeReady(RUNTIME.default);

/** Tiles on a runtime other than the one their method is on now: {title, from, to}. */
export function runtimeMoves(titles = gameTitles(), dataOf = gameData) {
  return titles.map(title => {
    const text = textOf(`${GAMES}/${title}/entry.ini`);
    // a game's own runtime (gamedata.json; RE2 had kit028 until 1.5.4, its pw020 crashed in RADV, 481/529) first
    const appid = lineOf(text, 'steam_appid');
    const own = appid ? dataOf(`steam:${appid}`)?.runtime : null;
    return {title, from: lineOf(text, 'runtime'), to: own || runtimeFor(lineOf(text, 'method'))};
  }).filter(move => move.from && move.from !== move.to);
}

/** Moves the tiles whose runtime is in; returns the moved titles. */
export function switchRuntimes(moves = runtimeMoves(), ready = runtimeReady) {
  const done = [];
  for (const {title, from, to} of moves) {
    if (!ready(to)) continue;
    const path = `${GAMES}/${title}/entry.ini`;
    FileSystem.writeFile(path, textOf(path).replace(/^runtime[ \t]*=.*$/m, `runtime = ${to}`), {sync: true});
    done.push(`${title} ${from}->${to}`);
  }
  if (done.length) note(`runtime: ${done.join(', ')}`);
  return done;
}

/** prospero-win runtimes (a folder with Wine's ntdll) that no tile names, other than the current one: a
 * kept runtime (pw020 for REFramework, kit012 for Quest) comes down again when a game needs it, rather
 * than holding 800 MB on every console. Never another kind of folder kept there (Venture, for Quest
 * games, is a Windows program's folder). */
export function retiredRuntimes(titles = gameTitles(), ready = runtimeReady) {
  const used = new Set([RUNTIME.default,
    ...titles.map(title => lineOf(textOf(`${GAMES}/${title}/entry.ini`), 'runtime'))]);
  return names(RUNTIMES).filter(name => !name.includes('.') && !used.has(name) && ready(name));
}

async function moveRuntimes() {
  for (const to of new Set(runtimeMoves().map(move => move.to))) {
    try {
      await ensureRuntime(to, () => {});
    } catch (error) {
      note(`runtime ${to}: ${error?.message || error}`);
    }
  }
  switchRuntimes();
  if (runtimeMoves().length) return;
  for (const name of retiredRuntimes()) {
    const retired = `${TRASH}/runtime-${name}-${Date.now()}`;
    FileSystem.mkdir(TRASH, {recursive: true});
    FileSystem.rename(`${RUNTIMES}/${name}`, retired);
    await tool('rmtree', {path: retired});
    note(`runtime ${name} removed (no tile uses it)`);
  }
}

// Quest games run in Venture (entry.js VENTURE), which was only fetched as a tile was made: a Quest tile already on
// Home kept the Venture it started with, and with it every fix of a later one (The Thrill of the Fight 2, 12-16: it
// stopped on an Android class 0.2.0.1 has no version of). Now it comes down as the app starts when a Quest tile is
// there, the tiles change to it once it is all in, and the folders no tile names go.
const ventureOf = title => /^dir[ \t]*=.*\/(venture-[^/\s]+)[ \t]*$/m.exec(textOf(`${GAMES}/${title}/entry.ini`))?.[1];

/** Quest tiles on a Venture other than this release's: {title, from}. */
export function ventureMoves(titles = gameTitles()) {
  return titles.map(title => ({title, from: ventureOf(title)})).filter(move => move.from && move.from !== VENTURE);
}

/** Moves them when it is in; returns the moved titles. */
export function switchVenture(moves = ventureMoves(), ready = () => FileSystem.exists(`${RUNTIMES}/${VENTURE}/${VENTURE_EXE}`)) {
  if (!moves.length || !ready()) return [];
  for (const {title} of moves) {
    const path = `${GAMES}/${title}/entry.ini`;
    FileSystem.writeFile(path, textOf(path).replace(/^(dir[ \t]*=.*\/)venture-[^/\s]+[ \t]*$/m, `$1${VENTURE}`), {sync: true});
  }
  const done = moves.map(({title, from}) => `${title} ${from}->${VENTURE}`);
  note(`venture: ${done.join(', ')}`);
  return done;
}

/** Venture folders that no tile starts and that aren't this release's. */
export function retiredVentures(titles = gameTitles()) {
  const used = new Set([VENTURE, ...titles.map(ventureOf)]);
  return names(RUNTIMES).filter(name => /^venture-[^.]+$/.test(name) && !used.has(name));
}

// The player's data folders beside a Quest game's APK (queststorage.js). A Meta sign-in gives its games another storage.
const questStorage = () => refreshQuestStorage(gameTitles(), PREFIXES);
/** A Quest tile just made (install.js): its links before its first start. Puzzling Places (757) had none until the app
 * started again, so its first starts copied its expansion files one by one behind a black screen. */
export function refreshQuestTile(title) {
  try { return refreshQuestStorage([title], PREFIXES); } catch (error) { note(`quest storage: ${error?.message || error}`); return []; }
}
let followsMeta = false;
function followMeta() {
  if (followsMeta) return;
  followsMeta = true;
  subscribeMeta(() => {
    try { questStorage(); } catch (error) { note(`quest storage: ${error?.message || error}`); }
  });
}

/** The Venture a console already has, or just fetched, gets this app's shim, so a fix in it needs no 78 MB download. */
export async function freshenVenture() {
  const home = `${RUNTIMES}/${VENTURE}`;
  if (!FileSystem.exists(`${home}/${VENTURE_EXE}`) || !FileSystem.exists(QUEST_FIX_ZIP) || textOf(`${home}/${FIX_MARK}`) === FIX) return false;
  try {
    await tool('copy', {from: await staged(QUEST_FIX_ZIP, 'quest-fix'), to: home});
    FileSystem.writeFile(`${home}/${FIX_MARK}`, FIX, {sync: true});
    note(`venture: fix ${FIX}`);
    return true;
  } catch (error) {
    note(`venture: fix ${FIX}: ${error?.message || error}`);
    return false;
  }
}

async function moveVenture() {
  if (gameTitles().some(ventureOf)) await ensureRuntime(VENTURE, () => {}, VENTURE_EXE);
  switchVenture();
  for (const name of retiredVentures()) {
    const retired = `${TRASH}/runtime-${name}-${Date.now()}`;
    FileSystem.mkdir(TRASH, {recursive: true});
    FileSystem.rename(`${RUNTIMES}/${name}`, retired);
    await tool('rmtree', {path: retired});
    note(`${name} removed (no tile uses it)`);
  }
}

// The shell (eboot.bin and its helpers, kit shell.zip) is unpacked into a tile only when the tile is
// made, so a shell fix never reached a tile already on Home (gbe_fork's settings are written by it:
// HARD BULLET's "Not Logged On"). Each tile's mark names the shell.zip it has, by the zip's size.
const SHELL_MARK = '.ghostvr-shell';
const shellLevel = () => String(sizeOf('/app0/data/kit', 'shell.zip'));

/** A tile's own copy of Wine (414 MB, the console's storage has no hard links) goes once the tile has
 * the kit's shell, which loads Wine from the runtime's folder when app0/win isn't there (console 11-08:
 * Google Earth ran on kit012's copy, the same as on its own). Only when that runtime's Wine is there. */
export async function reclaimTileWine(titles = gameTitles(), level = shellLevel()) {
  const done = [];
  if (level === '-1') return done;
  for (const title of titles) {
    const tile = `${HOMEBREW}/${title}`;
    if (!FileSystem.exists(`${tile}/win`) || textOf(`${tile}/${SHELL_MARK}`).trim() !== level) continue;
    const runtime = /^runtime[ \t]*=[ \t]*(\S+)/m.exec(textOf(`${GAMES}/${title}/entry.ini`))?.[1];
    if (!runtime || !FileSystem.exists(`${RUNTIMES}/${runtime}/${NTDLL}/ntdll.prx`) ||
        !FileSystem.exists(`${RUNTIMES}/${runtime}/${OPEN_MARK}`)) continue;
    await tool('rmtree', {path: `${tile}/win`});
    done.push(title);
  }
  if (done.length) note(`Wine: ${done.length} tile copies removed, each tile uses its runtime's (${done.join(', ')})`);
  return done;
}

/** Tiles whose shell isn't the kit's, among those on their runtime (the kit's shell is built for it). */
export function shellBehind(titles = gameTitles(), level = shellLevel()) {
  if (level === '-1') return [];
  const moving = new Set(runtimeMoves(titles).map(move => move.title));
  return titles.filter(title => !moving.has(title)).map(title => `${HOMEBREW}/${title}`)
    .filter(tile => FileSystem.exists(`${tile}/eboot.bin`) && textOf(`${tile}/${SHELL_MARK}`).trim() !== level);
}

/** Tiles made before 1.0 have no pic0.dds, and Home shows a background only from a DDS like a retail
 * install's (Imperfect, 11-16): each gets one from the art it kept, written into its sce_sys and the
 * console's copy in /user/appmeta, once. Home only takes a title's background in when the title is
 * installed (console 11-16: the files in appmeta changed nothing until then), so an installed tile's
 * record goes and ShadowMount installs it again when this app closes, as for new art. */
export async function applyBackdrops(titles = gameTitles()) {
  const done = [], again = [];
  for (const title of titles) {
    const tile = `${HOMEBREW}/${title}`, home = `${GAMES}/${title}`;
    if (!FileSystem.exists(`${tile}/sce_sys/param.json`) || FileSystem.exists(`${tile}/sce_sys/pic0.dds`)) continue;
    let record = null;
    try { record = JSON.parse(textOf(`${home}/game.json`)); } catch { record = null; }
    const game = record?.key ? gameByKey(record.key) : null;
    const art = {};
    for (const name of ['cover', 'hero']) if (FileSystem.exists(`${home}/art/${name}.jpg`)) art[name] = `${home}/art/${name}.jpg`;
    await tool('art', {out: `${tile}/sce_sys`, color: typeOf(game).color, ...art, title});
    done.push(title);
    if (await registration(title).catch(() => null) === 'ready') {
      await tool('remove', {title});
      again.push(title);
    }
  }
  if (done.length) note(`backgrounds: ${done.join(', ')}${again.length ? `; installs again when the app closes: ${again.join(', ')}` : ''}`);
  return done;
}

async function applyShellFix() {
  const level = shellLevel();
  const tiles = shellBehind(gameTitles(), level);
  if (!tiles.length) return;
  const stage = await staged(SHELL, `shell-${level}`);
  for (const tile of tiles) {
    await tool('copy', {from: stage, to: tile});
    FileSystem.writeFile(`${tile}/${SHELL_MARK}`, level, {sync: true});
  }
  note(`shell ${level}: ${tiles.map(tile => tile.slice(tile.lastIndexOf('/') + 1)).join(', ')}`);
}

// Runs of the fix go one after another. A tile made while the start's run was still laying files began a second one
// over the same folders, and each took the other's files away (605, 661: "openvr_api.dll -> vrclient_x64.dll: No such
// file"). The second starts when the first is done, and sees what it left; callers that ask while one waits share it.
let lastFix = Promise.resolve(), nextFix = null, fixRunning = false, fixRan = false;

/** Brings every runtime, tile and OpenVR game up to FIX; run as the app starts and before a tile is made. */
export function applyRuntimeFix() {
  if (!ON_CONSOLE) return Promise.resolve();
  if (!nextFix) {
    const run = lastFix.then(async () => {
      nextFix = null;
      fixRunning = true;
      try {
        await bringUpToFix();
      } finally {
        fixRunning = false;
        fixRan = true;
      }
    });
    nextFix = run;
    lastFix = run.catch(error => note(`fix ${FIX}: ${error?.message || error}`));
  }
  return nextFix;
}

const FIX_WAIT_MS = 3 * 60 * 1000;

/** Before a tile starts: waits for the fix if this start of the app hasn't finished it. Starting a game closes the
 * app, which cut the fix off: a player who updated and pressed Play at once kept the old runtime, and the new
 * version's fix for their game with it (666). onWait tells them when it takes more than a moment; a fix that hangs
 * doesn't keep them from playing. Resolves true when it had to wait. */
export async function fixBeforeStart(onWait = () => {}, limit = FIX_WAIT_MS) {
  if (!ON_CONSOLE || (fixRan && !fixRunning && !nextFix)) return false;
  const run = fixRunning && !nextFix ? lastFix : applyRuntimeFix().catch(() => {});
  let told = null, stop = null;
  const late = new Promise(done => { stop = setTimeout(() => { note(`fix ${FIX}: still going after ${limit / 1000} s, the game starts without it`); done(); }, limit); });
  told = setTimeout(onWait, 400);
  try {
    await Promise.race([run, late]);
  } finally {
    clearTimeout(told);
    clearTimeout(stop);
  }
  return true;
}

async function bringUpToFix() {
  followMeta();
  try {
    openRuntimes();   // first: the tiles' own Wine only goes once their runtime's loads
  } catch (error) {
    note(`runtime files: ${error?.message || error}`);
  }
  try {
    openSharedFolders();
  } catch (error) {
    note(`shared folders: ${error?.message || error}`);
  }
  try {
    await openMods();
  } catch (error) {
    note(`mods folder: ${error?.message || error}`);
  }
  try {
    pruneStages();
  } catch (error) {
    note(`cache: ${error?.message || error}`);
  }
  try {
    await applyWininetFix();
  } catch (error) {
    note(`wininet fix: ${error?.message || error}`);
  }
  try {
    await moveRuntimes();
  } catch (error) {
    note(`runtime move: ${error?.message || error}`);
  }
  try {
    await moveVenture();
  } catch (error) {
    note(`venture move: ${error?.message || error}`);
  }
  try {
    await applyShellFix();
    await reclaimTileWine();
  } catch (error) {
    note(`shell fix: ${error?.message || error}`);
  }
  try {
    await applyBackdrops();
  } catch (error) {
    note(`backgrounds: ${error?.message || error}`);
  }
  for (const [what, step] of [['profiles.lst', () => listTilesInIndex()], ['winedebug', () => refreshWinedebug()], ['turns', () => refreshTurns()], ['gpu trace', () => refreshGpuTrace()], ['dxvk', () => refreshDxvk()], ['textures', () => refreshTextures(gameTitles())],
    ['overrides', () => refreshOverrides()], ['serious engine', () => refreshSeriousAgs()], ['sound', () => refreshSound()], ['quest rate', () => refreshQuestRate()], ['RE Engine size', () => refreshRefwCap()], ['venture names', () => refreshVentureNames()], ['launch', () => refreshLaunchArgs()], ['settings', () => refreshSettings()], ['program home', () => refreshProgramHome()], ['script extenders', () => refreshExtended()], ['add-on', () => refreshAddon()], ['turbo', () => gameTitles().forEach(title => turboOnce(title))], ['eyes', () => gameTitles().forEach(syncEyes)], ['graphics', () => gameTitles().forEach(title => syncGraphics(title))], ['first person', () => gameTitles().forEach(syncFirstPerson)],
    ['steam online', () => sweepOnline(gameTitles())], ['quest storage', questStorage]]) {
    try {
      step();
    } catch (error) {
      note(`${what}: ${error?.message || error}`);
    }
  }
  try {
    await refreshDotnet();
  } catch (error) {
    note(`.NET launchers: ${error?.message || error}`);
  }
  try {
    await placeCaptureHelper();
  } catch (error) {
    note(`stream: capture helper: ${error?.message || error}`);
  }
  const {runtimes, games} = behind();
  if (!runtimes.length && !games.length) return;
  const done = [], failed = [];
  const nameOf = path => path.slice(path.lastIndexOf('/') + 1);
  // One that fails (a game's drive gone, a full disk) leaves the others theirs, and is tried again at the next start.
  const each = async (name, step) => {
    try {
      done.push(await step());
    } catch (error) {
      failed.push(`${name}: ${error?.message || error}`);
    }
  };
  try {
    if (runtimes.length && FileSystem.exists(FIX_ZIP)) {
      const stage = await staged(FIX_ZIP, 'runtime-fix');
      for (const folder of runtimes) await each(nameOf(folder), async () => {
        // read before anything is copied
        const modules = UNIX_FIXES.map(name => [name, unixFixFor(stage, folder, name)]).filter(([, from]) => from);
        const pe = PE_FIXES.map(([arch, name]) => [arch, name, peFixFor(stage, folder, arch, name)]).filter(([, , from]) => from);
        await tool('copy', {from: `${stage}/win`, to: `${folder}/win`});
        // the prefix update the shell lays at every start: 32-bit wineopenxr.dll in syswow64 (515)
        if (FileSystem.exists(`${stage}/pcvr`) && FileSystem.exists(`${folder}/pcvr`)) await tool('copy', {from: `${stage}/pcvr`, to: `${folder}/pcvr`});
        const addons = addonFixesFor(stage, folder);
        for (const [from, to] of addons) await tool('copy', {from, to});
        for (const [, from] of modules) await tool('copy', {from, to: `${folder}/${NTDLL}`});
        for (const [arch, , from] of pe) await tool('copy', {from, to: `${folder}/${PE_DIR}/${arch}`});
        const own = await patchDlls(folder);
        FileSystem.writeFile(`${folder}/win/${FIX_MARK}`, FIX, {sync: true});
        return [nameOf(folder), ...modules.map(([name]) => name), ...addons.map(([from]) => nameOf(from)),
          ...new Set([...pe, ...own].map(([arch, name]) => `${arch === 'i386-windows' ? '32-bit ' : ''}${name}`))].join(' ');
      });
    }
    if (games.length) {
      const oc = games.some(game => game.dlls.length || game.left32) && FileSystem.exists(OC_ZIP) ? await staged(OC_ZIP, 'opencomposite') : null;
      const oc32 = games.some(game => game.dlls.length || game.left32) && FileSystem.exists(OC32_ZIP) ? await staged(OC32_ZIP, 'opencomposite32') : null;
      const refw = games.some(game => game.refw) && FileSystem.exists(REFW_ZIP) ? await staged(REFW_ZIP, 'refw-settings') : null;
      const loader = games.some(game => uevrLoaderDirs(game).length) && FileSystem.exists(UEVR_LOADER_ZIP) ? await staged(UEVR_LOADER_ZIP, 'uevr-loader') : null;
      const scripts = games.some(game => game.uevr.length) && FileSystem.exists(UEVR_SCRIPTS_ZIP) ? await staged(UEVR_SCRIPTS_ZIP, 'uevr-scripts') : null;
      for (const game of games) await each(game.title, async () => {
        const parts = [];
        if (game.left32 && oc32) game.dlls.push(...await openVr32Left(game.title));
        const x86 = new Set();
        for (const dll of game.dlls) {
          const dir = dll.includes('/') ? dll.slice(0, dll.lastIndexOf('/')) : '';
          // the DLL there now is ours (or the 32-bit game's own, kept beside it): its machine picks the build
          const own = `${game.dir}/${dll}`;
          const bits32 = await is32Bit(FileSystem.exists(`${own}${ORIGINAL}`) ? `${own}${ORIGINAL}` : own);
          const from = bits32 ? oc32 : oc;
          if (!from) continue;
          if (bits32) x86.add(dll);
          await tool('copy', {from, to: dir ? `${game.dir}/${dir}` : game.dir});
          parts.push(bits32 ? '32-bit OpenComposite' : 'OpenComposite');
          if (OPENVR_0911.test(dir) && markOpenVr0911(`${game.dir}/${dir}/opencomposite.ini`)) parts.push('OpenVR 0.9.11');
        }
        if (oc && game.dlls.length && await placeOpenVrRuntime(game, oc, x86.size ? oc32 : null)) parts.push('OpenVR runtime path');
        if (refw && game.refw) {
          FileSystem.writeFile(`${game.dir}/${game.refw}`, FileSystem.readFile(`${refw}/ps5vr_settings.lua`), {sync: true});
          parts.push('settings script');
          if (FileSystem.exists(`${refw}/${REFW_PLUGIN}`)) { // beside the script's reframework folder
            const plugins = `${game.dir}/${game.refw.slice(0, -REFW_SETTINGS.length)}reframework/plugins`;
            FileSystem.mkdir(plugins, {recursive: true});
            await tool('copy', {from: refw, to: plugins, names: REFW_PLUGIN});
            parts.push('REFramework menu in the headset');
          }
        }
        if (game.uevr.length) {
          if (writeUevrScripts(game.title)) parts.push(game.own ? 'UEVR settings (the game\u2019s own graphics)' : 'UEVR settings');
          if (uevrDpadOnce(game.title)) parts.push('UEVR d-pad by the head');
          if (uevrFrameLagOnce(game.title)) parts.push('UEVR r.OneFrameThreadLag 0');
          if (scripts && await layUevrScripts(game.title, readJson(`${GAMES}/${game.title}/game.json`), scripts)) parts.push('UEVR scripts');
        }
        for (const dir of loader ? uevrLoaderDirs(game) : []) {
          await tool('copy', {from: loader, to: dir});
          parts.push('UEVR loader');
        }
        if (loader && uevrLoaderDirs(game).length && await placeUevrLoaderInPrefix(game.title, uevrLoaderDirs(game))) parts.push('UEVR loader in the prefix');
        FileSystem.writeFile(`${GAMES}/${game.title}/${FIX_MARK}`, FIX, {sync: true});
        return `${game.title} ${parts.join(' + ') || 'nothing to lay'}`;
      });
    }
  } catch (error) {
    failed.push(error?.message || String(error));   // a kit zip that didn't unpack
  }
  if (done.length) note(`fix ${FIX}: ${done.join(', ')}`);
  if (failed.length) note(`fix ${FIX}: not done: ${failed.join('; ')}`);
}

// The PC runtime (Wine, the prefix template, PS5XR; about 800 MB unpacked). On a player's console it
// comes from the release's own files the first time a PC game needs it: runtimes.json, which
// engine/release.py writes with each file's size and SHA-256. It is unpacked beside its place and
// renamed in, so a stopped download never looks like a runtime; a newer release's runtime replaces it.
const fetching = {};
function ensureRuntime(name, progress, probe = 'win') {
  fetching[name] ||= fetchRuntime(name, progress, probe)
    .then(async answer => { if (name === VENTURE) await freshenVenture(); return answer; })
    .finally(() => { delete fetching[name]; });
  return fetching[name];
}

async function fetchRuntime(name, progress, probe) {
  const root = `${RUNTIMES}/${name}`;
  const mark = `${root}/.ghostvr-runtime`;
  const files = RELEASE.runtimes?.[name];
  // The PC runtimes are marked with the release they came from: a runtime kept from an older release
  // (pc/upstream.json keep) lists its parts by full URL and its mark is that release's tag, so a newer app
  // doesn't download it again. Venture (published with a later release, its files named by version) is
  // marked with its file names, so a new Venture build replaces the old one.
  const version = probe !== 'win' ? (files || []).map(file => file.name).join(' ') || RELEASE.tag
    : files?.[0]?.url ? files[0].url.split('/').slice(-2, -1)[0] : RELEASE.tag;
  if (FileSystem.exists(`${root}/${probe}`) && (!FileSystem.exists(mark) || textOf(mark) === version)) return;
  if (!ON_CONSOLE) return;
  if (!files?.length) throw new Error(`Ghost VR’s ${probe === 'win' ? 'PC runtime' : 'Quest runtime'} (${name}) isn’t on this console`);
  const folder = `${DATA_DIR}/downloads`;
  FileSystem.mkdir(folder, {recursive: true});
  const total = files.reduce((sum, file) => sum + file.bytes, 0);
  // the zips, and the runtime unpacked beside its place (about twice the zips)
  needSpace(DATA_DIR, total * 3, `Ghost VR\u2019s ${probe === 'win' ? 'PC runtime' : 'Quest runtime'}`);
  let before = 0;
  const zips = [];
  for (const file of files) {
    const destination = `${folder}/${file.name}`;
    const task = Downloads.enqueue({url: file.url || `${RELEASE.base}/${file.name}`, destination, rejectHtml: true,
      recoverCompleted: true, expectedBytes: file.bytes, sha256: file.sha256});
    const off = task.subscribe(snap => progress(0.4 + 0.12 * (before + (snap.written || 0)) / total));
    try { await task.done; } finally { off(); }
    before += file.bytes;
    zips.push(destination);
  }
  // The unpacker only writes into a folder that isn't there yet, so each part gets its own and the
  // later parts are moved into the first one's tree. It makes that folder with one mkdir, so the
  // runtimes folder has to be there already: a console that never had a runtime has none (0.9.1).
  const stage = `${root}.part`;
  const pieces = zips.map((zip, index) => (index ? `${stage}-${index + 1}` : stage));
  for (const piece of pieces) if (FileSystem.exists(piece)) FileSystem.removeTree(piece);
  FileSystem.mkdir(RUNTIMES, {recursive: true});
  for (const [index, zip] of zips.entries()) {
    await Archives.extract({sources: [zip], destination: pieces[index], maxBytes: 4 * 1024 ** 3}).done;
    for (const entry of names(pieces[index])) if (entry.startsWith('.ps5-react')) FileSystem.remove(`${pieces[index]}/${entry}`);
  }
  for (const piece of pieces.slice(1)) {
    mergeInto(piece, stage);
    FileSystem.removeTree(piece);
  }
  FileSystem.writeFile(`${stage}/.ghostvr-runtime`, version, {sync: true});
  FileSystem.writeFile(`${stage}/${OPEN_MARK}`, String(openTree(stage)), {sync: true});
  const retired = `${TRASH}/runtime-${name}-${Date.now()}`;
  if (FileSystem.exists(root)) {
    FileSystem.mkdir(TRASH, {recursive: true});
    FileSystem.rename(root, retired);
  }
  FileSystem.rename(stage, root);
  if (FileSystem.exists(retired)) await tool('rmtree', {path: retired});
  for (const zip of zips) for (const path of [zip, `${zip}.complete`, `${zip}.resume`]) if (FileSystem.exists(path)) FileSystem.remove(path);
  note(`runtime ${name} ${version} installed`);
}

/** A new entry.ini with the picture size (picture.js), its width (picturewidth.js), the hand angle and turn (handangle.js)
 * and the texture filtering (textures.js) the player set on the tile. */
export function withPlayersOwn(text, title) {
  const scale = pictureScale(title), angle = handOffset(title), turn = handTurn(title), width = pictureWidth(title);
  const wide = width ? withPictureWidth(text, width) : text;
  const sized = scale ? withPictureScale(wide, scale) : wide;
  const angled = angle === null ? sized : withHandOffset(sized, angle);
  return withPlayersTextures(turn === null ? angled : withHandTurn(angled, turn), title);
}

async function buildTile(game, record, title, progress) {
  const home = `${GAMES}/${title}`;
  const tile = `${HOMEBREW}/${title}`;
  FileSystem.mkdir(`${home}/art`, {recursive: true});
  FileSystem.mkdir(HOMEBREW, {recursive: true});

  // What Home shows of a tile. ShadowMount copies it in at install only, so a change needs a new install.
  const faceOf = () => [`${tile}/sce_sys/param.json`, `${home}/art/cover.jpg.url`, `${home}/art/hero.jpg.url`].map(textOf).join('\n');
  const face = faceOf();
  const installed = record.tile ? await registration(title).catch(() => null) === 'ready' : false;

  // Stream to headset (remote.js) is the player's: a tile made again keeps it, as it does their picture and hands.
  const streaming = streams(title);
  // Steam online (steamonline.js) is the player's too: a tile made again keeps it.
  const entry = withSteamOnline(makeEntry(game, {...record, tile: title}, RUNTIMES), isOnline(game), directCalls(game, record));
  if ((prefs.tvSound || streaming) && !entry.env.includes(TV_SOUND)) entry.env = [...entry.env, TV_SOUND];
  // First in [env]: the shell keeps at most 12 lines and drops the rest.
  if (streaming && !entry.env.includes(STREAM_ENV)) entry.env = [STREAM_ENV, ...entry.env];
  // The GPU trace after a run that stopped there (refreshGpuTrace) stays, as the run it waits for hasn't come yet.
  if (textOf(`${home}/entry.ini`).split('\n').some(line => line.trim() === GPU_TRACE) && !entry.env.includes(GPU_TRACE)
    && entry.env.length < ENV_ROOM) entry.env = [GPU_TRACE, ...entry.env];
  const ini = withPlayersOwn(entryIni(entry), title);
  FileSystem.writeFile(`${home}/entry.ini`, ini, {sync: true});
  refreshSeriousAgs([title]);
  // a new tile: the prefix the game's last Remove kept, before anything of ours goes into the tile's own
  if (!record.tile) takeKeptPrefix(title, game);
  await placeUevrLoaderInPrefix(title, uevrLoaderDirs({dir: record.dir, uevr: uevrHomes(record)}));
  progress(0.1);

  const hero = (await loadHero(game))?.hero;
  const art = {cover: await fetchArt(coverOf(game)?.uri, `${home}/art/cover.jpg`), hero: await fetchArt(hero, `${home}/art/hero.jpg`)};
  progress(0.3);

  if (!FileSystem.exists(tile)) {
    await Archives.extract({sources: [SHELL], destination: tile, maxBytes: 64 * 1024 * 1024}).done;
    FileSystem.writeFile(`${tile}/${SHELL_MARK}`, shellLevel(), {sync: true});
  }
  FileSystem.mkdir(`${tile}/sce_sys`, {recursive: true});
  FileSystem.writeFile(`${tile}/entry.ini`, ini, {sync: true});
  progress(0.4);

  await ensureRuntime(entry.runtime, progress);
  // A Quest game: Venture too (about 90 MB), beside the PC runtime it runs on.
  if (record.method === 'quest') await ensureRuntime(VENTURE, progress, VENTURE_EXE);
  await applyRuntimeFix();
  // The shell loads Wine from the runtime's folder (0.9.10): no 414 MB copy per tile.
  const wine = `${RUNTIMES}/${entry.runtime}/win`;
  if (!FileSystem.exists(wine) && ON_CONSOLE) throw new Error(`Ghost VR’s PC runtime (${entry.runtime}) isn’t on this console`);
  progress(0.6);

  await tool('art', {out: `${tile}/sce_sys`, color: typeOf(game).color, ...art, title});
  // Last: to ShadowMount's scan a folder with a param.json is a title, finished or not.
  FileSystem.writeFile(`${tile}/sce_sys/param.json`, paramJson(game, title), {sync: true});
  openToAll(tile);
  progress(0.8);

  await tool('allow', {list: ALLOW_LIST, titles: gameTitles().join(' ')});
  // Before Home shows it (register waits up to 20 seconds for that): starting the game from there closes this app.
  FileSystem.writeFile(`${home}/game.json`, `${JSON.stringify({...record, tile: title})}\n`, {sync: true});
  turboOnce(title);
  if (installed && faceOf() !== face) {
    // Only the console's record goes, not the folder: ShadowMount installs it again when this app
    // closes, as it does a new tile, and gv-tool's launch waits for that.
    note(`tile ${title}: new name or art, installs again when the app closes`);
    await tool('remove', {title});
  } else {
    await register(title);
  }
  progress(1);
}

// --- remove --------------------------------------------------------------------------------------

/** Takes the tile away; the game's folder is the caller's. */
/** Takes a title off the console: ShadowMount's source, its folder and, when it's there, Home's tile. */
export async function retireTitle(title, {onHome = true} = {}) {
  const tile = `${HOMEBREW}/${title}`;
  await shadowMount('/api/v1/manual/remove', {path: tile}).catch(error => note(`manual remove: ${error.message}`));
  FileSystem.mkdir(TRASH, {recursive: true});
  const retired = `${TRASH}/${title}-${Date.now()}`;
  if (FileSystem.exists(tile)) FileSystem.rename(tile, retired);
  if (onHome) await tool('remove', {title});
  if (FileSystem.exists(retired)) await tool('rmtree', {path: retired});
}

export async function removeTile(title) {
  try { keepPrefix(title); } catch (error) { note(`remove ${title}: prefix: ${error?.message || error}`); }
  await retireTitle(title);
  await tool('rmtree', {path: `${GAMES}/${title}`});
  await tool('allow', {list: ALLOW_LIST, titles: gameTitles().join(' ')});
}
