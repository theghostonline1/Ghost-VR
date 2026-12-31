// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The community's VR mods, as theghostonline.dev/gvr lists them: each one its maker's own project, with their name,
// links, pictures and credits, and the recipe Ghost VR installs it by. The maker keeps a ghostvr.json in their own
// repository (docs/manual/make-mods.md); the site reads it, a reviewer checks the mod, and the checked copy comes here.
//   The file is fetched when the app starts and the last good copy is kept. Every entry is checked again on the console:
// an install recipe passes the same rules as the app's own (fixes.js validEntry), so a bad entry is dropped and the
// rest apply. A mod's recipe then goes where the app already looks for that kind (fixes.js setFeedFixes):
//   payload   payloadmods.js   PS5 payloads beside a game, through Payload Manager
//   pcfiles   mods.js          files beside a PC game
//   uevr      uevr.js          a UEVR profile, its scripts and parts
//   ps4files  titlemods.js     a PS4 game's own data files, through TGOVR
//   ps5files  ps5files.js      files over a PS5 game's own, through ShadowMount's backports folder
//   settings  sharefix.js      a player's fix: settings only, no files
// When a game has several mods of one kind, the player's pick installs; with none, the app's own does, unless the
// community entry is that same project (its maker claimed it).
import {FileSystem, Http} from '@ps5-react/core';
import {addGames, adoptMod, gameByKey, playAs} from '../catalog/index.js';
import {appFixes, fixesVersion, setFeedFixes, validEntry} from './fixes.js';
import {DATA_DIR, note, prefs, setPref} from './state.js';
import PAYLOADS from './payloadmods.json';
import RECIPES from './modrecipes.json';
import PACKS from './uevrpacks.json';
import SETS from './titlemods.json';
import FOUND from './nexusrecipes.json';
import DISK from './diskmods.json';

const URL = 'https://theghostonline.dev/gvr/v1/mods.json';
const FILE = `${DATA_DIR}/mods.json`;

/** Which of the app's files a kind's install recipe belongs to. */
export const RECIPE_FILE = {payload: 'payloadmods', pcfiles: 'modrecipes', uevr: 'uevrpacks', ps4files: 'titlemods', ps5files: 'filemods'};
const BY_ID = new Set(['ps4files', 'ps5files']);   // these recipes go by the mod's id, the others by its games
const BUNDLED = {payloadmods: PAYLOADS, modrecipes: RECIPES, uevrpacks: PACKS, titlemods: SETS};
const KINDS = new Set([...Object.keys(RECIPE_FILE), 'settings']);

// --- checks -------------------------------------------------------------------------------------

const ID = /^[a-z0-9][a-z0-9-]{1,60}$/;
const GAME_KEY = /^(steam|ps4|ps5|vive|meta|quest|mod):[\w.-]{1,80}$/;
const DAY = /^\d{4}-\d{2}-\d{2}$/;
const REPO = /^[\w.-]+\/[\w.-]+$/;
const IMAGE = /^https:\/\/(theghostonline\.dev\/gvr\/|image\.api\.playstation\.com\/|avatars\.githubusercontent\.com\/)[\w./%?=&+-]+$/;

