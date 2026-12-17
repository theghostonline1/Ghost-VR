// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Every VR game the census found (tools/catalog/build_catalog.py writes catalog.json), with lookups
// by key and store id, the Home shelves and search. Fields are described in the builder. A game is
// one entry, its best version (PS5, then PC, then PS4); its other versions are games too, in `v`,
// each pointing back at it as `head`. Lookups, the console scan and the VR type lists see every
// version; All games and search see one entry per game.
import data from './catalog.json';
import {LIST_TYPES, TYPE_ORDER} from '../theme.js';
import {playersSayWorks, worksVersion} from '../data/works.js';
import {customGames} from '../data/state.js';

export const GAMES = data.games;
export const BUILT = data.built;
/** Every version of every game. */
export const VERSIONS = GAMES.flatMap(game => [game, ...(game.v || [])]);

const byKey = new Map();
const byPs4 = new Map();
const byPs5 = new Map();
const bySteam = new Map();
for (const head of GAMES) for (const version of head.v || []) version.head = head;
for (const game of VERSIONS) {
  byKey.set(game.k, game);
  for (const id of game.i?.ps4 || []) byPs4.set(id, game);
  for (const id of game.i?.ps5 || []) byPs5.set(id, game);
  if (game.i?.steam) bySteam.set(game.i.steam, game);
}

/** Games a community mod brings that the census has no entry for: a flat PS5 game a mod puts in PS VR2 (data/modfeed.js).
 * Each joins once, before or after its lists were first built. Returns how many were new. */
export function addGames(list) {
  let added = 0;
  for (const game of list) {
    if (byKey.has(game.k) || (game.i?.ps5 || []).some(id => byPs5.has(id)) || (game.i?.steam && bySteam.has(game.i.steam))) continue;
    GAMES.push(game);
    VERSIONS.push(game);
    byKey.set(game.k, game);
    for (const id of game.i?.ps5 || []) byPs5.set(id, game);
    if (game.i?.steam) bySteam.set(game.i.steam, game);
    added += 1;
  }
  if (added) listsVersion = -1;
  return added;
}

/** A game held back for wanting a mod Ghost VR couldn't install gets one from the community (data/modfeed.js): it moves
 * to that mod's type, where the install takes its recipe. Returns whether it moved. */
export function adoptMod(key, type = 'mod') {
  const game = byKey.get(key);
  if (!game || game.t !== 'other' || (game.w && game.w !== 'mod')) return false;
  game.t = type;
  delete game.w;
  if (game.s === 'parked') delete game.s;
  listsVersion = -1;
  return true;
}

/** A flat PC game with both a UEVR profile and a mod runs by the one the player picked: the game takes its type, which
 * is what the install goes by (data/detect.js), and gets its own back with null. Returns whether it changed. */
export function playAs(key, type) {
  const game = byKey.get(key);
  if (!game) return false;
  const own = game.ownType || game.t;
  const next = type || own;
  if (!['uevr', 'mod', 'refw', 'realvr'].includes(own) || game.t === next) return false;
  game.ownType = own;
  game.t = next;
  listsVersion = -1;
  return true;
}

/** A game and its other versions, best first. */
export function familyOf(game) {
  const head = game?.head || game;
  return head ? [head, ...(head.v || [])] : [];
}

export const gameByKey = key => byKey.get(key) || customGames().find(game => game.k === key) || null;
export const gameByPs4 = id => byPs4.get(id) || null;
export const gameByPs5 = id => byPs5.get(id) || null;
export const gameBySteam = appid => bySteam.get(Number(appid)) || null;

export const isPs4 = game => game.t === 'psvr';
export const isPs5 = game => game.t === 'ps5vr';
/** A console game (PS4 or PS5), as opposed to a PC game Ghost VR sets up. */
export const isConsoleGame = game => game.t === 'psvr' || game.t === 'ps5vr';
export const steamId = game => game.i?.steam || 0;
/** A player's It works counts as works (data/works.js): the press is trusted. */
export const statusOf = game => (game.t !== 'ps5vr' && playersSayWorks(game.k) ? 'works' : game.s || 'untested');
export const hasFlag = (game, flag) => Boolean(game.f && game.f.includes(flag));
/** What Ghost VR makes work. PS VR2 games work on their own and have their own list. */
export const worksNow = game => statusOf(game) === 'works' && game.t !== 'ps5vr';

