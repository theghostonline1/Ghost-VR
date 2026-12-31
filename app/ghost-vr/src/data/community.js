// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Every mod Ghost VR installs as one kind of thing, whoever made it and however it goes in: the app's own recipes
// (payloadmods, apps, diskmods, modrecipes, uevrpacks and titlemods) and the community's (modfeed.js). The Mods tab, a mod's page, its
// maker's page and a game's Mods row all read this list, so each shows the same name, the same credit and the same state.
import {GAMES, VERSIONS, familyOf, gameByKey, gameByPs4, statusOf, worksNow} from '../catalog/index.js';
import {worksVersion} from './works.js';
import {installInfo, installedGames} from './console.js';
import {appFixes, fixesVersion} from './fixes.js';
import {activeFeedMod, claims, feedMaker, feedMods, feedResults, feedStats, feedVersion, isIn, homeOf, pulledMods, pulledWhy} from './modfeed.js';
import {firmwareMismatch, modStatus} from './payloadmods.js';
import {diskMods, fileModIn} from './ps5files.js';
import {modState, setIn} from './titlemods.js';
import {setupOf, uevrPack, uevrSetupBehind} from './uevr.js';
import {fixIsOn} from './sharefix.js';
import PAYLOADS from './payloadmods.json';
import APPS from './apps.json';
import RECIPES from './modrecipes.json';
import PACKS from './uevrpacks.json';
import SETS from './titlemods.json';
import PROFILE_CREDITS from './uevrcredits.json';
import ABOUT from './modabout.json';   // what each of the app's own mods is, from its maker's page

/** What each kind is called and how it gets in, for a mod's page. */
export const KIND = {
  payload: {label: 'PS5 mod', how: 'Runs as a payload, through Payload Manager.'},
  app: {label: 'PS5 app', how: 'Goes on your Home screen as an app of its own.'},
  ps5files: {label: 'PS5 mod', how: 'Goes over the game while it runs. The game isn’t changed.'},
  ps4files: {label: 'PS4 mod', how: 'TGOVR adds it while the game runs. The game isn’t changed.'},
  pcfiles: {label: 'PC VR mod', how: 'Goes in with the game’s VR files.'},
  uevr: {label: 'UEVR profile', how: 'Goes in with UEVR.'},
  settings: {label: 'Fix', how: 'Settings only. Undo brings yours back.'},
};

export const slugOf = text => String(text || '').normalize('NFKD').toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, '').slice(0, 48) || 'mod';
const ownerOf = repo => String(repo || '').split('/')[0];
const blank = {summary: '', banner: '', card: '', shots: [], links: {}, license: '', credits: [], firmware: [], versions: [], tag: '', updated: '', added: '',
  pop: 0, works: 0, results: [], maker: ''};

function withStats(entry) {
  const stats = entry.repo && feedStats(entry.repo);
  const mod = {...entry, results: feedResults(entry.id)};
  // a maker's entry says which release is in Ghost VR; their repository can have a newer one that's still being checked
  return stats ? {...mod, tag: mod.tag || stats.tag, updated: (!mod.own && mod.updated) || stats.updated || mod.updated, pop: mod.pop || stats.pop} : mod;
}

/** Mods this app installs by itself, whose maker hasn't claimed them (then the maker's own entry stands). */
function ownMods(taken) {
  const out = [];
  const add = (kind, key, mod) => {
    const game = gameByKey(key);
    if (!game || taken.has(`${kind}:${key}`)) return;
    const about = ABOUT[mod.id] || {};
    out.push(withStats({...blank, ...mod, ...about, links: {...mod.links, ...about.links}, kind, games: [key], own: true}));
  };
  for (const [key, recipe] of Object.entries({...PAYLOADS, ...appFixes('payloadmods')})) {
    add('payload', key, {id: slugOf(recipe.mod), name: recipe.mod, by: recipe.by, repo: recipe.repo, links: {source: recipe.page},
      firmware: recipe.firmware || [], versions: recipe.version ? [recipe.version] : [], install: recipe});
  }
  for (const [key, recipe] of Object.entries(APPS)) {
    add('app', key, {id: slugOf(recipe.mod), name: recipe.mod, by: recipe.by, repo: recipe.repo, links: {source: recipe.page}, install: recipe});
  }
  for (const [id, recipe] of Object.entries(diskMods())) {
    add('ps5files', recipe.key, {id, name: recipe.mod, by: recipe.by, links: {page: recipe.page}, versions: recipe.versions, tag: recipe.tag || '',
      updated: recipe.updated || '', install: recipe});
  }
  for (const [name, set] of Object.entries({...SETS, ...appFixes('titlemods')})) {
    const game = set.titles.map(gameByPs4).find(Boolean);
    if (!game) continue;
    if (ABOUT[name]) add('ps4files', game.k, {id: name, install: set});   // a set says no more than its files
  }
  for (const [key, recipe] of Object.entries({...RECIPES, ...appFixes('modrecipes')})) {
    add('pcfiles', key, {id: slugOf(recipe.mod), name: recipe.mod, by: recipe.by, repo: homeOf('pcfiles', recipe), links: {source: recipe.page}, install: recipe});
  }
  for (const [key, pack] of Object.entries({...PACKS, ...appFixes('uevrpacks')})) {
    const repo = pack.profile?.repo || '';
    const [author, date] = PROFILE_CREDITS[key] || [];
    const by = author || ownerOf(repo);
    if (!by) continue;
    const {own} = pack;   // a mod of someone else's the profile works with, which the player downloads
    add('uevr', key, {id: `uevr-${slugOf(key)}`, name: 'VR profile', by, repo, updated: date || '', install: pack,
      links: repo ? {source: `https://github.com/${repo}`} : {page: 'https://uevr-profiles.com'},
      credits: own ? [{name: own.by, for: `${own.name}, ${own.gives}`, url: own.page}] : [],
      summary: pack.says || ''});
  }
  return out;
}

