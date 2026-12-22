// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Share my fix: a game that plays properly because of something its player changed on its page. The change goes to
// theghostonline.dev as settings, never as files or text that runs, a reviewer looks at it, and then it's in the
// community feed (modfeed.js, kind "settings") for everyone with that game: one press to use, one to undo.
//   What a fix can hold: launch arguments, the program, Steam's version, the picture's size and width and the hand angle of a PC
// game, the options changed in UEVR, or a PS4 game's settings for TGOVR. fixFields says what each may be, here and on
// the site (tools/gvr_desk.py fix_fields; tests/app/test_sharefix.mjs holds the two against each other).
//   Using one keeps what was there before, so undoing it brings back that and not a default.
import {FileSystem, Http} from '@ps5-react/core';
import {customArgsOf, setCustomArgs, uevrHomes, uevrPersistentDir} from './tiles.js';
import {HAND_OFFSETS, handOffset, handOffsetWords, withHandOffset} from './handangle.js';
import {PICTURE_SIZES, pictureScale, withPictureScale} from './picture.js';
import {PICTURE_WIDTHS, pictureWidth, withPictureWidth} from './picturewidth.js';
import {ASTRO_EXTRAS, ASTRO_ID, ASTRO_OPTIONS, HAND_ANGLE, SHARPEN, SMOOTH, setTitleSetting, titleSetting} from './titlesettings.js';
import {steamVersions} from './install.js';
import {UEVR_DEFAULTS, UEVR_PROFILE, sameValue, uevrOptions, withUevrOptions} from './uevr.js';
import {withoutEyes} from './eyes.js';
import {consoleFirmware} from './reports.js';
import {firmwareOf} from './payloadmods.js';
import {checkFixesWith, feedMod, feedMods} from './modfeed.js';
import {gameByPs4, isConsoleGame} from '../catalog/index.js';
import {consoleId} from './works.js';
import {deadline} from './net.js';
import {DATA_DIR, note, prefs, setPref} from './state.js';
import {VERSION} from '../version.js';

const SERVER = 'https://theghostonline.dev/gvr/v1';
const GAMES = `${DATA_DIR}/games`;
const textOf = path => { try { return FileSystem.exists(path) ? FileSystem.readFile(path) : ''; } catch { return ''; } };
const recordOf = tile => { try { return JSON.parse(textOf(`${GAMES}/${tile}/game.json`)); } catch { return null; } };

// UEVR's options in words, for the ones that are a number (UEVR_DEFAULTS, uevr.js).
const AIMS = ['the game', 'the head', 'the right controller', 'the left controller', 'both hands, right first', 'both hands, left first'];
const UEVR_WORDS = {
  VR_RenderingMethod: ['native stereo', 'synchronized sequential', 'alternating'], VR_SyncedSequentialMethod: ['skip tick', 'skip draw'],
  VR_SynchronizationMode: ['early', 'late', 'very late'], VR_AimMethod: AIMS, VR_MovementOrientation: AIMS,
};
/** Where a UEVR game's options are: the profile beside the game, and the copy UEVR reads and writes once it has run. */
function uevrFiles(tile) {
  const record = recordOf(tile);
  const home = record ? uevrHomes(record)[0] : null;
  if (home == null) return null;
  const laid = `${record.dir}/${home ? `${home}/` : ''}${UEVR_PROFILE}/config.txt`;
  const folder = uevrPersistentDir(tile);
  const used = folder && FileSystem.exists(`${folder}/config.txt`) ? `${folder}/config.txt` : null;
  return {laid, used};
}

// --- what a fix may hold --------------------------------------------------------------------------

