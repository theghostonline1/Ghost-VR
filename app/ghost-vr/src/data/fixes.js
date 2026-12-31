// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Community fixes without an app update: gamedata.json, modrecipes.json, uevrpacks.json and payloadmods.json as merged
// on the public repo's main branch, which theghostonline.dev serves as one file stamped with the commit
// (tools/compat_server.py, /gvr/v1/fixes.json). Fetched once at start; the last good copy is kept for
// offline starts and the bundled files stay underneath. Each entry is checked against the fields the
// app knows: an entry with an unknown field, a wrong type or an unsafe path is dropped, not the file.
// Fixes come only from merged data, never from reports, because recipes download files and set DLL
// overrides.
import {FileSystem, Http} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';

const URL = 'https://theghostonline.dev/gvr/v1/fixes.json';
const FILE = `${DATA_DIR}/fixes.json`;
const FILES = ['gamedata', 'modrecipes', 'uevrpacks', 'payloadmods', 'titlemods', 'diskmods', 'nexusapp', 'nexusgames', 'nexusrecipes'];
const KEY = /^(steam|ps4|ps5|vive|meta|quest|mod):[\w.-]{1,80}$/;

const S = 'string', N = 'number', B = 'boolean', LIST = [S];
// `sha256` on a part and `tag` with `pins` on a payload mod: the files a mod was checked with (the community feed,
// modfeed.js). A release changed since then isn't installed. Never in the bundled data: apps before 1.1 drop the entry.
// `nexus` ("game/mod number") with `gid` in place of `repo`: the file is on Nexus Mods (nexus.js), where `asset` fits its name
// on the files page. `to` is a folder it goes in; `root` puts it in the game's folder rather than beside its program.
const PART = {repo: S, asset: S, from: S, to: S, root: B, tag: S, files: LIST, keep: LIST, sha256: S, nexus: S, gid: N,
  places: [{from: S, to: S, files: LIST, keep: LIST, make: S}]};
const RELEASE = {repo: S, asset: S, from: S, tag: S, sha256: S, nexus: S, gid: N};
// A mod the player downloads (uevr.js): where its files go in the game's folder.
const OWN_MOD = {name: S, by: S, page: S, gives: S, archive: S, mark: S, profile: S, copies: [{from: S, to: S, optional: B}], folders: LIST,
  overrides: S, ini: {file: S, set: LIST}, config: LIST, blank: LIST, drop: LIST, parts: [PART]};
const MODRECIPE = {game: S, mod: S, by: S, page: S, exe: S, args: S, overrides: S, vr: S, checked: S, log: S, publisher: S, writes: [{path: S, text: S}], parts: [PART]};
const UEVRPACK = {archive: S, backend: RELEASE, profile: RELEASE, rev: S, says: S, kit: S, parts: [PART], own: OWN_MOD};
const WHOLE_FILE = {path: S, size: N, sha256: S};
const SCHEMA = {
  gamedata: {profile: S, exe: S, launcher: S, runtime: S, args: S, graphics: S, steam_dir: S, dlc_prefix: S, steam_net: S,
    overrides: S, env: LIST, settings: LIST, opencomposite: LIST, addon: {dir: S, mark: S, name: S, kit: S}, tgovr: S,
    steam_api: S, registry: LIST},
  modrecipes: MODRECIPE,
  uevrpacks: UEVRPACK,
  nexusapp: {slug: S},   // the name Nexus gives Ghost VR once it has approved it: signing in works from then on (nexus.js)
  nexusgames: {domain: S, gid: N, vr: B, tags: LIST, mark: S, to: S, kind: S, umm: S, why: S, bases: LIST, loose: B},   // a game's mods there (nexusmods.js)
  nexusrecipes: {name: S, by: S, games: LIST, game: S, year: N, steam: N, summary: S, page: S, checked: S, pcfiles: MODRECIPE, uevr: UEVRPACK},
  payloadmods: {game: S, ids: LIST, titles: LIST, version: S, firmware: LIST, year: N, art: LIST, mod: S, by: S, page: S, repo: S,
    pre: B, checked: S, play: LIST, fix: LIST, once: {asset: S, log: S, undo: S, done: LIST, ok: LIST},
    resident: {asset: S, log: S, ready: S, stop: S, lock: S, closed: S}, tag: S, pins: [{asset: S, sha256: S}],
    report: [{log: S, as: S}], context: LIST},
  titlemods: {label: S, titles: LIST, url: S, bytes: N, sha256: S},
  filemods: {titles: LIST, versions: LIST, url: S, bytes: N, sha256: S, size: N, changes: B},   // PS5 game file mods (ps5files.js), the community feed's only
  // PS5 game file mods their maker hands out finished, from their own Yandex Disk: `files` in `folder` of the zip go over the
  // game, and `extra` with them when the player wants it
  diskmods: {game: S, key: S, art: S, year: N, mod: S, by: S, page: S, disk: S, titles: LIST, versions: LIST, bytes: N, sha256: S, size: N, changes: B, tag: S, updated: S,
    folder: S, files: [WHOLE_FILE], extra: {label: S, files: [WHOLE_FILE]}, needs: S, play: LIST, fix: LIST, checked: S},
};