let cache = {key: '', list: [], pulled: [], byGame: new Map(), byId: new Map()};
function current() {
  const key = `${feedVersion()}|${fixesVersion()}|${worksVersion()}|${VERSIONS.length}`;
  if (cache.key === key) return cache;
  const taken = new Set();
  const theirs = [];
  for (const mod of feedMods()) {
    const games = mod.games.filter(gameByKey);
    if (!games.length) continue;
    for (const game of games) if (claims(mod, game)) taken.add(`${mod.kind}:${game}`);
    theirs.push(withStats({...mod, games, repo: mod.repo || (mod.found ? '' : homeOf(mod.kind, mod.install)), own: false}));
  }
  const gone = pulledMods().map(({why, ...mod}) => ({...mod, games: mod.games.filter(gameByKey), own: false})).filter(mod => mod.games.length);
  const every = [...theirs, ...ownMods(taken), ...gone].map(mod => ({...mod, maker: mod.maker || slugOf(mod.by), game: gameByKey(mod.games[0]), pulled: pulledWhy(mod.id)}));
  const list = every.filter(mod => !mod.pulled), pulled = every.filter(mod => mod.pulled);
  const byGame = new Map(), byId = new Map();
  for (const mod of every) if (!byId.has(mod.id)) byId.set(mod.id, mod);
  for (const mod of list) {
    for (const game of mod.games) byGame.set(game, [...(byGame.get(game) || []), mod]);
  }
  cache = {key, list, pulled, byGame, byId};
  return cache;
}

/** Every mod. The array is the same until something changes, so a screen can hold on to it. */
export const allMods = () => current().list;
export const modById = id => current().byId.get(id) || null;
/** The mods on this console that were taken off the list since: `pulled` says why. They're shown so they can come out. */
export const pulledHere = () => current().pulled.filter(mod => stateOf(mod).state !== 'none');
/** A game's mods, its other versions' too (a PS5 game's page names its PC version's mod). */
export function modsFor(game) {
  const versions = familyOf(game);
  return [...pulledHere().filter(mod => versions.some(version => mod.games.includes(version.k))),
    ...versions.flatMap(version => current().byGame.get(version.k) || [])];
}

/** Whether there's a mod for a game, any version of it. */
export const hasMods = game => { const {byGame} = current(); return familyOf(game).some(version => byGame.has(version.k)); };

// --- order --------------------------------------------------------------------------------------

// Before the site has counted anything, a mod for a whole game comes before one of 489 profiles.
const WEIGHT = {payload: 6, app: 4, ps5files: 5, ps4files: 4, pcfiles: 3, settings: 1, uevr: 0};
const standing = mod => mod.pop + 10 * mod.works;
export function byPopular(a, b) {
  return (standing(b) - standing(a)) || (WEIGHT[b.kind] - WEIGHT[a.kind])
    || (Number(worksNow(b.game)) - Number(worksNow(a.game))) || ((b.game.p || 0) - (a.game.p || 0)) || a.name.localeCompare(b.name);
}
const byNewest = (a, b) => b.updated.localeCompare(a.updated) || byPopular(a, b);
const NEW_DAYS = 45;
const daysBefore = (now, days) => new Date(now.getTime() - days * 86400e3).toISOString().slice(0, 10);

/** The mod that joined the list last, while that's news, or null. The Mods tab opens on it and marks it as new. */
export function newcomer(now = new Date()) {
  const since = daysBefore(now, NEW_DAYS), today = daysBefore(now, 0);
  return allMods().filter(mod => mod.kind !== 'settings' && mod.added >= since && mod.added <= today)
    .sort((a, b) => b.added.localeCompare(a.added) || byPopular(a, b))[0] || null;
}