const SCALES = PICTURE_SIZES.filter(Boolean), WIDTHS = PICTURE_WIDTHS.filter(Boolean), ANGLES = HAND_OFFSETS.filter(Boolean);
const ANY_PS4 = [SHARPEN, SMOOTH, HAND_ANGLE], ONLY_ASTRO = [ASTRO_EXTRAS, ...ASTRO_OPTIONS];
const TITLE = Object.fromEntries([...ANY_PS4, ...ONLY_ASTRO].map(setting => [setting.file, setting]));
const FIELDS = ['args', 'exe', 'branch', 'scale', 'width', 'hands', 'title', 'uevr'];
const text = (value, shape) => typeof value === 'string' && shape.test(value);
const isObject = value => Boolean(value) && typeof value === 'object' && !Array.isArray(value);

/** Whether `fix` is settings the app may put on these games, and nothing else. */
export function fixFields(fix, games) {
  if (!isObject(fix) || !Object.keys(fix).length || Object.keys(fix).some(name => !FIELDS.includes(name)) || !games?.length) return false;
  if ('title' in fix) {
    return games.every(key => key.startsWith('ps4:')) && Object.keys(fix).length === 1 && isObject(fix.title) && Object.keys(fix.title).length > 0
      && Object.entries(fix.title).every(([file, value]) => Object.hasOwn(TITLE, file) && value !== null && TITLE[file].values.includes(value)
        && (ANY_PS4.includes(TITLE[file]) || games.every(key => key === gameByPs4(ASTRO_ID)?.k)));
  }
  return !games.some(key => /^ps[45]:/.test(key))
    && (!('args' in fix) || (text(fix.args, /^[\x20-\x7e]{1,500}$/) && fix.args === fix.args.trim().replace(/ {2,}/g, ' ')))
    && (!('exe' in fix) || (text(fix.exe, /^[\w .()+&'-]+(\/[\w .()+&'-]+)*\.exe$/i) && !fix.exe.split('/').includes('..') && fix.exe.length <= 240))
    && (!('branch' in fix) || text(fix.branch, /^[\w.-]{1,64}$/))
    && (!('scale' in fix) || SCALES.includes(fix.scale)) && (!('width' in fix) || WIDTHS.includes(fix.width))
    && (!('hands' in fix) || ANGLES.includes(fix.hands))
    && (!('uevr' in fix) || (isObject(fix.uevr) && Object.keys(fix.uevr).length > 0 && Object.keys(fix.uevr).length <= 60
    && Object.entries(fix.uevr).every(([key, value]) => /^(VR|UI|UObjectHook)_\w{1,70}$/.test(key) && text(value, /^-?[\w.]{1,40}$/))));
}
checkFixesWith(fixFields);

const spaced = name => name.replace(/^(VR|UI|UObjectHook)_/, '').replace(/_/g, ' ').replace(/([a-z])([A-Z])/g, '$1 $2').replace(/([A-Z]+)([A-Z][a-z])/g, '$1 $2');
const short = value => (/^-?\d+\.\d+$/.test(value) ? String(Number(value)) : value === 'true' ? 'on' : value === 'false' ? 'off' : value);
/** A fix in words, one setting a line: [[name, value]]. */
export function fixLines(fix) {
  const out = [];
  if (fix.args) out.push(['Launch arguments', fix.args]);
  if (fix.exe) out.push(['Program', fix.exe]);
  if (fix.branch) out.push(['Steam version', fix.branch]);
  if (fix.scale) out.push(['Picture size', `${Math.round(fix.scale * 100)}%`]);
  if (fix.width) out.push(['Picture width', `${Math.round(fix.width * 100)}%`]);
  if (fix.hands) out.push(['Hand angle', handOffsetWords(fix.hands)]);
  for (const [file, value] of Object.entries(fix.title || {})) out.push([TITLE[file].label, TITLE[file].words[value]]);
  for (const [key, value] of Object.entries(fix.uevr || {})) out.push([`UEVR: ${spaced(key)}`, UEVR_WORDS[key]?.[Number(value)] || short(value)]);
  return out;
}