function fits(value, shape) {
  if (shape === S) return typeof value === 'string' && value.length <= 2000;
  if (shape === N) return typeof value === 'number' && Number.isFinite(value);
  if (shape === B) return typeof value === 'boolean';
  if (Array.isArray(shape)) return Array.isArray(value) && value.length <= 64 && value.every(item => fits(item, shape[0]));
  return Boolean(value) && typeof value === 'object' && !Array.isArray(value)
    && Object.entries(value).every(([field, item]) => Object.prototype.hasOwnProperty.call(shape, field) && fits(item, shape[field]));
}

// Paths stay inside the game's folder, downloads come from a GitHub "owner/name", pages are https.
const relative = path => !path.startsWith('/') && !path.includes('\\') && !path.split('/').includes('..');
const REPO = /^[\w.-]+\/[\w.-]+$/;
const FOLDER = /^[\w-]{1,40}$/;
const INI_SET = /^\w{1,60} ?= ?[\w.]{1,60}$/;
// The log a PC mod writes in the game's folder, which its player can send its maker (modlogs.js): a log and nothing else.
const LOG_FILE = /^(?:[\w .()+-]+\/)*(?:[\w .()+-]+\.log|[\w .()+-]*log[\w .()+-]*\.txt)$/i;

// A payload mod's files are payloads named <name>.elf, and the files Ghost VR writes or removes for it (its logs, undo
// marker, stop file, lock) all sit in one folder of its own under /data, never Payload Manager's, Ghost VR's or TGOVR's.
const ELF = /^[\w.-]{1,80}\.elf$/;
const OWN = /^\/data\/([\w.-]+)\/(?:[\w.-]+\/)*[\w.-]+$/;
// The names a payload mod's other logs go in a report under (modlogs.js): mod-*.log, as the site sends a mod's maker only
// mod*.log, and none of them the launcher's or the one-time step's own.
const REPORT_AS = /^mod-(?!setup\.log$)[a-z0-9-]{1,40}\.log$/;
function safePayloadMod(entry) {
  const report = entry.report || [];
  const paths = [entry.once?.log, entry.once?.undo, entry.resident?.log, entry.resident?.stop, entry.resident?.lock,
    ...report.map(one => one.log || '/')].filter(Boolean);
  const folders = new Set(paths.map(path => OWN.exec(path)?.[1]));
  const [folder] = folders;
  return REPO.test(entry.repo || '') && ELF.test(entry.resident?.asset || '')
    && (!entry.once || (ELF.test(entry.once.asset || '') && Boolean(entry.once.log && entry.once.undo && entry.once.done?.length && entry.once.ok?.length)))
    && Array.isArray(entry.titles) && entry.titles.length > 0 && entry.titles.every(id => /^PPSA\d{5}$/.test(id))
    && paths.every(path => OWN.test(path) && !path.split('/').includes('..')) && folders.size <= 1
    && !['pldmgr', 'ghostvr', 'tgovr', 'user', 'system'].includes(folder) && (!entry.page || entry.page.startsWith('https://'))
    && (!entry.tag || TAG.test(entry.tag)) && (entry.pins || []).every(pin => ELF.test(pin.asset || '') && SHA256.test(pin.sha256 || ''))
    && report.every(one => REPORT_AS.test(one.as || '')) && new Set(report.map(one => one.as)).size === report.length;
}