/** The version of a mod's game that's on this console, or its first game. */
export const gameHere = mod => mod.games.map(gameByKey).find(game => installInfo(game)) || mod.game;

/** The Mods tab's rows, each sorted, without the empty ones: [{key, title, mods}]. */
export function modRows(now = new Date()) {
  const mods = allMods();
  const real = mods.filter(mod => mod.kind !== 'settings');
  const ps5 = real.filter(mod => mod.game.t === 'ps5vr'), ps4 = real.filter(mod => mod.game.t === 'psvr');
  const here = new Set(installedGames().map(game => game.k));
  const since = daysBefore(now, NEW_DAYS), today = daysBefore(now, 0), latest = newcomer(now);
  const rows = [
    ['yours', 'For your games', [...pulledHere(), ...mods.filter(mod => mod.games.some(key => here.has(key))).sort((a, b) => Number(hasUpdate(b)) - Number(hasUpdate(a)) || byPopular(a, b))]],
    ['popular', 'Popular', [...real].sort(byPopular).slice(0, 24)],
    ['new', 'New and updated', [...(latest ? [latest] : []), ...real.filter(mod => mod !== latest && mod.updated >= since && mod.updated <= today).sort(byNewest)]],
    ['fixes', 'Community fixes', mods.filter(mod => mod.kind === 'settings').sort(byNewest)],
    ...(Math.min(ps5.length, ps4.length) < 3 ? [['ps5', 'PS5 and PS4', [...ps5, ...ps4].sort(byPopular)]]   // a row each once there are enough
      : [['ps5', 'PS5', ps5.sort(byPopular)], ['ps4', 'PS4 PS VR', ps4.sort(byPopular)]]),
    ['pc', 'PC VR mods', real.filter(mod => mod.kind === 'pcfiles').sort(byPopular)],
    ['uevr', 'UEVR profiles', real.filter(mod => mod.kind === 'uevr').sort(byPopular)],
  ];
  return rows.filter(([, , list]) => list.length).map(([key, title, list]) => ({key, title, mods: list}));
}

/** The people behind the mods, the ones with most first: [{slug, name, avatar, links, mods}]. The same array until a mod changes. */
export function makers() {
  const now = current();
  return (now.makers ??= peopleOf(now.list));
}
function peopleOf(list) {
  const bySlug = new Map();
  for (const mod of list.filter(hasMaker)) {
    const known = feedMaker(mod.maker);
    const entry = bySlug.get(mod.maker) || {slug: mod.maker, name: known?.name || mod.by, avatar: known?.avatar || '', links: known?.links || mod.makerLinks || {}, mods: []};
    entry.mods.push(mod);
    bySlug.set(mod.maker, entry);
  }
  for (const entry of bySlug.values()) entry.mods.sort(byPopular);
  const whole = entry => entry.mods.filter(mod => mod.kind !== 'uevr').length;
  return [...bySlug.values()].sort((a, b) => (whole(b) > 0) - (whole(a) > 0) || b.mods.length - a.mods.length || a.name.localeCompare(b.name));
}
export const makerOf = slug => makers().find(maker => maker.slug === slug) || null;

/** The games with a mod, one entry a game, for the Library's list. */
export function moddedGames() {
  const {byGame} = current();
  return GAMES.map(head => familyOf(head).find(version => byGame.has(version.k))).filter(Boolean);
}

// --- on this console ----------------------------------------------------------------------------

/** Whether a mod is in place here: {here: the game's install or null, state: 'none' | 'on' | 'off'}. */
export function stateOf(mod) {
  const game = gameHere(mod);
  const here = installInfo(game);
  const none = {game, here, state: 'none'};
  if (!here) return none;
  try {
    if (mod.kind === 'payload') return {...none, state: modStatus(mod.install).installed ? 'on' : 'none'};
    if (mod.kind === 'app') return {...none, state: 'on'};   // the mod is the game that's here
    if (mod.kind === 'ps4files') return {...none, state: setIn(here.id)?.name === mod.id ? modState(here.id) : 'none'};
    if (mod.kind === 'ps5files') {
      const put = fileModIn(here.id);   // 'off' for one that was cut off on its way in: there, and not whole
      return {...none, state: put?.mod === mod.id ? (put.state === 'on' ? 'on' : 'off') : 'none'};
    }
    if (mod.kind === 'pcfiles') return {...none, state: here.method === 'mod' && isIn(mod, game.k, here.mod) ? 'on' : 'none'};
    if (mod.kind === 'settings') return {...none, state: fixIsOn(mod.install, game, here) ? 'on' : 'none'};
    if (mod.kind === 'uevr') return {...none, state: here.method === 'uevr' && isIn(mod, game.k, here.mod) ? 'on' : 'none'};
  } catch { /* unreadable: it shows as not installed */ }
  return none;
}