const RANK = {works: 0, untested: 1, fails: 2, parked: 3};
const UEVR_RANK = {well: 0, ok: 1, poor: 2};

// A to Z by the name's first letter or digit: "!N1GHT TAGGERS!" and "(Demo) ..." don't head the list.
const sortName = name => name.replace(/^[^A-Za-z0-9]+/, '') || name;
const byName = (a, b) => sortName(a.n).localeCompare(sortName(b.n));

/** Library order: working games first, then the most played on Steam, then A to Z. */
export function byStanding(a, b) {
  return (RANK[statusOf(a)] - RANK[statusOf(b)]) || ((b.p || 0) - (a.p || 0)) ||
    ((UEVR_RANK[a.q] ?? 3) - (UEVR_RANK[b.q] ?? 3)) || byName(a, b);
}

export const SORTS = {
  standing: byStanding,
  name: byName,
  newest: (a, b) => (b.y || 0) - (a.y || 0) || byName(a, b),
};

// Both lists follow the players' list: computed again when it changes.
let listsVersion = -1;
const typeLists = new Map();
let working = null;
function current() {
  if (listsVersion === worksVersion()) return;
  listsVersion = worksVersion();
  typeLists.clear();
  working = null;
}

/** Every game with a version of one type, as that version, in library order. The VR mods list also has the games a
 * mod is a second way into (m: a PS5 game a payload mod puts in PS VR2, as VIVR does GTA VI). */
const ofType = (game, type) => game.t === type || (type === 'mod' && Boolean(game.m?.includes('mod')));
export function gamesOfType(type) {
  current();
  if (!typeLists.has(type)) typeLists.set(type, VERSIONS.filter(game => ofType(game, type)).sort(byStanding));
  return typeLists.get(type);
}

/** A Home shelf's or Library sidebar's list of a VR type (theme.js LIST_ORDER): the type's games, with UEVR's
 * list also holding the VR mods, in library order. */
const listCache = new Map();
export function gamesOfList(key) {
  current();
  const types = LIST_TYPES[key];
  if (!types) return gamesOfType(key);
  if (listCache.get(key)?.version !== listsVersion) {
    const seen = new Set(), games = [];
    for (const type of types) for (const game of gamesOfType(type)) if (!seen.has(game.k)) { seen.add(game.k); games.push(game); }
    listCache.set(key, {version: listsVersion, games: games.sort(byStanding)});
  }
  return listCache.get(key).games;
}

/** What Ghost VR makes work, one version per game. */
export function worksList() {
  current();
  working ??= GAMES.map(head => familyOf(head).find(worksNow)).filter(Boolean);
  return working;
}

export function typeCounts() {
  const counts = {};
  for (const type of TYPE_ORDER) counts[type] = gamesOfType(type).length;
  return counts;
}

/** Lowercase letters and digits only, so "Half-Life: Alyx" matches "halflife alyx". */
export function fold(text) {
  return String(text || '').normalize('NFKD').toLowerCase().replace(/[^a-z0-9]+/g, '');
}

/** A test for the Library's search: true for games whose name holds every word of the query, null for no query.
 * Names are folded once each and kept. */
const foldedNames = new Map();
export function nameMatcher(query) {
  const words = String(query || '').split(/\s+/).map(fold).filter(Boolean);
  if (!words.length) return null;
  const test = game => {
    let name = foldedNames.get(game.k);
    if (name === undefined) { name = fold(game.n); foldedNames.set(game.k, name); }
    return words.every(word => name.includes(word));
  };
  test.first = words[0];
  test.starts = game => (foldedNames.get(game.k) ?? fold(game.n)).startsWith(words[0]);
  return test;
}

let folded = null;
/** Games whose name contains every word of the query, best standing first. */
export function search(query, limit = 120) {
  const words = String(query || '').split(/\s+/).map(fold).filter(Boolean);
  if (!words.length) return [];
  if (folded?.length !== GAMES.length) folded = GAMES.map(game => fold(game.n));
  const hits = [];
  for (let i = 0; i < GAMES.length; i++) {
    if (words.every(word => folded[i].includes(word))) hits.push(GAMES[i]);
  }
  const first = words[0];
  hits.sort((a, b) => (fold(b.n).startsWith(first) - fold(a.n).startsWith(first)) || byStanding(a, b));
  return hits.slice(0, limit);
}