const sorted = value => (isObject(value) ? Object.fromEntries(Object.keys(value).sort().map(key => [key, sorted(value[key])])) : /^-?\d+\.\d+$/.test(value) ? String(Number(value)) : value);
const signature = fix => JSON.stringify(sorted(fix));

// --- what is set here -----------------------------------------------------------------------------

/** Whether a game on this console can have a fix: a PS4 PS VR game, or a PC game with its own tile. */
const takesFix = (game, info) => Boolean(info && (game.t === 'psvr' ? info.id : info.tile && game.t !== 'quest' && !isConsoleGame(game)));

/** What each of a fix's settings is now, in the fix's own shape; null where nothing is set. */
function nowFor(fix, info) {
  const now = {};
  if ('args' in fix) now.args = customArgsOf(info.tile) || null;
  if ('exe' in fix) now.exe = recordOf(info.tile)?.picked_exe || null;
  if ('branch' in fix) now.branch = info.source === 'steam' ? steamVersions(info.path).branch : null;
  if ('scale' in fix) now.scale = pictureScale(info.tile);
  if ('width' in fix) now.width = pictureWidth(info.tile);
  if ('hands' in fix) now.hands = handOffset(info.tile);
  if (fix.title) now.title = Object.fromEntries(Object.keys(fix.title).map(file => [file, titleSetting(info.id, TITLE[file])]));
  if (fix.uevr) {
    const files = uevrFiles(info.tile);
    const have = files ? withoutEyes(info.tile, files.used ? 'used' : 'laid', uevrOptions(textOf(files.used || files.laid))) : {};
    now.uevr = Object.fromEntries(Object.keys(fix.uevr).map(key => [key, have[key] ?? null]));
  }
  return now;
}

const setTo = (now, want) => (isObject(want) ? Object.keys(want).every(key => setTo(now?.[key] ?? null, want[key])) : now !== null && now !== undefined && sameValue(now, want));
/** Whether everything a fix sets is set that way here. */
export const fixIsOn = (fix, game, info) => { try { return takesFix(game, info) && setTo(nowFor(fix, info), fix); } catch { return false; } };

const used = () => prefs.fixesUsed || {};
/** The shared fix in use for a game, with what was there before it, or null: {id, set, before, asked}. */
export function usedFix(game, info) {
  const entry = used()[game.k];
  return entry && entry.where === (info?.tile || info?.id) ? entry : null;
}

/** What this console's player changed in a game, as a fix; null when nothing was. Someone else's fix isn't theirs. */
export function changesOf(game, info) {
  if (!takesFix(game, info)) return null;
  const fix = {};
  const mine = usedFix(game, info);
  if (game.t === 'psvr') {
    const set = {};
    for (const setting of [...ANY_PS4, ...(info.id === ASTRO_ID ? ONLY_ASTRO : [])]) {
      const value = titleSetting(info.id, setting);
      if (value !== null) set[setting.file] = value;
    }
    if (Object.keys(set).length) fix.title = set;
  } else {
    const all = nowFor({args: 1, exe: 1, branch: 1, scale: 1, width: 1, hands: 1}, info);
    if (all.branch === 'public') delete all.branch;
    for (const [name, value] of Object.entries(all)) if (value !== null) fix[name] = value;
    const files = info.method === 'uevr' ? uevrFiles(info.tile) : null;
    if (files?.used) {
      const have = withoutEyes(info.tile, 'used', uevrOptions(textOf(files.used))), laid = withoutEyes(info.tile, 'laid', uevrOptions(textOf(files.laid))), set = {};
      for (const [key, value] of Object.entries(UEVR_DEFAULTS)) {
        if (key === 'VR_DPadShiftingMethod' && sameValue(have[key], value)) continue;   // Ghost VR's own, whatever the profile says
        // a fix may have gone into the profile beside the game: what that said before is the one to hold against
        const came = mine?.fresh && mine.set.uevr?.[key] !== undefined ? mine.before.uevr[key] : laid[key];
        if (have[key] !== undefined && !sameValue(have[key], came ?? value)) set[key] = have[key];
      }
      if (Object.keys(set).length) fix.uevr = set;
    }
  }
  if (!Object.keys(fix).length || !fixFields(fix, [game.k]) || (mine && signature(mine.set) === signature(fix))) return null;
  return fix;
}

