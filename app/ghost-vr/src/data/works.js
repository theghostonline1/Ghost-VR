// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Players' word that a game works. One press of It works on a game's page, after a warning, puts the
// game in Community tested for everyone: the press is trusted, so the warning says what it does. The list
// lives on theghostonline.dev (tools/works_server.py); a copy stays here so it shows offline. Each
// console sends a random id made once, so it counts once per game; nothing else goes with it.
import {FileSystem, Http} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {VERSION} from '../version.js';

const SERVER = 'https://theghostonline.dev/gvr/v1';
const FILE = `${DATA_DIR}/works.json`;   // {games: {key: consoles}, mine: [keys this console sent], mods: {key: the mods it was played with then}}
const ID_FILE = `${DATA_DIR}/console-id`;

function read() {
  try {
    const saved = JSON.parse(FileSystem.readFile(FILE));
    return {games: saved.games || {}, mine: saved.mine || [], mods: saved.mods || {}};
  } catch {
    return {games: {}, mine: [], mods: {}};
  }
}

let saved = read();
let version = 0;
const listeners = new Set();

function change(next) {
  saved = next;
  version += 1;
  try {
    FileSystem.mkdir(DATA_DIR, {recursive: true});
    FileSystem.writeFile(`${FILE}.tmp`, JSON.stringify(saved), {sync: true});
    FileSystem.rename(`${FILE}.tmp`, FILE);
  } catch (error) {
    note(`works: ${error.message}`);
  }
  for (const listener of listeners) listener();
}

export const worksVersion = () => version;
export const subscribeWorks = listener => { listeners.add(listener); return () => listeners.delete(listener); };
/** Whether players say the game works: someone pressed It works for it. */
export const playersSayWorks = key => Boolean(saved.games[key]) || saved.mine.includes(key);
/** Whether this console said so already; said again counts for a mod or a fix that has come in since. */
export const sentWorks = (key, mods = []) => saved.mine.includes(key) && mods.every(id => (saved.mods[key] || []).includes(id));

export function consoleId() {
  try {
    const id = FileSystem.readFile(ID_FILE).trim();
    if (/^[0-9a-f]{32}$/.test(id)) return id;
  } catch { /* first time */ }
  const id = Array.from({length: 32}, () => Math.floor(Math.random() * 16).toString(16)).join('');
  FileSystem.mkdir(DATA_DIR, {recursive: true});
  FileSystem.writeFile(ID_FILE, id, {sync: true});
  return id;
}

// The list follows the server while the app is open. 0.9.8 and older read the answer without waiting for
// it, so everyone's list never came in and a console showed only its own presses (one had 14 of the 45),
// and they asked once, at start.
const EVERY_MS = 30 * 1000;
let timer = null;
let lastNote = '';
const same = (a, b) => {
  const ka = Object.keys(a), kb = Object.keys(b);
  return ka.length === kb.length && ka.every(key => a[key] === b[key]);
};
function noteOnce(text) {   // one line per change, not one every 30 s
  if (text !== lastNote) note(text);
  lastNote = text;
}

/** Fetches everyone's list; the saved copy stays when the server can't be reached. */
export async function refreshWorks() {
  try {
    const response = await Http.request(`${SERVER}/works.json`, {maxBytes: 4 * 1024 * 1024});
    if (!response.ok) throw new Error(`the list answered ${response.status}`);
    const {games} = await response.json();
    if (!games || typeof games !== 'object') throw new Error('the list had no games');
    if (!same(games, saved.games)) change({...saved, games});
    noteOnce(`works: ${Object.keys(games).length} games on the list`);
  } catch (error) {
    noteOnce(`works: ${error.message}`);
  }
}

/** At start, then every 30 s while the app is open. */
export function watchWorks() {
  refreshWorks();
  timer ??= setInterval(refreshWorks, EVERY_MS);
}

/** Tells everyone the game works on this console, with these community mods in it. */
export async function sendWorks(game, mods = [], firmware = '') {
  // The app's version goes with it (1.0.10 on): a Works from the release that fixed a game confirms that fix on
  // /gvr, and the same console can press again for a later fix ("did it work?", data/confirm.js)
  const query = `key=${encodeURIComponent(game.k)}&console=${consoleId()}&name=${encodeURIComponent(game.n)}&type=${game.t}`
    + `&app=${VERSION}${mods.length ? `&mod=${mods.join(',')}` : ''}${/^\d{1,2}\.\d{2}$/.test(firmware) ? `&fw=${firmware}` : ''}`;
  const response = await Http.request(`${SERVER}/works?${query}`, {method: 'POST', maxBytes: 64 * 1024});
  if (!response.ok) throw new Error(response.status === 429 ? 'Too many at once. Try again in a few minutes.'
    : 'Couldn’t reach theghostonline.dev. Try again later.');
  const added = saved.mine.includes(game.k) ? 0 : 1;
  change({games: {...saved.games, [game.k]: (saved.games[game.k] || 0) + added}, mods: {...saved.mods, [game.k]: [...new Set([...(saved.mods[game.k] || []), ...mods])]},
    mine: added ? [...saved.mine, game.k] : saved.mine});
  note(`works sent ${game.k}`);
}
