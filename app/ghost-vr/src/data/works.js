// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Players' word that a game works. One press of It works on a game's page, after a warning, puts the
// game in Works now for everyone: the press is trusted, so the warning says what it does. The list
// lives on theghostonline.dev (tools/works_server.py); a copy stays here so it shows offline. Each
// console sends a random id made once, so it counts once per game; nothing else goes with it.
import {FileSystem, Http} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';

const SERVER = 'https://theghostonline.dev/gvr/v1';
const FILE = `${DATA_DIR}/works.json`;   // {games: {key: consoles}, mine: [keys this console sent]}
const ID_FILE = `${DATA_DIR}/console-id`;

function read() {
  try {
    const saved = JSON.parse(FileSystem.readFile(FILE));
    return {games: saved.games || {}, mine: saved.mine || []};
  } catch {
    return {games: {}, mine: []};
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
export const sentWorks = key => saved.mine.includes(key);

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

/** Fetches everyone's list; the saved copy stays when the server can't be reached. */
export async function refreshWorks() {
  try {
    const response = await Http.request(`${SERVER}/works.json`, {maxBytes: 4 * 1024 * 1024});
    if (!response.ok) throw new Error(`the list answered ${response.status}`);
    const {games} = response.json();
    if (games && typeof games === 'object') change({...saved, games});
  } catch (error) {
    note(`works: ${error.message}`);
  }
}

/** Tells everyone the game works on this console. */
export async function sendWorks(game) {
  const query = `key=${encodeURIComponent(game.k)}&console=${consoleId()}&name=${encodeURIComponent(game.n)}&type=${game.t}`;
  const response = await Http.request(`${SERVER}/works?${query}`, {method: 'POST', maxBytes: 64 * 1024});
  if (!response.ok) throw new Error(response.status === 429 ? 'Too many at once. Try again in a few minutes.'
    : 'Couldn’t reach theghostonline.dev. Try again later.');
  const added = saved.mine.includes(game.k) ? 0 : 1;
  change({games: {...saved.games, [game.k]: (saved.games[game.k] || 0) + added}, mine: [...saved.mine, game.k]});
  note(`works sent ${game.k}`);
}
