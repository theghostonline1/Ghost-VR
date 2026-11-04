// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Community fixes without an app update: gamedata.json, modrecipes.json and uevrpacks.json as merged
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
const FILES = ['gamedata', 'modrecipes', 'uevrpacks'];
const KEY = /^(steam|ps4|ps5|vive|meta|quest|mod):[\w.-]{1,80}$/;

const S = 'string', LIST = [S];
const PART = {repo: S, asset: S, from: S, tag: S, files: LIST, keep: LIST};
const RELEASE = {repo: S, asset: S, tag: S};
const SCHEMA = {
  gamedata: {profile: S, exe: S, launcher: S, runtime: S, args: S, graphics: S, steam_dir: S, dlc_prefix: S,
    overrides: S, env: LIST, settings: LIST, opencomposite: LIST, addon: {dir: S, mark: S, name: S, kit: S}, tgovr: S},
  modrecipes: {game: S, mod: S, by: S, page: S, exe: S, args: S, overrides: S, vr: S, checked: S, parts: [PART]},
  uevrpacks: {archive: S, backend: RELEASE, profile: RELEASE},
};

function fits(value, shape) {
  if (shape === S) return typeof value === 'string' && value.length <= 2000;
  if (Array.isArray(shape)) return Array.isArray(value) && value.length <= 64 && value.every(item => fits(item, shape[0]));
  return Boolean(value) && typeof value === 'object' && !Array.isArray(value)
    && Object.entries(value).every(([field, item]) => Object.prototype.hasOwnProperty.call(shape, field) && fits(item, shape[field]));
}

// Paths stay inside the game's folder, downloads come from a GitHub "owner/name", pages are https.
const relative = path => !path.startsWith('/') && !path.includes('\\') && !path.split('/').includes('..');
const REPO = /^[\w.-]+\/[\w.-]+$/;

function safe(entry) {
  const repos = [...(entry.parts || []), entry.backend, entry.profile].filter(Boolean).map(part => part.repo);
  const paths = [entry.exe, entry.steam_dir, entry.addon?.dir, entry.addon?.mark, entry.archive,
    ...(entry.parts || []).flatMap(part => [part.from, ...(part.files || []), ...(part.keep || [])])].filter(Boolean);
  return repos.every(repo => repo === undefined || REPO.test(repo)) && paths.every(relative)
    && (!entry.page || entry.page.startsWith('https://'));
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
      if (KEY.test(key) && fits(entry, SCHEMA[name]) && safe(entry)) out[name][key] = entry;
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