/** One line of plain text, or ''. */
const line = (value, max) => (typeof value === 'string' ? value.replace(/[\u0000-\u001f\u007f​-‏‪-‮⁦-⁩]+/g, ' ').trim().slice(0, max) : '');
const page = value => (typeof value === 'string' && /^https:\/\/[\w.-]+\.[a-z]{2,}(\/[^\s"'<>\\]*)?$/i.test(value) && value.length <= 300 ? value : '');
const image = value => (typeof value === 'string' && IMAGE.test(value) && !value.includes('..') && value.length <= 400 ? value : '');
const count = value => (Number.isFinite(value) && value > 0 ? Math.floor(value) : 0);
const texts = (value, max, length) => (Array.isArray(value) ? value.map(item => line(item, length)).filter(Boolean).slice(0, max) : []);
const day = value => (DAY.test(value || '') ? value : '');
const linksOf = value => Object.fromEntries(['source', 'discord', 'donate', 'page'].map(name => [name, page(value?.[name])]).filter(([, url]) => url));

/** A mod as the app uses it, or null when its install recipe or anything it needs isn't right. */
export function checkMod(id, raw, fixFields) {
  if (!ID.test(id) || !raw || typeof raw !== 'object' || !KINDS.has(raw.kind)) return null;
  const name = line(raw.name, 60), by = line(raw.by, 48);
  const games = (Array.isArray(raw.games) ? raw.games : []).filter(key => GAME_KEY.test(key)).slice(0, 12);
  if (!name || !by || !games.length) return null;
  const file = RECIPE_FILE[raw.kind];
  const install = raw.install;
  if (file) {
    const keys = BY_ID.has(raw.kind) ? [id] : games;
    if (!keys.every(key => validEntry(file, key, install))) return null;
  } else if (!fixFields || !fixFields(install, games)) return null;
  return {
    id, kind: raw.kind, name, by, games, install,
    maker: ID.test(raw.maker || '') ? raw.maker : '', repo: REPO.test(raw.repo || '') ? raw.repo : '',
    ...(raw.logs === true ? {logs: true} : {}),   // its maker can be sent a player's log of it (reports.js)
    summary: line(raw.summary, 140), banner: image(raw.banner), card: image(raw.card),
    shots: (Array.isArray(raw.shots) ? raw.shots : []).map(image).filter(Boolean).slice(0, 6),
    links: linksOf(raw.links), license: line(raw.license, 40),
    credits: (Array.isArray(raw.credits) ? raw.credits : []).map(credit => ({name: line(credit?.name, 48), for: line(credit?.for, 80), url: page(credit?.url)}))
      .filter(credit => credit.name).slice(0, 20),
    firmware: texts(raw.firmware, 40, 8), versions: texts(raw.versions, 12, 16),
    tag: line(raw.tag, 60), updated: day(raw.updated), added: day(raw.added), pop: count(raw.pop), works: count(raw.works),
  };
}

/** What players said of a mod, by firmware: [{fw, works, fails}]. */
const checkResults = rows => (Array.isArray(rows) ? rows : []).map(row => ({fw: line(row?.fw, 8), works: count(row?.works), fails: count(row?.fails)})).filter(row => row.fw).slice(0, 40);

/** A game entry the feed brings (catalog fields), or null: PS5 games a mod puts in PS VR2. */
function checkGame(raw) {
  const ids = (raw?.ids || []).filter?.(id => /^PPSA\d{5}$/.test(id)) || [];
  const n = line(raw?.n, 100);
  if (!n || !ids.length || raw.k !== `ps5:${ids[0]}`) return null;
  const art = (Array.isArray(raw.art) ? raw.art : []).filter(path => /^(ap|vulcan)\/[\w./-]{4,160}\.(jpg|png)$/.test(path) && !path.includes('..')).slice(0, 2);
  return {k: raw.k, n, t: 'ps5vr', m: ['mod'], i: {ps5: ids.slice(0, 12)}, ...(raw.y >= 1995 && raw.y < 2100 ? {y: Math.floor(raw.y)} : {}),
    ...(art.length ? {a: art.join('|')} : {})};
}

/** The feed with everything bad taken out, and how many mods were. `fixFields` checks a shared fix (sharefix.js). */
export function checkFeed(file, fixFields) {
  const feed = {version: line(file?.version, 40), mods: {}, stats: {}, makers: {}, games: [], pulled: {}, results: {}};
  let dropped = 0;
  const entries = value => (value && typeof value === 'object' && !Array.isArray(value) ? Object.entries(value) : []);
  for (const [id, raw] of entries(file?.mods).slice(0, 2000)) {
    const mod = checkMod(id, raw, fixFields);
    if (mod) feed.mods[id] = mod;
    else dropped += 1;
  }
  for (const [repo, raw] of entries(file?.stats)) {
    if (REPO.test(repo)) feed.stats[repo] = {tag: line(raw?.tag, 60), updated: day(raw?.updated), pop: count(raw?.pop)};
  }
  for (const [slug, raw] of entries(file?.makers)) {
    const name = line(raw?.name, 48);
    if (ID.test(slug) && name) feed.makers[slug] = {name, avatar: image(raw?.avatar), links: linksOf(raw?.links)};
  }
  for (const [id, rows] of entries(file?.results)) if (ID.test(id) && checkResults(rows).length) feed.results[id] = checkResults(rows);
  feed.games = (Array.isArray(file?.games) ? file.games : []).map(checkGame).filter(Boolean).slice(0, 200);
  // A mod taken off the list keeps its entry and gains `why`, so a console that has it can tell it does. Only `why` when
  // there's no recipe left to check.
  for (const [id, raw] of entries(file?.pulled)) {
    if (!ID.test(id)) continue;
    const why = line(raw?.why ?? raw, 200) || 'It was taken off the list.';
    feed.pulled[id] = {...checkMod(id, raw, fixFields), why};
  }
  return {feed, dropped};
}

// --- the feed in use ----------------------------------------------------------------------------

let fixFields = null;   // sharefix.js registers its check: a shared fix holds settings, not a recipe
export function checkFixesWith(check) {
  fixFields = check;
  for (const mod of feedMods()) if (mod.kind === 'settings' && !check(mod.install, mod.games)) delete feed.mods[mod.id];
  apply();
}

function load() {
  try { return checkFeed(JSON.parse(FileSystem.readFile(FILE)), value => Boolean(value)).feed; } catch { return checkFeed(null).feed; }
}

let feed = load();
let version = 0;
const listeners = new Set();
export const feedVersion = () => version;
export const subscribeFeed = listener => { listeners.add(listener); return () => listeners.delete(listener); };

// VR mods that were looked up on Nexus Mods and GitHub for this app (nexusrecipes.json, and the live fixes' newer copy):
// listed and installed as a maker's own entry is, until the maker adds theirs. `found` marks them: there's no release the
// site checked, so each installs its page's newest file that fits.
let found = {at: null, feed: null, list: []};
function foundMods() {
  if (found.at === fixesVersion() && found.feed === feed) return found.list;
  const theirs = Object.values(feed.mods);
  const list = Object.entries({...FOUND, ...appFixes('nexusrecipes')}).map(([id, raw]) => {
    const kind = raw.pcfiles ? 'pcfiles' : 'uevr', install = raw[kind];
    return {id, kind, name: raw.name, by: raw.by, games: raw.games, install, maker: '', repo: repoIn(kind, install), summary: raw.summary || '', banner: '', card: '',
      shots: [], links: {[/^https:\/\/github\.com\//.test(raw.page) ? 'source' : 'page']: raw.page}, license: '', credits: [], firmware: [], versions: [], tag: '',
      updated: '', added: '', pop: 0, works: 0, found: true, game: raw.game, year: raw.year, steam: raw.steam};
  }).filter(mod => !feed.mods[mod.id] && !feed.pulled[mod.id] && !theirs.some(other => other.kind === mod.kind && other.games.some(key => mod.games.includes(key))
    && (other.repo || homeOf(other.kind, other.install)).toLowerCase() === homeOf(mod.kind, mod.install).toLowerCase()));
  found = {at: fixesVersion(), feed, list};
  return list;
}
export const feedMods = () => [...Object.values(feed.mods), ...foundMods()];
export const feedMod = id => feed.mods[id] || foundMods().find(mod => mod.id === id) || null;
export const feedMaker = slug => feed.makers[slug] || null;
export const feedStats = repo => feed.stats[repo] || null;
/** What players said of a mod, the app's own ones too, by firmware: [{fw, works, fails}]. */
export const feedResults = id => feed.results[id] || [];
/** Why a mod was taken off the list, or null: shown to a player who still has it. */
export const pulledWhy = id => feed.pulled[id]?.why || null;
/** The mods taken off the list that can still be told from others on a console. */
export const pulledMods = () => Object.values(feed.pulled).filter(mod => mod.id);

/** The repositories a recipe installs from. */
export const reposOf = recipe => [recipe?.repo, recipe?.profile?.repo, ...(recipe?.parts || []).map(part => part.repo)].filter(Boolean);
/** Where a recipe's mod itself is, its GitHub repository or its Nexus Mods page ("starfield/17051"): a PC mod's last part,
 * after the loaders it needs (which many mods share). */
export function homeOf(kind, recipe) {
  const last = kind === 'uevr' ? recipe?.profile : kind === 'pcfiles' ? (recipe?.parts || []).filter(part => part.repo || part.nexus).pop() : recipe;
  return last?.repo || last?.nexus || '';
}
/** The same, when it's a repository. */
function repoIn(kind, recipe) {
  const home = homeOf(kind, recipe);
  return reposOf(recipe).includes(home) ? home : '';
}
/** Whether a recipe has a file that's only on Nexus Mods, which needs the player's account there. */
export const wantsNexus = recipe => [recipe?.profile, recipe?.backend, ...(recipe?.parts || [])].some(part => part?.nexus);
/** The same for what goes in with a PC game now. */
export const gameWantsNexus = game => ['pcfiles', 'uevr'].some(kind => PC_TYPE[kind] === game?.t && wantsNexus(activeFeedMod(kind, game.k)?.install));

// A PC game runs by one way in: a UEVR profile and a mod share the pick. The other kinds each have their own.
const PC_TYPE = {pcfiles: 'mod', uevr: 'uevr'};
const slot = (kind, key) => `${PC_TYPE[kind] ? 'pc' : kind}:${key}`;
const picks = () => prefs.modPicks || {};
/** The community mod the player picked for a game and kind: its id, or null (then the app's own installs). */
export const pickedMod = (kind, key) => picks()[slot(kind, key)] || null;
export function pickMod(kind, key, id) {
  const next = {...picks()};
  if (id) next[slot(kind, key)] = id; else delete next[slot(kind, key)];
  setPref('modPicks', next);
  apply();
}

const ownSet = key => Object.keys(SETS).find(name => gameByKey(key)?.i?.ps4?.some(id => SETS[name].titles.includes(id))) || null;
/** Whether a community mod is the same project the app already installs for this game: its maker has claimed it, so the
 * list shows their entry and not the app's as well. */
export function claims(mod, key) {
  if (mod.kind === 'ps4files') return ownSet(key) === mod.id;
  const own = BUNDLED[RECIPE_FILE[mod.kind]]?.[key];
  const home = (mod.repo || homeOf(mod.kind, mod.install)).toLowerCase();
  return Boolean(own && home) && home === homeOf(mod.kind, own).toLowerCase();
}

/** Whether what's beside a PC game is this mod, by what its install recorded (data/install.js `mod`; nothing before 1.1,
 * when a game only had the app's own). */
export function isIn(mod, key, recorded) {
  const own = BUNDLED[RECIPE_FILE[mod.kind]]?.[key];
  const name = recipe => (mod.kind === 'uevr' ? homeOf('uevr', recipe) || recipe.archive : recipe.mod);
  if (mod.own) return !recorded || recorded === name(mod.install);
  return recorded === name(mod.install) || (claims(mod, key) && (!recorded || recorded === name(own)));
}

/** The community mod that installs for a game, or null when the app's own recipe does. */
export function activeFeedMod(kind, key) {
  const list = feedMods().filter(mod => mod.kind === kind && mod.games.includes(key));
  const pick = pickedMod(kind, key);
  const chosen = list.find(mod => mod.id === pick);
  if (chosen) return chosen;
  const claimed = list.find(mod => claims(mod, key));
  if (claimed) return claimed;
  const own = kind === 'ps4files' ? ownSet(key) : kind === 'ps5files' ? Object.values({...DISK, ...appFixes('diskmods')}).some(recipe => recipe.key === key) : BUNDLED[RECIPE_FILE[kind]]?.[key];
  return own ? null : list.sort((a, b) => b.pop - a.pop)[0] || null;
}

let switched = new Set();   // PC games that run by a picked mod of another type than their own
function apply() {
  addGames([...feed.games, ...foundMods().filter(mod => mod.steam || /^steam:/.test(mod.games[0])).map(mod => ({k: mod.games[0], n: mod.game,
    t: PC_TYPE[mod.kind], i: {steam: mod.steam || Number(mod.games[0].slice(6))}, ...(mod.year ? {y: mod.year} : {})}))]);
  const out = {}, now = new Set();
  for (const mod of feedMods()) {
    const file = RECIPE_FILE[mod.kind];
    if (!file) continue;
    for (const key of mod.games) {
      if (PC_TYPE[mod.kind]) {
        adoptMod(key, PC_TYPE[mod.kind]);
        if (pickedMod(mod.kind, key) === mod.id) { playAs(key, PC_TYPE[mod.kind]); now.add(key); }
      }
      if (activeFeedMod(mod.kind, key)?.id !== mod.id) continue;
      (out[file] ??= {})[BY_ID.has(mod.kind) ? mod.id : key] = mod.install;
    }
  }
  for (const key of switched) if (!now.has(key)) playAs(key, null);
  switched = now;
  setFeedFixes(out);
  version += 1;
  for (const listener of listeners) listener();
}
apply();

/** Fetches the community mods once; on any failure the last good copy stays. */
export async function refreshFeed() {
  if (found.at !== fixesVersion()) apply();   // the live fixes came in just before
  try {
    const response = await Http.request(URL, {maxBytes: 4 * 1024 * 1024});
    if (!response.ok) return;
    const {feed: next, dropped} = checkFeed(await response.json(), fixFields || (value => Boolean(value)));
    if (!next.version) return;
    if (dropped) note(`mods ${next.version}: ${dropped} dropped`);
    feed = next;
    apply();
    FileSystem.mkdir(DATA_DIR, {recursive: true});
    FileSystem.writeFile(`${FILE}.tmp`, JSON.stringify({...next, games: next.games.map(g => ({k: g.k, n: g.n, ids: g.i.ps5, y: g.y, art: g.a?.split('|')}))}), {sync: true});
    FileSystem.rename(`${FILE}.tmp`, FILE);
  } catch (error) {
    note(`mods: ${error.message}`);
  }
}