const SHA256 = /^[0-9a-f]{64}$/;
// Nexus's own names for its games, a few with capitals (Irreversible)
const NEXUS_DOMAIN = /^[A-Za-z0-9]{2,60}$/;
const NEXUS_MOD = /^[A-Za-z0-9]{2,60}\/\d{1,7}$/;
const pattern = text => { try { return Boolean(new RegExp(text)); } catch { return false; } };
function safeNexusGame(entry) {
  return NEXUS_DOMAIN.test(entry.domain || '') && Number.isInteger(entry.gid) && entry.gid > 0
    && (!entry.mark || (pattern(entry.mark) && Boolean(entry.to))) && [entry.to, ...(entry.bases || [])].filter(Boolean).every(relative)
    && (!entry.kind || ['bethesda', 'nms', 'payday', 're', 'folders'].includes(entry.kind));
}
/** A mod Ghost VR found on Nexus Mods: one install recipe, and https pages. */
function safeNexusRecipe(entry) {
  const recipe = entry.pcfiles || entry.uevr;
  return Boolean(entry.name && entry.by && recipe) && !(entry.pcfiles && entry.uevr) && Array.isArray(entry.games) && entry.games.length > 0
    && entry.games.every(key => KEY.test(key)) && /^https:\/\//.test(entry.page || '') && safe(recipe);
}
const SET = /^[a-z0-9][a-z0-9-]{1,60}$/;
const TAG = /^[\w.+-]{1,80}$/;
function safeTitleMod(entry) {
  return /^https:\/\/(github\.com|theghostonline\.dev)\/[\w./%+-]+\.zip$/.test(entry.url || '') && !entry.url.includes('..')
    && SHA256.test(entry.sha256 || '') && entry.bytes > 0 && Boolean(entry.label)
    && Array.isArray(entry.titles) && entry.titles.length > 0 && entry.titles.every(id => /^CUSA\d{5}$/.test(id));
}

const GAME_VERSION = /^\d{2}\.\d{3}\.\d{3}$/;
function safeFileMod(entry) {
  return /^https:\/\/(github\.com|theghostonline\.dev)\/[\w./%+-]+\.zip$/.test(entry.url || '') && !entry.url.includes('..')
    && SHA256.test(entry.sha256 || '') && entry.bytes > 0 && entry.size > 0 && typeof entry.changes === 'boolean'
    && Array.isArray(entry.titles) && entry.titles.length > 0 && entry.titles.every(id => /^PPSA\d{5}$/.test(id))
    && Array.isArray(entry.versions) && entry.versions.length > 0 && entry.versions.every(version => GAME_VERSION.test(version));
}

// A mod its maker hands out themselves: from their Yandex Disk link and nowhere else, each file named with its digest, none of
// them over the game's keys or the console's own libraries.
const DISK_LINK = /^https:\/\/disk\.yandex\.(ru|com)\/d\/[\w-]{6,40}$/;
const PLAIN = /^[\w .()+-]+(\/[\w .()+-]+)*$/;
function safeDiskMod(entry) {
  const files = [...(entry.files || []), ...(entry.extra?.files || [])];
  return DISK_LINK.test(entry.disk || '') && /^ps5:PPSA\d{5}$/.test(entry.key || '') && Boolean(entry.mod && entry.by && entry.game) && /^https:\/\//.test(entry.page || '')
    && SHA256.test(entry.sha256 || '') && entry.bytes > 0 && entry.size > 0 && entry.changes === true
    && Array.isArray(entry.titles) && entry.titles.length > 0 && entry.titles.every(id => /^PPSA\d{5}$/.test(id))
    && Array.isArray(entry.versions) && entry.versions.length > 0 && entry.versions.every(version => GAME_VERSION.test(version))
    && (!entry.updated || /^\d{4}-\d{2}-\d{2}$/.test(entry.updated)) && (!entry.extra || Boolean(entry.extra.label && entry.extra.files?.length))
    && Boolean(entry.files?.length) && new Set(files.map(file => file.path)).size === files.length
    && [entry.folder, ...files.map(file => file.path)].every(path => PLAIN.test(path || '') && !path.split('/').some(part => /^\.+$/.test(part)))
    && files.every(file => Number.isInteger(file.size) && file.size > 0 && SHA256.test(file.sha256 || '') && !/^(fakelib|sce_sys\/keystone)/i.test(file.path));
}