/** Whether a mod here is an older version than the one its maker has in Ghost VR now. The app's own recipes take whatever is
 * newest as they install, so for those only the mod's page can tell (useMod); one from its maker's disk names the file it takes. */
export function hasUpdate(mod) {
  if ((mod.own && mod.kind !== 'ps5files') || mod.pulled || mod.kind === 'settings') return false;
  const {game, here, state} = stateOf(mod);
  if (state === 'none') return false;
  const {install} = mod;
  if (mod.kind === 'ps4files') return setIn(here.id).sha256 !== install.sha256;
  if (mod.kind === 'ps5files') return fileModIn(here.id).sha256 !== install.sha256;
  if (mod.kind === 'payload') {   // a newer one than the maker's entry can be here, from before they had one
    const has = modStatus(install);
    return Boolean(install.tag) && has.tag !== install.tag && has.published.slice(0, 10) <= mod.updated;
  }
  if (mod.kind === 'uevr') return uevrSetupBehind(uevrPack(game), here);
  if (mod.found) return false;   // it takes its page's newest file as it installs; the mod's page looks for a newer one
  // One put in before its maker had an entry says which releases its files are from.
  return here.mod_setup ? here.mod_setup !== setupOf(install) : here.version !== install.parts.map(part => part.tag).join(' + ');
}
/** A card's icon for a mod that's on this console: there, or there with a newer version out; null for one that isn't. */
export const iconHere = mod => (stateOf(mod).state !== 'on' ? null : hasUpdate(mod) ? 'download' : 'ps5');
/** The mods on this console with a newer version. */
export const updatesHere = () => allMods().filter(hasUpdate);

/** What a game on this console is played with: its mod, then a shared fix on top. Their ids go with a Works and a report. */
export function inPlay(game) {
  return (current().byGame.get(game?.k) || []).filter(mod => installInfo(game) && stateOf(mod).state === 'on')
    .sort((a, b) => WEIGHT[b.kind] - WEIGHT[a.kind] || Number(a.kind === 'settings') - Number(b.kind === 'settings')).slice(0, 3);
}

/** Whether this is the mod that goes in with its game: the one the player picked, else the app's choice. A fix goes in
 * only when it's pressed. */
export function goesIn(mod) {
  if (mod.kind === 'settings') return stateOf(mod).state === 'on';
  const key = gameHere(mod).k;
  if (mod.kind === 'pcfiles' || mod.kind === 'uevr') if (mod.kind !== (gameHere(mod).t === 'mod' ? 'pcfiles' : 'uevr')) return false;
  const active = activeFeedMod(mod.kind, key);
  return mod.own ? !active : active?.id === mod.id;
}

/** What a mod is called on its own: a UEVR profile goes by its game. */
export const titleOf = mod => (mod.kind === 'uevr' && mod.name === 'VR profile' ? mod.game.n : mod.name);
/** Whose it is, in the middle of a sentence: a fix from someone who linked no name is a player's (gvr_desk.py share). */
const NOBODY = 'a-player';
export const byOf = mod => (mod.maker === NOBODY ? 'a player' : mod.by);
export const hasMaker = mod => mod.maker !== NOBODY;
/** "PS5 mod by thenayr": what it is and whose. */
export const creditOf = mod => `${KIND[mod.kind].label} by ${byOf(mod)}`;
/** Another mod of the same game that's in now, which this one would take the place of, or null. */
export const inItsPlace = mod => {
  const {game, state} = stateOf(mod);
  if (state !== 'none') return null;
  const same = new Set(mod.kind === 'pcfiles' || mod.kind === 'uevr' ? ['pcfiles', 'uevr'] : [mod.kind]);
  return [...current().pulled.filter(other => other.games.includes(game.k)), ...(current().byGame.get(game.k) || [])].find(other => other.id !== mod.id && same.has(other.kind) && stateOf(other).state !== 'none') || null;
};

/** What a mod's card and banner show about it as icons: whether it's here, works for players, fits this firmware. */
export function marksOf(mod, firmware) {
  const {state} = stateOf(mod);
  const marks = [];
  if (mod.pulled) return ['warning'];
  if (state === 'on') marks.push(hasUpdate(mod) ? 'update' : 'here');
  if (mod.works > 0 || (mod.kind !== 'settings' && statusOf(mod.game) === 'works')) marks.push('works');   // the game works; a fix has its own word
  if (firmwareMismatch({firmware: mod.firmware}, firmware)) marks.push('warning');
  return marks;
}