/** Where a player's own change to a game stands: {fix, state: 'new' | 'sent' | 'refused' | 'listed', id, said}, or null
 * without one. */
export function myFix(game, info) {
  const fix = changesOf(game, info);
  if (!fix) return null;
  const same = feedMods().find(mod => mod.kind === 'settings' && mod.games.includes(game.k) && signature(mod.install) === signature(fix));
  const sent = (prefs.fixesSent || {})[game.k];
  if (same) return {fix, state: 'listed', id: same.id};
  if (!sent || sent.sig !== signature(fix)) return {fix, state: 'new', id: ''};
  return sent.no === undefined ? {fix, state: 'sent', id: sent.id} : {fix, state: 'refused', id: sent.id, said: sent.no};
}

// --- using one and undoing it ---------------------------------------------------------------------

/** Why a fix can't go on this console's copy, or ''. */
export function fixBlocker(fix, game, info) {
  if (!takesFix(game, info)) return 'The game isn’t on this console yet.';
  if (fix.branch && info.source !== 'steam') return `It needs Steam’s ${fix.branch} version, and this copy isn’t one Ghost VR got from Steam.`;
  if (fix.exe && !fix.branch && !FileSystem.exists(`${info.path}/${fix.exe}`)) return `This copy has no ${fix.exe}, which the fix starts.`;
  if (fix.uevr && info.method !== 'uevr') return 'It’s for the game with UEVR, and this one is set up another way.';
  return '';
}

/** Sets these values; null takes one off. UEVR's go where UEVR reads them, which is the profile beside the game until it
 * has run once. `fresh`: a fix went into that profile then, so it follows along; else it stays as its maker wrote it. */
function write(values, info, fresh) {
  // Looked at first, so a game is never left with half of it.
  const path = `${GAMES}/${info.tile}/entry.ini`;
  const inIni = 'scale' in values || 'width' in values || 'hands' in values;
  const files = values.uevr ? uevrFiles(info.tile) : null;
  let ini = inIni ? textOf(path) : '';
  if (('args' in values && !recordOf(info.tile)) || (inIni && !ini)) throw new Error('This game’s tile isn’t finished yet. Press Reinstall VR first.');
  if (values.uevr && !files) throw new Error('This game’s UEVR files aren’t here. Press Reinstall VR first.');
  if (values.uevr) {
    for (const file of [files.used || files.laid, ...(fresh && files.used ? [files.laid] : [])]) {
      FileSystem.mkdir(file.slice(0, file.lastIndexOf('/')), {recursive: true});
      FileSystem.writeFile(file, withUevrOptions(textOf(file), values.uevr), {sync: true});
    }
  }
  if (inIni) {
    if ('scale' in values) ini = withPictureScale(ini, values.scale);
    if ('width' in values) ini = withPictureWidth(ini, values.width);
    if ('hands' in values) ini = withHandOffset(ini, values.hands);
    FileSystem.writeFile(path, ini, {sync: true});
  }
  if ('args' in values) setCustomArgs(info.tile, values.args || '');   // after the rest: it writes its line into the same file
  for (const [file, value] of Object.entries(values.title || {})) setTitleSetting(info.id, TITLE[file], value);
}

/** The program and Steam's version go in by an install (jobs.js): {source, detail} of that job, or null without one. */
function jobFor(values, now, game, info) {
  const branch = 'branch' in values && (values.branch || 'public') !== (now.branch || 'public') ? values.branch || 'public' : null;
  const exe = 'exe' in values && (values.exe || '') !== (now.exe || '') ? values.exe || '' : null;   // '' lets Ghost VR choose again
  if (branch === null && exe === null) return null;
  const detail = {path: info.path, ...(exe === null ? {} : {exe})};
  return branch === null ? {source: 'vr', detail} : {source: 'steam', detail: {...detail, appid: game.i.steam, branch}};
}

