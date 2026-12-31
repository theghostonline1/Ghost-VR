// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What Ghost VR remembers between launches: favourites, recently played games and the settings.
// One small JSON file under the app's data folder, written whole and renamed into place.
import {FileSystem, Platform} from '@ps5-react/core';

export const DATA_DIR = Platform.OS === 'ps5' ? '/data/ghostvr' : `${FileSystem.dataDir}/ghostvr`;
const FILE = `${DATA_DIR}/state.json`;

/** A line in <data>/app.log. JavaScript's own console prints nowhere on the console. */
export function note(text) {
  try {
    FileSystem.mkdir(DATA_DIR, {recursive: true});
    FileSystem.appendFile(`${DATA_DIR}/app.log`, `${text}\n`);
  } catch {
    // a log line is never worth stopping for
  }
}

/** app.log stays under 2 MB: at the app's start a bigger one becomes app.log.1 (the older copy goes). The
 * app, gv_bridge's sense lines and the start-up checks all append to it, and nothing ever trimmed it. */
export function rotateAppLog() {
  try {
    const path = `${DATA_DIR}/app.log`;
    if ((FileSystem.stat(path)?.size ?? 0) < 2 * 1024 * 1024) return;
    try { FileSystem.remove(`${path}.1`); } catch {}
    FileSystem.rename(path, `${path}.1`);
    note('app.log: the older lines are in app.log.1');
  } catch {
    // never worth stopping for
  }
}

const DEFAULTS = {
  favourites: [],
  recent: [],          // game keys, newest first
  swapped: [],         // PS4 games whose Move controllers go to the other hands (data/tgovr.js)
  sent: [],            // reports this console sent, newest first: {id, key}, so the player can delete them
  custom: [],          // games the player added that the catalog doesn't list: {k: 'pc:<slug>', n, t}
  prefs: {sounds: true, vibration: true, motion: true, lightBar: true, music: false, installTo: 'data', howTo: false, tvSound: false,
    // 1.5.0. `music` above was never used and is saved as false everywhere, so the menu music has a name of its own.
    menuMusic: true, musicVolume: 30, effectsVolume: 100, uiSize: 'medium', theme: 'night', accent: 'game', art: true,
    keys: 'abc', libraryView: 'covers', startTab: 'home',
    vrView: 'off', vrGaze: true},   // Ghost VR as a room on PS VR2 (data/vrview.js)
};

function read() {
  try {
    const saved = JSON.parse(FileSystem.readFile(FILE));
    return {...DEFAULTS, ...saved, prefs: {...DEFAULTS.prefs, ...(saved.prefs || {})}};
  } catch {
    return {...DEFAULTS, prefs: {...DEFAULTS.prefs}};
  }
}

let state = read();
const listeners = new Set();
let saveTimer = null;

function save() {
  clearTimeout(saveTimer);
  saveTimer = setTimeout(() => {
    try {
      FileSystem.mkdir(DATA_DIR, {recursive: true});
      FileSystem.writeFile(`${FILE}.tmp`, JSON.stringify(state), {sync: true});
      FileSystem.rename(`${FILE}.tmp`, FILE);
    } catch (error) {
      note(`state: ${error.message}`);
    }
  }, 400);
}

function change(next) {
  state = next;
  save();
  for (const listener of listeners) listener();
}

export const getState = () => state;
export const subscribe = listener => { listeners.add(listener); return () => listeners.delete(listener); };

/** Live settings (one object, updated in place), read on every navigation event by the sound and
 * vibration hooks. */
export const prefs = {...state.prefs};

export function setPref(key, value) {
  prefs[key] = value;
  change({...state, prefs: {...state.prefs, [key]: value}});
}

export const isFavourite = key => state.favourites.includes(key);

export function toggleFavourite(key) {
  const on = !isFavourite(key);
  change({...state, favourites: on ? [key, ...state.favourites] : state.favourites.filter(k => k !== key)});
  return on;
}

/** Games the player added by name (Leonard, 11-06: "add a game that isn't in the catalogue", as Steam's add a
 * non-Steam game). Their type is 'other' until an install finds the VR method in the files. */
export const customGames = () => state.custom || [];
export function addCustomGame(name) {
  const clean = String(name || '').trim().slice(0, 80);
  if (!clean) return null;
  const slug = clean.toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, '').slice(0, 40) || 'game';
  let k = `pc:${slug}`;
  for (let n = 2; customGames().some(g => g.k === k); n++) k = `pc:${slug}-${n}`;
  const game = {k, n: clean, t: 'other', custom: true, i: {}};
  change({...state, custom: [game, ...customGames()]});
  return game;
}
export function setCustomType(key, type) {
  if (!customGames().some(g => g.k === key && g.t !== type)) return;
  change({...state, custom: customGames().map(g => (g.k === key ? {...g, t: type} : g))});
}

/** The reports this console sent for a game, newest first. */
export const sentReports = key => (state.sent || []).filter(r => r.key === key);
export function rememberReport(key, id) {
  if (Number.isInteger(id)) change({...state, sent: [{id, key}, ...(state.sent || [])].slice(0, 200)});
}
export function forgetReport(id) {
  change({...state, sent: (state.sent || []).filter(r => r.id !== id)});
}

export const isSwapped = key => state.swapped.includes(key);

export function toggleSwapped(key) {
  const on = !isSwapped(key);
  change({...state, swapped: on ? [key, ...state.swapped] : state.swapped.filter(k => k !== key)});
  return on;
}

export function markPlayed(key) {
  change({...state, recent: [key, ...state.recent.filter(k => k !== key)].slice(0, 24)});
}