function safe(entry) {
  const own = entry.own || null;
  const parts = [...(entry.parts || []), ...(own?.parts || [])];
  const files = [...parts, entry.backend, entry.profile].filter(Boolean);
  const repos = files.map(part => part.repo);
  const paths = [entry.exe, entry.steam_dir, entry.addon?.dir, entry.addon?.mark, entry.archive,
    ...files.flatMap(part => [part, ...(part.places || [])]).flatMap(part => [part.from, part.to, ...(part.files || []), ...(part.keep || [])]),
    ...(entry.writes || []).map(file => file.path), own?.mark, own?.profile, own?.ini?.file, ...(own?.folders || []), ...(own?.blank || []), ...(own?.drop || []),
    ...(own?.copies || []).flatMap(copy => [copy.from, copy.to])].filter(Boolean);
  return repos.every(repo => repo === undefined || REPO.test(repo)) && paths.every(relative)
    && files.every(part => part.nexus === undefined || (NEXUS_MOD.test(part.nexus) && Number.isInteger(part.gid) && part.gid > 0 && !part.repo))
    && [...parts, entry.backend, entry.profile].filter(Boolean).every(part => (!part.sha256 || SHA256.test(part.sha256)) && (!part.tag || TAG.test(part.tag)))
    && [entry.page, own?.page].every(page => !page || page.startsWith('https://'))
    && (!entry.kit || FOLDER.test(entry.kit)) && (!entry.log || (LOG_FILE.test(entry.log) && relative(entry.log))) && [...(own?.ini?.set || []), ...(own?.config || [])].every(pair => INI_SET.test(pair))
    && (!own || Boolean(own.name && own.archive && own.mark && own.copies?.length));
}

/** Whether one entry of a fixes file (or a community mod's install recipe, modfeed.js) may be used: its shape, its
 * paths, where it downloads from. */
export function validEntry(name, key, entry) {
  if (!SCHEMA[name] || !fits(entry, SCHEMA[name])) return false;   // the shape first: the checks after it read inside
  if (name === 'payloadmods') return /^ps5:PPSA\d{5}$/.test(key) && safePayloadMod(entry);
  if (name === 'titlemods') return SET.test(key) && safeTitleMod(entry);
  if (name === 'filemods') return SET.test(key) && safeFileMod(entry);
  if (name === 'diskmods') return SET.test(key) && safeDiskMod(entry);
  if (name === 'nexusapp') return key === 'app' && /^[a-z0-9-]{2,60}$/.test(entry.slug || '');
  if (name === 'nexusgames') return KEY.test(key) && safeNexusGame(entry);
  if (name === 'nexusrecipes') return SET.test(key) && safeNexusRecipe(entry);
  return KEY.test(key) && safe(entry);
}

/** The fixes file with every bad entry taken out, and how many were. */
export function checkFixes(file) {
  const out = {version: typeof file?.version === 'string' ? file.version.slice(0, 40) : ''};
  let dropped = 0;
  for (const name of FILES) {
    out[name] = {};
    const entries = file?.[name];
    if (!entries || typeof entries !== 'object' || Array.isArray(entries)) continue;
    for (const [key, entry] of Object.entries(entries)) {
      if (validEntry(name, key, entry)) out[name][key] = entry;
      else dropped += 1;
    }
  }
  return {fixes: out, dropped};
}

function load() {
  try {
    return checkFixes(JSON.parse(FileSystem.readFile(FILE))).fixes;
  } catch {
    return checkFixes(null).fixes;
  }
}

let live = load();

// The community mods' own install recipes, by file and game (modfeed.js): the mod the player has for a game.
let feed = {};
export const setFeedFixes = next => { feed = next || {}; };

/** The community mod's own entry for a game, or undefined. */
export const feedFix = (name, key) => feed[name]?.[key];
/** A file's entry for a game from the community mods or the live fixes, or undefined (then the bundled one applies). */
export const liveFix = (name, key) => feed[name]?.[key] || live[name][key];
/** Every live entry of a file, the app's own and the community mods'. */
export const liveFixes = name => ({...live[name], ...feed[name]});
/** Every live entry of a file that's the app's own. */
export const appFixes = name => live[name];

/** Which fixes this app runs with: the repo commit, or "bundled". Reports carry it. */
export const fixesVersion = () => live.version || 'bundled';

/** Fetches the live fixes once; on any failure the last good copy stays. */
export async function refreshFixes() {
  try {
    const response = await Http.request(URL, {maxBytes: 4 * 1024 * 1024});
    if (!response.ok) return;
    const {fixes, dropped} = checkFixes(await response.json());
    if (!fixes.version) return;
    if (dropped) note(`fixes ${fixes.version}: ${dropped} entries dropped`);
    live = fixes;
    FileSystem.mkdir(DATA_DIR, {recursive: true});
    FileSystem.writeFile(`${FILE}.tmp`, JSON.stringify(fixes), {sync: true});
    FileSystem.rename(`${FILE}.tmp`, FILE);
  } catch (error) {
    note(`fixes: ${error.message}`);
  }
}