function remember(key, entry) {
  const next = {...used()};
  if (entry) next[key] = entry; else delete next[key];
  setPref('fixesUsed', next);
}

/** Values with others over them, and the ones of them a fix has. */
const over = (under, top) => ({...under, ...Object.fromEntries(Object.entries(top).map(([name, value]) => [name, isObject(value) ? {...under[name], ...value} : value]))});
const within = (fix, values) => Object.fromEntries(Object.entries(fix).map(([name, value]) => [name, isObject(value) ? within(value, values[name] || {}) : values[name] ?? null]));

/** Puts a shared fix on a game. Back: the job that finishes it ({source, detail} for enqueue), or null when it's done. */
export function applyFix(mod, game, info) {
  const why = fixBlocker(mod.install, game, info);
  if (why) throw new Error(why);
  const fix = mod.install, earlier = usedFix(game, info);
  // One at a time: another fix in use comes out in the same step, and what was there before the first is what's kept.
  const back = !earlier || earlier.id === mod.id ? {} : stillSet(earlier.set, earlier.before, info);
  const target = over(back, fix), now = nowFor(target, info);
  const before = within(fix, over(now, earlier?.id === mod.id ? earlier.before : back));
  const fresh = Boolean(earlier?.fresh || (target.uevr && !uevrFiles(info.tile)?.used));
  write(target, info, fresh);
  remember(game.k, {id: mod.id, where: info.tile || info.id, set: fix, before, ...(fresh ? {fresh} : {})});
  note(`fix ${mod.id} on ${game.k}: ${signature(fix)} (was ${signature(before)})`);
  const job = jobFor(target, now, game, info);
  if (job) job.detail.undo = () => { try { write(stillSet(fix, before, info), info, fresh); } catch { /* as it is */ } remember(game.k, null); };
  return job;
}

/** What a fix changed and nobody has changed since, with what was there before. */
function stillSet(fix, before, info) {
  const now = nowFor(fix, info), out = {};
  for (const [name, value] of Object.entries(fix)) {
    if (isObject(value)) {
      const keys = Object.keys(value).filter(key => setTo(now[name][key], value[key]));
      if (keys.length) out[name] = Object.fromEntries(keys.map(key => [key, before[name]?.[key] ?? null]));
    } else if (setTo(now[name], value)) out[name] = before[name] ?? null;
  }
  return out;
}

/** Takes the fix in use off a game again. Back as applyFix: a job to queue, or null. */
export function undoFix(game, info, fix = null) {
  const entry = usedFix(game, info) || (fix && {id: 'its own', set: fix, before: {}});   // set by hand and the same as a shared one
  if (!entry) return null;
  const now = nowFor(entry.set, info), back = stillSet(entry.set, entry.before, info);
  write(back, info, entry.fresh);
  remember(game.k, null);
  note(`fix ${entry.id} off ${game.k}: ${signature(back)}`);
  return jobFor(back, now, game, info);
}

/** The fix to ask about once its game was played ("Did it work?", confirm.js), or null. Asked once. */
export function fixToAsk(key) {
  const entry = used()[key];
  if (!entry || entry.asked || !feedMod(entry.id)) return null;
  remember(key, {...entry, asked: true});
  return feedMod(entry.id);
}

// --- sending one ----------------------------------------------------------------------------------

const ASK_MS = 20000;   // someone pressed a button and waits for it
async function ask(path, init, what) {
  let response;
  const limit = deadline(ASK_MS);
  // One given up on still waits behind the others in line before it ends (net.js), so the player isn't kept for that.
  const late = new Promise(resolve => limit.signal.addEventListener('abort', () => resolve(null)));
  try { response = await Promise.race([Http.request(`${SERVER}/${path}`, {maxBytes: 64 * 1024, ...init, signal: limit.signal}), late]); } catch { response = null; } finally { limit.clear(); }
  let reply = {};
  try { reply = await response.json(); } catch { /* not JSON */ }
  if (!response?.ok) throw new Error(reply.error ? `${what}: ${reply.error}` : 'Couldn’t reach theghostonline.dev. Try again later.');
  return reply;
}

