// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Which catalog games are on this console. PS4 and PS5 games are found by title ID in the app
// folders: on the console's own storage (installed packages and ShadowMount dumps) and on extended
// storage, where the console puts a package when that is its install target. A PS4 game whose ID the
// catalog lacks (The Last Guardian VR Demo, a region it doesn't list) is found by its name instead. PC games are the ones
// Ghost VR set up: each has <data>/games/<title>/game.json, and the game itself can be in any folder
// on any drive. The desktop preview has no console, so it also shows the games the test console holds.
import {FileSystem, Platform} from '@ps5-react/core';
import {VERSIONS, familyOf, gameByKey, gameByPs4, gameByPs5, hasFlag, isConsoleGame, isPs4} from '../catalog/index.js';
import APPS from './apps.json';
import {tool} from './engine.js';
import {DATA_DIR, note} from './state.js';

export const ON_CONSOLE = Platform.OS === 'ps5';

const GAMES = `${DATA_DIR}/games`;
const TITLES = `${DATA_DIR}/titles.json`;   // installed PS4 games' names by ID, from gv-tool titles
const HOMEBREW = `${ON_CONSOLE ? '/data' : DATA_DIR}/homebrew`;   // as in tiles.js
const APP_FOLDERS = ['/user/app', '/mnt/ext0/user/app', '/mnt/ext1/user/app'];

// The test console's PS VR games (10-31), for the desktop preview, and PS VR2 games it doesn't have
// yet (Horizon Call of the Mountain, Gran Turismo 7, GTA VI for VIVR's Install VR against the preview's
// simulated console in payloadmods.js). PC games install there for real; only a pretend Steam download
// joins this list.
const PREVIEW = {
  ps4: ['CUSA12392', 'CUSA12878', 'CUSA04179', 'CUSA02350', 'CUSA13643', 'CUSA04318'],
  ps5: ['PPSA05666', 'PPSA01316', 'PPSA38500'],
  pc: [],
};

let installed = new Map();   // game key -> {kind: 'ps4' | 'ps5' | 'pc', id, path, vr, source, tile, fresh}
let scanned = false;
const listeners = new Set();

function list(path) {
  try {
    return FileSystem.readDir(path) || [];
  } catch {
    return [];
  }
}

const plain = name => String(name).toLowerCase().replace(/[^a-z0-9]+/g, '');
let byName = null;
const ps4ByName = name => {
  byName ||= new Map(VERSIONS.filter(isPs4).map(game => [plain(game.n), game]));
  return byName.get(plain(name)) || null;
};

function readTitles() {
  try {
    return JSON.parse(FileSystem.readFile(TITLES)) || {};
  } catch {
    return {};
  }
}

let asking = false;

/** Asks gv-tool for the names of PS4 IDs not asked about before, then scans again. */
async function nameUnknown(ids) {
  if (asking) return;
  asking = true;
  const out = `${TITLES}.new`;
  try {
    await tool('titles', {ids: ids.join(' '), out});
    const named = JSON.parse(FileSystem.readFile(out));
    const titles = readTitles();
    for (const id of ids) titles[id] = typeof named[id] === 'string' ? named[id] : '';   // '' = asked, no name
    FileSystem.writeFile(TITLES, JSON.stringify(titles));
    FileSystem.remove(out);
  } catch (error) {
    note(`titles: ${error.message}`);
    return;
  } finally {
    asking = false;
  }
  refreshInstalled();
}

function scanConsole(found) {
  const names = ON_CONSOLE ? APP_FOLDERS.flatMap(folder => list(folder)).map(entry => entry.name) : [...PREVIEW.ps4, ...PREVIEW.ps5];
  const unknown = [];
  for (const id of names) {
    const [kind, game] = /^CUSA\d{5}$/.test(id) ? ['ps4', gameByPs4(id)] : /^PPSA\d{5}$/.test(id) ? ['ps5', gameByPs5(id)] : [];
    if (game && !found.has(game.k)) found.set(game.k, {kind, id});
    if (!game && kind === 'ps4') unknown.push(id);
  }
  // An app put in just now (data/apps.js) isn't on Home yet: ShadowMount adds it once Ghost VR has closed (`fresh`).
  for (const [key, {title}] of Object.entries(APPS)) {
    if (!found.has(key) && gameByKey(key) && FileSystem.exists(`${HOMEBREW}/${title}/sce_sys/param.json`)) found.set(key, {kind: 'ps5', id: title, fresh: true});
  }
  const titles = readTitles();
  for (const id of unknown) {
    const game = titles[id] ? ps4ByName(titles[id]) : null;
    if (game && !found.has(game.k)) found.set(game.k, {kind: 'ps4', id});
  }
  const unasked = unknown.filter(id => !(id in titles));
  if (ON_CONSOLE && unasked.length) nameUnknown(unasked);
}

function scanPc(found) {
  for (const entry of list(GAMES)) {
    try {
      const info = JSON.parse(FileSystem.readFile(`${GAMES}/${entry.name}/game.json`));
      if (info.key && gameByKey(info.key)) found.set(info.key, {kind: 'pc', path: info.dir, vr: info.method, ...info});
    } catch {
      // a folder without our file is not a game Ghost VR set up
    }
  }
  if (!ON_CONSOLE) {
    for (const entry of PREVIEW.pc) if (!found.has(entry.key)) found.set(entry.key, {kind: 'pc', path: `${GAMES}/${entry.folder}`, ...entry});
  }
}

/** The desktop preview's stand-in for a finished install: the game joins the pretend console. */
export function addPreviewInstall(key, info) {
  if (ON_CONSOLE || PREVIEW.pc.some(entry => entry.key === key)) return;
  PREVIEW.pc.push({key, folder: key.replace(/\W+/g, '-'), tile: `GHVR${String(PREVIEW.pc.length + 1).padStart(5, '0')}`, ...info});
}

export function refreshInstalled() {
  const found = new Map();
  scanConsole(found);
  scanPc(found);
  installed = found;
  scanned = true;
  note(`installed: ${[...found.keys()].join(' ')}`);
  for (const listener of listeners) listener();
  return found;
}

export const installedMap = () => (scanned ? installed : refreshInstalled());
export const installInfo = game => (game ? installedMap().get(game.k) || null : null);
/** This version ships Easy Anti-Cheat: the catalog's list, or its files where Ghost VR set it up. */
export const usesEac = game => Boolean(game && (hasFlag(game, 'eac') || installInfo(game)?.eac));
/** A card speaks for the whole game, and a console version of it can run: only a PC-only game's card is marked. */
export const eacOnCard = game => usesEac(game) && !familyOf(game).some(isConsoleGame);
/** Whether any version of the game is on this console (installInfo is for the version itself). */
export const isInstalled = game => familyOf(game).some(version => installInfo(version));
/** The version of a game on this console, best first, or null. */
export const installedVersion = game => familyOf(game).find(version => installInfo(version)) || null;
export const subscribeInstalled = listener => { listeners.add(listener); return () => listeners.delete(listener); };

/** Installed games, in catalog objects, newest scan order (console games first, then PC). */
export function installedGames() {
  return [...installedMap().keys()].map(gameByKey).filter(Boolean);
}
