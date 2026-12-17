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
const FILES = ['gamedata', 'modrecipes', 'uevrpacks', 'payloadmods'];
const KEY = /^(steam|ps4|ps5|vive|meta|quest|mod):[\w.-]{1,80}$/;

const S = 'string', N = 'number', B = 'boolean', LIST = [S];
const PART = {repo: S, asset: S, from: S, tag: S, files: LIST, keep: LIST};
const RELEASE = {repo: S, asset: S, tag: S};
// A mod the player downloads (uevr.js): where its files go in the game's folder.
const OWN_MOD = {name: S, by: S, page: S, gives: S, archive: S, mark: S, profile: S, copies: [{from: S, to: S, optional: B}], folders: LIST,
  overrides: S, ini: {file: S, set: LIST}, config: LIST, blank: LIST, drop: LIST, parts: [PART]};
const SCHEMA = {
  gamedata: {profile: S, exe: S, launcher: S, runtime: S, args: S, graphics: S, steam_dir: S, dlc_prefix: S, steam_net: S,
    overrides: S, env: LIST, settings: LIST, opencomposite: LIST, addon: {dir: S, mark: S, name: S, kit: S}, tgovr: S},
  modrecipes: {game: S, mod: S, by: S, page: S, exe: S, args: S, overrides: S, vr: S, checked: S, parts: [PART]},
  uevrpacks: {archive: S, backend: RELEASE, profile: RELEASE, rev: S, says: S, kit: S, parts: [PART], own: OWN_MOD},
  payloadmods: {game: S, ids: LIST, titles: LIST, version: S, firmware: LIST, year: N, art: LIST, mod: S, by: S, page: S, repo: S,
    pre: B, checked: S, play: LIST, fix: LIST, once: {asset: S, log: S, undo: S, done: LIST, ok: LIST},
    resident: {asset: S, log: S, ready: S, stop: S, lock: S, closed: S}},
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

// A payload mod's files are payloads named <name>.elf, and the files Ghost VR writes or removes for it (its logs, undo
// marker, stop file, lock) all sit in one folder of its own under /data, never Payload Manager's, Ghost VR's or TGOVR's.
const ELF = /^[\w.-]{1,80}\.elf$/;
const OWN = /^\/data\/([\w.-]+)\/(?:[\w.-]+\/)*[\w.-]+$/;
function safePayloadMod(entry) {
  const paths = [entry.once?.log, entry.once?.undo, entry.resident?.log, entry.resident?.stop, entry.resident?.lock].filter(Boolean);
  const folders = new Set(paths.map(path => OWN.exec(path)?.[1]));
  const [folder] = folders;
  return REPO.test(entry.repo || '') && ELF.test(entry.once?.asset || '') && ELF.test(entry.resident?.asset || '')
    && Array.isArray(entry.titles) && entry.titles.length > 0 && entry.titles.every(id => /^PPSA\d{5}$/.test(id))
    && paths.every(path => OWN.test(path) && !path.split('/').includes('..')) && folders.size === 1
    && !['pldmgr', 'ghostvr', 'tgovr', 'user', 'system'].includes(folder) && (!entry.page || entry.page.startsWith('https://'));
}

function safe(entry) {
  const own = entry.own || null;
  const parts = [...(entry.parts || []), ...(own?.parts || [])];
  const repos = [...parts, entry.backend, entry.profile].filter(Boolean).map(part => part.repo);
  const paths = [entry.exe, entry.steam_dir, entry.addon?.dir, entry.addon?.mark, entry.archive,
    ...parts.flatMap(part => [part.from, ...(part.files || []), ...(part.keep || [])]),
    own?.mark, own?.profile, own?.ini?.file, ...(own?.folders || []), ...(own?.blank || []), ...(own?.drop || []),
    ...(own?.copies || []).flatMap(copy => [copy.from, copy.to])].filter(Boolean);
  return repos.every(repo => repo === undefined || REPO.test(repo)) && paths.every(relative)
    && [entry.page, own?.page].every(page => !page || page.startsWith('https://'))
    && (!entry.kit || FOLDER.test(entry.kit)) && [...(own?.ini?.set || []), ...(own?.config || [])].every(pair => INI_SET.test(pair))
    && (!own || Boolean(own.name && own.archive && own.mark && own.copies?.length));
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
      // the shape first: the checks after it read inside the entry
      const ok = fits(entry, SCHEMA[name])
        && (name === 'payloadmods' ? /^ps5:PPSA\d{5}$/.test(key) && safePayloadMod(entry) : KEY.test(key) && safe(entry));
      if (ok) out[name][key] = entry;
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

/** A file's entry for a game from the live fixes, or undefined (then the bundled one applies). */
export const liveFix = (name, key) => live[name][key];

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