/** Sends a player's fix to be checked. `words` say what it puts right. */
export async function sendFix(game, fix, words) {
  const body = JSON.stringify({key: game.k, console: consoleId(), app: VERSION, fw: firmwareOf(consoleFirmware()) || '', words, set: fix});
  const {id} = await ask('mods/fix', {method: 'POST', body, headers: {'Content-Type': 'application/json'}}, 'It wasn’t taken');
  setPref('fixesSent', {...prefs.fixesSent, [game.k]: {id, sig: signature(fix)}});
  note(`fix ${id} sent for ${game.k}: ${signature(fix)}`);
  return id;
}

/** Asks what became of the fixes this console sent. Back: the ones with an answer since: [{key, ok, said}]. */
export async function checkSent() {
  const news = [];
  for (const [key, {id, sig, ok, no}] of Object.entries(prefs.fixesSent || {}).slice(-20)) {
    if (ok || no !== undefined) continue;   // answered before; one that's pulled later says so on its page (modfeed.js)
    let reply = {};
    try {
      const response = await Http.request(`${SERVER}/mods/fix?id=${encodeURIComponent(id)}&console=${consoleId()}`, {maxBytes: 64 * 1024});
      if (response.ok) reply = await response.json();
    } catch { /* asked again at the next start */ }
    const answer = reply.state === 'live' ? {ok: true} : reply.state === 'declined' || reply.state === 'pulled' ? {no: String(reply.said || '').slice(0, 600)} : null;
    if (!answer || (prefs.fixesSent || {})[key]?.id !== id) continue;
    setPref('fixesSent', {...prefs.fixesSent, [key]: {id, sig, ...answer}});
    news.push({key, ok: Boolean(answer.ok), said: answer.no || ''});
  }
  return news;
}

/** The fixes this console sent: [{key, id, state: 'sent' | 'refused' | 'listed'}]. */
export const sentFixes = () => Object.entries(prefs.fixesSent || {}).map(([key, {id, no}]) => ({key, id, state: feedMod(id) ? 'listed' : no === undefined ? 'sent' : 'refused'}));

/** Whether this console sent a fix that's on the list or waiting. */
export const sentFix = id => Object.values(prefs.fixesSent || {}).some(entry => entry.id === id);

/** Takes this console's own fix back, checked or not. */
export async function takeBackFix(id) {
  await ask(`mods/fix?id=${encodeURIComponent(id)}&console=${consoleId()}`, {method: 'DELETE'}, 'It wasn’t taken back');
  setPref('fixesSent', Object.fromEntries(Object.entries(prefs.fixesSent || {}).filter(([, entry]) => entry.id !== id)));
  note(`fix ${id} taken back`);
}

// --- whose console this is ------------------------------------------------------------------------
// Only for credit and roles: the player types a short code on Discord, and their fixes have their name from then on.

/** The Discord name this console is linked to, '' when it isn't. */
export const linkedName = () => prefs.linkedAs || '';
export async function refreshLink() {
  const {name = ''} = await ask(`link?console=${consoleId()}`, {}, 'No answer');
  if (name !== linkedName()) setPref('linkedAs', String(name).slice(0, 48));
  return linkedName();
}
/** A code for /link on Discord, and how many minutes it works: {code, minutes}. */
export const linkCode = () => ask(`link?console=${consoleId()}`, {method: 'POST'}, 'No code');
export async function unlink() {
  await ask(`link?console=${consoleId()}`, {method: 'DELETE'}, 'Still linked');
  setPref('linkedAs', '');
}
