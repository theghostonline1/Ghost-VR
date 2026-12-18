// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Nexus Mods (nexusmods.com), through its own API and nothing else: the mod lists, pictures and descriptions are asked for
// as a screen shows them and aren't kept, as its terms want (no copies of its data here or on our server). What's in the
// app is our own: which of Ghost VR's games is which there (nexusgames.json) and where a mod's files go (nexuslayout.js).
//
//   Looking needs no account (api.nexusmods.com/v2/graphql).
//   Signing in, two ways (engine/gv_nexus.cpp does the network side of both). The player's own Personal API Key, sent from
//   their phone to a page this console shows on the home network (a code to scan, then copy and paste on Nexus's API keys
//   page), or from <data>/nexus/key.txt. Or, once Nexus has approved Ghost VR, Nexus's own page (SSO): open it from a code
//   and press Authorise, and Nexus gives Ghost VR a key of its own. No password comes here, and the key stays on this console.
//   Downloading: a Premium account's files come straight from the API. A free account has to press Download on the file's own
//   page, so the console's browser opens there, and gv-tool reads the link the page gives a mod manager (nxm://).
//
// `app.slug` in nexusapp.json is the name Nexus gives an app it has approved; it can also come with the live fixes. With none,
// only the player's own key signs in.
import {Archives, Downloads, FileSystem, Http, Linking, Platform} from '@ps5-react/core';
import APP from './nexusapp.json';
import {liveFix} from './fixes.js';
import {DATA_DIR, note} from './state.js';
import {tool} from './engine.js';
import {VERSION} from '../version.js';

const ON_CONSOLE = Platform.OS === 'ps5';
export const NEXUS_DIR = `${DATA_DIR}/nexus`;
const SESSION = `${NEXUS_DIR}/session.json`;
const read = path => { try { return FileSystem.readFile(path); } catch { return ''; } };
// The preview and the tests can talk to a stand-in (tests/app/nexus_stub.py); the console only ever to Nexus.
const server = () => (!ON_CONSOLE && /^http:\/\/127\.0\.0\.1:\d+$/.exec(read(`${NEXUS_DIR}/server.txt`).trim())?.[0]) || 'https://api.nexusmods.com';

// Nexus's rule for every app: say which one is asking.
const HEADERS = {'Application-Name': 'Ghost VR', 'Application-Version': VERSION, 'User-Agent': `GhostVR/${VERSION} (PlayStation 5)`};
const PAGE_ROOT = 'https://www.nexusmods.com';

export const modUrl = (domain, id) => `${PAGE_ROOT}/${domain}/mods/${id}`;
/** A file's own page with the button that hands its link to a mod manager. */
export const fileUrl = (domain, id, file) => `${modUrl(domain, id)}?tab=files&file_id=${file}&nmm=1`;

// --- asking -------------------------------------------------------------------------------------

/** What went wrong, for the player. Nexus's own words only where they help. */
function refusal(status) {
  if (status === 401) return 'Nexus Mods doesn’t know this sign-in any more. Sign in again in Settings';
  if (status === 403) return 'Nexus Mods wants this file downloaded from its own page';
  if (status === 404) return 'That file isn’t on Nexus Mods any more';
  if (status === 429) return 'Nexus Mods’ limit for this hour is used up. Try again later';
  return status >= 500 ? 'Nexus Mods is having trouble. Try again later' : `Nexus Mods said ${status}`;
}

/** An address in an error, down to its site: a download address holds a pass to the file. */
const plain = error => String(error?.message || error).replace(/https?:\/\/([\w.-]+)[^\s"']*/g, '$1');

async function ask(url, options = {}) {
  let response;
  try {
    response = await Http.request(url, {maxBytes: 4 * 1024 * 1024, ...options, headers: {...HEADERS, ...options.headers}});
  } catch (error) {
    note(`nexus: ${plain(error)}`);
    throw new Error('Nexus Mods didn’t answer. Check the console’s internet');
  }
  if (!response.ok) throw Object.assign(new Error(refusal(response.status)), {status: response.status});
  return response.json();
}

const kept = new Map();   // answers, for going back and forth between screens
const KEEP_MS = 10 * 60000;
async function graph(query, variables) {
  const key = JSON.stringify([query.length, variables]);
  const had = kept.get(key);
  if (had && Date.now() - had.at < KEEP_MS) return had.data;
  const answer = await ask(`${server()}/v2/graphql`, {method: 'POST', body: JSON.stringify({query, variables}), headers: {'Content-Type': 'application/json'}});
  if (!answer?.data) {
    note(`nexus: ${String(answer?.errors?.[0]?.message || 'no data').slice(0, 200)}`);
    throw new Error('Nexus Mods changed how it answers. Ghost VR needs an update for it');
  }
  if (kept.size > 60) kept.delete(kept.keys().next().value);
  kept.set(key, {at: Date.now(), data: answer.data});
  return answer.data;
}
export const forgetAnswers = () => kept.clear();

// --- what it says -------------------------------------------------------------------------------

const ENTITY = {amp: '&', lt: '<', gt: '>', quot: '"', apos: '\'', nbsp: ' ', '#39': '\'', hellip: '…', ndash: '–', mdash: '—', rsquo: '’', lsquo: '‘', ldquo: '“', rdquo: '”', bull: '•'};
const entities = text => text.replace(/&(#x[0-9a-f]{1,6}|#\d{1,7}|\w{2,8});/gi, (whole, name) => {
  if (ENTITY[name.toLowerCase()]) return ENTITY[name.toLowerCase()];
  const code = /^#x/i.test(name) ? parseInt(name.slice(2), 16) : name[0] === '#' ? parseInt(name.slice(1), 10) : NaN;
  return code >= 32 && code < 0x110000 && !(code >= 0xd800 && code < 0xe000) ? String.fromCodePoint(code) : whole;
});
// Control and direction characters, zero-width ones and the picture characters the app's fonts don't draw.
const JUNK = /[\u0000-\u0008\u000b-\u001f\u007f-\u009f\u200b-\u200f\u2028-\u202e\u2060-\u206f\ufe00-\ufe0f\ufeff]|\p{Extended_Pictographic}/gu;
const line = (value, max) => entities(typeof value === 'string' ? value : '').replace(/\[\/?\w+[^\]]{0,200}\]/g, '').replace(/<[^>]{0,400}>/g, ' ').replace(JUNK, '').replace(/\s+/g, ' ').trim().slice(0, max);

/** A description's BBCode as plain paragraphs: [{text, head?}], pictures, videos and link addresses left out. */
export function paragraphs(bbcode, max = 60) {
  const text = entities(String(bbcode || '').slice(0, 60000)
    .replace(/<br\s*\/?>/gi, '\n')
    .replace(/\[(img|youtube|video|table)[^\]]*\][\s\S]*?\[\/\1\]/gi, '')
    .replace(/\[\*\]/g, '\n• ').replace(/\[\/?(list|center|left|right|quote|code|spoiler|line|heading|indent)[^\]]*\]/gi, '\n')
    .replace(/\[size=["']?([4-9])["']?\]\s*((?:(?!\[\/size\])[\s\S]){1,140})\[\/size\]/gi, '\n\u0001$2\n')
    .replace(/\[\/?[a-z]+\d?(=[^\]]*)?\]/gi, '').replace(/<[^>]{0,400}>/g, ''))
    .replace(/https?:\/\/[^\s]{60,}/g, '');
  const out = [];
  for (const raw of text.split('\n')) {
    const head = raw.includes('\u0001');
    const clean = raw.replace(JUNK, '').replace(/[━─=_*~-]{4,}/g, '').replace(/\s+/g, ' ').trim();
    if (!clean || clean === '•') continue;
    out.push(head && clean.length <= 90 && !clean.startsWith('•') ? {text: clean, head: true} : {text: clean});
    if (out.length >= max) break;
  }
  return out;
}

const count = value => (Number.isFinite(Number(value)) && Number(value) > 0 ? Math.floor(Number(value)) : 0);
const day = value => /^\d{4}-\d{2}-\d{2}/.exec(value || '')?.[0] || '';
const PICTURE = /^(https:\/\/(staticdelivery|images)\.nexusmods\.com|http:\/\/127\.0\.0\.1:\d+)\/[\w./%()+-]+$/;
const picture = value => (typeof value === 'string' && PICTURE.test(value) && !value.includes('..') && value.length < 300 ? value : '');

/** A mod as the app shows it, or null for one it doesn't list: adult, taken down or hidden. */
function readMod(raw, game) {
  const id = count(raw?.modId), name = line(raw?.name, 100);
  if (!id || !name || raw.adultContent || (raw.status && raw.status !== 'published')) return null;
  return {id, gid: game.gid, domain: game.domain, name, by: line(raw.uploader?.name || raw.author, 48), maker: line(raw.author, 60),
    summary: line(raw.summary, 400), version: line(raw.version, 24), likes: count(raw.endorsements), downloads: count(raw.downloads),
    updated: day(raw.updatedAt), added: day(raw.createdAt), card: picture(raw.thumbnailLargeUrl) || picture(raw.pictureUrl), picture: picture(raw.pictureUrl)};
}

const FIELDS = 'modId name summary version author endorsements downloads createdAt updatedAt status adultContent pictureUrl thumbnailLargeUrl uploader{name}';

export const SORTS = {popular: 'endorsements', updated: 'updatedAt', new: 'createdAt', downloads: 'downloads'};
export const PAGE = 24;

// "VR" as a word or the end of a mod's own name (VHVR, ServoVR), not VRAM, OVR settings or the middle of another word.
const SAYS_VR = /(^|[^A-Z])VR(?![A-Z]{2}|\d\d|S\b)|UEVR|\b(?!OVR|SVR|DVR|AVR)[A-Z0-9]{1,6}VR\b|\bVRIK/;
export const saysVr = name => SAYS_VR.test(name);
// Vests and gun stocks with an app of their own on a PC: nothing here to send them to.
const HAPTICS = /b-?haptics|\bowo\b|truegear|protube|forcetube|skinetic|strikervr/i;
export const isHaptics = name => HAPTICS.test(name || '');

/** The filter for a game's list. A flat game lists its VR mods only (`vr`), Skyrim VR and Fallout 4 VR the ones their
 * makers marked for them (`tags`) and any that say VR. */
export function filterFor(game, words = '') {
  const is = value => [{value, op: 'EQUALS'}];
  const name = String(words).split(/\s+/).map(word => word.replace(/[*%_\\"]/g, '')).filter(Boolean).slice(0, 5).map(value => ({value, op: 'WILDCARD'}));
  const filter = {op: 'AND', gameDomainName: is(game.domain), adultContent: is(false), status: is('published')};
  if (name.length) filter.name = name;
  if (game.vr || game.tags) filter.filter = [{op: 'OR', name: [{value: 'VR', op: 'WILDCARD'}], ...(game.tags ? {tag: game.tags.map(value => ({value, op: 'EQUALS'}))} : {})}];
  return filter;
}

/** A page of a game's mods: {total, mods, next}; next is the offset of the next page, or 0. Nexus can only look for the letters
 * "VR", so a flat game's pages are its longest ones: most of what comes back is something else. */
export async function listMods(game, {sort = 'popular', words = '', offset = 0, size = game.vr ? 80 : PAGE} = {}) {
  const data = await graph(`query($filter:ModsFilter,$sort:[ModsSort!],$offset:Int,$count:Int){mods(filter:$filter,sort:$sort,offset:$offset,count:$count){totalCount nodes{${FIELDS}}}}`,
    {filter: filterFor(game, words), sort: [{[SORTS[sort] || SORTS.popular]: {direction: 'DESC'}}], offset, count: size});
  const nodes = Array.isArray(data.mods?.nodes) ? data.mods.nodes : [];
  const total = count(data.mods?.totalCount);
  const mods = nodes.map(raw => readMod(raw, game)).filter(mod => mod && !isHaptics(mod.name) && (!game.vr || saysVr(mod.name)));
  return {total, mods, next: nodes.length === size && offset + size < total ? offset + size : 0};
}

// What a file's category is, best first; the rest (old versions, archived, removed) aren't offered.
const FILE_ORDER = ['MAIN', 'UPDATE', 'OPTIONAL', 'MISCELLANEOUS'];

export function readFiles(list) {
  return (Array.isArray(list) ? list : []).map(raw => ({id: count(raw.fileId), name: line(raw.name, 90) || line(raw.uri, 90), version: line(raw.version, 24),
    kind: FILE_ORDER.indexOf(String(raw.category || '').toUpperCase()), file: typeof raw.uri === 'string' ? raw.uri.slice(0, 200) : '', size: count(raw.sizeInBytes),
    date: count(raw.date), first: Boolean(raw.primary), about: line(raw.description, 240)}))
    .filter(file => file.id && file.kind >= 0 && file.file)
    .sort((a, b) => a.kind - b.kind || Number(b.first) - Number(a.first) || b.date - a.date);
}

const FILES = 'modFiles(modId:$mod,gameId:$game){fileId name version category uri date primary sizeInBytes description}';

/** One mod with its description, files and what it needs, or null when Nexus has it no more. */
export async function getMod(game, id) {
  const data = await graph(`query($mod:ID!,$game:ID!){mod(modId:$mod,gameId:$game){${FIELDS} description modRequirements{nexusRequirements{nodes{modId modName gameId externalRequirement url notes}}}} ${FILES}}`,
    {mod: String(id), game: String(game.gid)});
  const mod = data.mod && readMod(data.mod, game);
  if (!mod) return null;
  const needs = (data.mod.modRequirements?.nexusRequirements?.nodes || []).map(raw => ({id: raw.externalRequirement ? 0 : count(raw.modId), name: line(raw.modName, 80),
    here: !raw.gameId || count(raw.gameId) === game.gid, why: line(raw.notes, 160)})).filter(need => need.name).slice(0, 12);
  return {...mod, about: paragraphs(data.mod.description), files: readFiles(data.modFiles), needs};
}

/** The file of a mod an install recipe wants: the newest whose name on the files page fits, a main one first. */
export async function recipeFile(part) {
  const [domain, id] = part.nexus.split('/');
  const fits = new RegExp(part.asset, 'i');
  const file = (await getFiles(part.gid, Number(id))).filter(one => fits.test(one.name)).sort((a, b) => a.kind - b.kind || b.date - a.date)[0];
  if (!file) throw new Error(`The mod’s page on Nexus Mods has no file like ${part.asset} any more`);
  return {domain, gid: part.gid, id: Number(id), file};
}

/** Only a mod's files (an install recipe's part, an update check). */
export async function getFiles(gid, id) {
  const data = await graph(`query($mod:ID!,$game:ID!){${FILES}}`, {mod: String(id), game: String(gid)});
  return readFiles(data.modFiles);
}

/** The paths inside a file's archive, which Nexus lists without a download: [] when it doesn't. */
export async function filePaths(gid, id, file, max = 400) {
  const data = await graph('query($mod:Int!,$game:Int!,$file:Int!,$count:Int){modFileContents(filter:{gameId:[{value:$game}],modId:[{value:$mod}],fileId:[{value:$file}]},count:$count){totalCount nodes{filePath fileSize}}}',
    {mod: id, game: gid, file, count: max});
  const nodes = data.modFileContents?.nodes || [];
  return {paths: nodes.map(node => String(node.filePath || '').replace(/\\/g, '/')).filter(Boolean), total: count(data.modFileContents?.totalCount)};
}

// --- the account --------------------------------------------------------------------------------

const listeners = new Set();
let account;
const changed = () => { account = undefined; for (const listener of listeners) listener(); };
export const subscribeNexus = listener => { listeners.add(listener); return () => listeners.delete(listener); };

function session() {
  try {
    const saved = JSON.parse(FileSystem.readFile(SESSION));
    return typeof saved.key === 'string' && saved.key ? saved : null;
  } catch { return null; }
}

/** The signed-in account, {name, premium}, or null. The same object until it changes. */
export function nexusState() {
  if (account === undefined) {
    const saved = session();
    account = saved ? {name: saved.name || 'Nexus Mods', premium: Boolean(saved.premium)} : null;
  }
  return account;
}

const appSlug = () => liveFix('nexusapp', 'app')?.slug || APP.app?.slug || '';
/** Whether the sign-in on Nexus's own page is on: Nexus has approved Ghost VR and given it its app name. */
export const canSignIn = () => Boolean(appSlug());

// The sign-in's own line: in the eboot on the console, through the dev bridge in the preview. The bridge's calls go one
// after another, as the eboot's do: a stop sent as the panel starts again mustn't land after the new start.
let turn = Promise.resolve();
async function native(name, args = {}) {
  const bridge = globalThis.__ghostvr;
  if (bridge?.call) return JSON.parse(bridge.call(name, JSON.stringify(args)) || '{}');
  const answer = turn.then(async () => (await Http.request('http://127.0.0.1:9787/nexus', {method: 'POST', body: JSON.stringify({name, args})})).json());
  turn = answer.catch(() => {});
  return answer;
}

async function keep(key) {
  const who = await ask(`${server()}/v1/users/validate.json`, {headers: {apikey: key}});
  FileSystem.mkdir(NEXUS_DIR, {recursive: true});
  // only what the app uses: no e-mail address, no account number
  FileSystem.writeFile(`${SESSION}.tmp`, JSON.stringify({key, name: line(who.name, 40), premium: Boolean(who.is_premium), checked: Date.now()}), {sync: true});
  FileSystem.chmod(`${SESSION}.tmp`, 0o600);
  FileSystem.rename(`${SESSION}.tmp`, SESSION);
  note(`nexus: signed in${who.is_premium ? ' (Premium)' : ''}`);   // no name: app.log goes with some reports
  changed();
  return nexusState();
}

const later = ms => new Promise(resolve => { setTimeout(resolve, ms); });
let attempt = 0;

/** Signs in on Nexus's page. onStep('page', url) gives the page to open, onStep('check') says Authorise was pressed. Resolves
 * with the account, or null when stopNexusSignIn (or another sign-in) ended it. */
export async function signInNexus({onStep = () => {}, pollMs = 1000} = {}) {
  const mine = ++attempt;
  const slug = appSlug();
  if (!slug) throw new Error('Signing in to Nexus Mods isn’t switched on yet');
  const begun = await native('nexus.sso.start', {slug});
  if (begun.error) throw new Error(begun.error);
  note('nexus: sign-in started');
  if (mine === attempt) onStep('page', begun.url);
  while (mine === attempt) {
    const now = await native('nexus.sso.poll');
    if (mine !== attempt) break;
    if (now.key) { onStep('check'); return keep(now.key); }
    if (now.state === 'failed' || now.state === 'idle') {
      note(`nexus: sign-in stopped: ${now.error || now.state}`);
      throw new Error(now.error || 'The sign-in stopped. Start again');
    }
    await later(pollMs);
  }
  return null;
}

/** Ends either sign-in (the panel closed). */
export function stopNexusSignIn() {
  attempt += 1;
  native('nexus.sso.stop').catch(() => {});
  native('nexus.keypage.stop').catch(() => {});
}

/** What a key Nexus turned down, or no answer, means for the player (on the phone and here). */
const keyTrouble = error => (error?.status === 401 || error?.status === 403 ? 'Nexus Mods didn’t take that key. Copy the whole key and paste it again.'
  : error?.status ? error.message : 'Your PS5 couldn’t reach Nexus Mods. Check its internet and try again.');

/** Signs in with the player's own Personal API Key, sent from their phone: onStep('page', url) gives the page for the code,
 * onStep('check') says a key came, onStep('page', url, trouble) that it didn't work (the phone says so too). Resolves with
 * the account, or null when stopNexusSignIn (or another sign-in) ended it. */
export async function signInWithKey({onStep = () => {}, pollMs = 1000} = {}) {
  const mine = ++attempt;
  const begun = await native('nexus.keypage.start');
  if (begun.error) throw new Error(begun.error);
  note('nexus: page for the phone open');
  if (mine === attempt) onStep('page', begun.url);
  while (mine === attempt) {
    const now = await native('nexus.keypage.poll');
    if (mine !== attempt) break;
    if (now.key) {
      onStep('check');
      try {
        const who = await keep(now.key);
        await native('nexus.keypage.result', {ok: true, name: who.name}).catch(() => {});   // the page closes once the phone has it
        return who;
      } catch (error) {
        const trouble = keyTrouble(error);
        note(`nexus: the phone's key didn't sign in${error?.status ? ` (${error.status})` : ''}`);
        await native('nexus.keypage.result', {ok: false, error: trouble}).catch(() => {});
        if (mine === attempt) onStep('page', begun.url, trouble);
      }
    } else if (now.state === 'failed' || now.state === 'idle') {
      note(`nexus: page for the phone closed: ${now.error || now.state}`);
      throw new Error(now.error || 'The page for your phone closed. Start again');
    }
    await later(pollMs);
  }
  return null;
}

/** The player's own key from <data>/nexus/key.txt (put there over FTP): null when there is none. The file goes once it signs in. */
export async function takeKeyFile() {
  const path = `${NEXUS_DIR}/key.txt`;
  const key = read(path).trim();
  if (!key) return null;
  let who;
  try { who = await keep(key); } catch (error) {
    throw new Error(error?.status === 401 || error?.status === 403 ? 'Nexus Mods didn’t take the key in key.txt' : keyTrouble(error));
  }
  FileSystem.remove(path);
  return who;
}

/** Forgets the key here. The player can also take it back on their Nexus account page. */
export function signOutNexus() {
  try { FileSystem.remove(SESSION); } catch { /* none */ }
  note('nexus: signed out');
  changed();
}

/** Whether the account is still Premium, asked once a day (it decides how files come). */
export async function refreshNexus(now = Date.now()) {
  const saved = session();
  if (!saved || now - (saved.checked || 0) < 24 * 3600e3) return;
  try {
    await keep(saved.key);
  } catch (error) {
    if (error.status === 401) signOutNexus();
  }
}

/** A text that leaves the console, without the key if it ever got in there (data/reports.js). */
export function withoutNexusKey(text) {
  const key = session()?.key;
  return key && text ? text.split(key).join('(nexus key)') : text;
}

// --- downloading --------------------------------------------------------------------------------

const LINK = /^nxm:\/\/([a-z0-9]+)\/mods\/(\d+)\/files\/(\d+)\?(.+)$/i;
/** A page's link to a file: {domain, id, file, key, expires}, or null. */
export function readLink(url) {
  const found = LINK.exec(url || '');
  if (!found) return null;
  const query = Object.fromEntries(found[4].split('&').map(part => part.split('=')).map(([key, value]) => [key, decodeURIComponent(value || '')]));
  return /^[\w-]{4,200}$/.test(query.key || '') && /^\d{9,11}$/.test(query.expires || '')
    ? {domain: found[1].toLowerCase(), id: Number(found[2]), file: Number(found[3]), key: query.key, expires: query.expires} : null;
}

/** Waits for the player to press Download on the file's page, which opens in the console's browser. */
async function linkFromPage(want, onWait) {
  const page = fileUrl(want.domain, want.id, want.file);
  // Waiting first, so the link is caught however fast the page gives it.
  const waiting = tool('nxm', {want: `nxm://${want.domain}/mods/${want.id}/files/${want.file}`, after: Math.floor(Date.now() / 1000) + 60, seconds: 600});
  waiting.catch(() => {});
  let opened = false;
  try { opened = Linking.openURL(page); } catch { opened = false; }
  if (!opened) throw new Error('The console’s browser didn’t open');
  onWait?.(page);
  let url;
  try { ({url} = await waiting); } catch (error) {
    note(`nexus: ${error.message}`);
    throw new Error('No download was started on Nexus Mods’ page. Sign in there, press Slow download and try again');
  }
  const link = readLink(url);
  if (!link || link.id !== want.id || link.file !== want.file) throw new Error('Nexus Mods’ page gave another file’s link. Try again');
  return link;
}

const CDN = /^https:\/\/([\w-]+\.)*(nexusmods\.com|nexus-cdn\.com)\//i;

/** Where a file can be downloaded from now. `want` is {domain, id, file}. */
export async function downloadUrl(want, {onWait} = {}) {
  const saved = session();
  if (!saved) throw new Error('Sign in to Nexus Mods first, in Settings');
  const at = `${server()}/v1/games/${want.domain}/mods/${want.id}/files/${want.file}/download_link.json`;
  const get = async query => {
    const list = await ask(`${at}${query}`, {headers: {apikey: saved.key}});
    const url = (Array.isArray(list) ? list : []).map(item => item?.URI).find(uri => CDN.test(uri || '') || (!ON_CONSOLE && /^http:\/\/127\.0\.0\.1:/.test(uri || '')));
    if (!url) throw new Error('Nexus Mods gave no address for that file');
    return encodeURI(decodeURI(url));   // file names there hold spaces
  };
  if (saved.premium) {
    try { return await get(''); } catch (error) {
      if (error.status !== 403) throw error;
      note('nexus: the account isn’t Premium any more');   // then it goes through the page
    }
  }
  const link = await linkFromPage(want, onWait);
  return get(`?key=${encodeURIComponent(link.key)}&expires=${link.expires}`);
}

/** A file's own name on disk. */
export const safeName = name => String(name || '').replace(/[^\w.() +-]+/g, '_').replace(/^\.+/, '').slice(-120) || 'file';

// Nexus's newer files have an address with no name in it (5b/51/f7/<id>), so what one is shows in its first bytes.
const KIND = [[/^zip/, 'zip'], [/^7z/, '7z'], [/^rar/, 'rar'], [/^(tar|gz|xz)/, 'tar']];
const ENDING = /\.(zip|7z|rar|tar|gz|xz|tgz|dll|pak|ucas|utoc|esp|esm|esl|bsa|ba2|lua|json|ini|cfg|txt|exe|hbm|npc|saber|sav|melon|sabersave|assets|uasset)$/i;
/** What a downloaded file is called: its own name when that has an ending, else the name on its page with the ending its bytes say. */
export function fileNameOf(file, kind) {
  const own = safeName(file.file.split('/').pop());
  if (ENDING.test(own)) return own;
  if (ENDING.test(file.name)) return safeName(file.name);
  const ending = KIND.find(([test]) => test.test(kind || ''))?.[1];
  return `${safeName(file.name)}${ending ? `.${ending}` : ''}`;
}

const sizeOf = path => { try { return FileSystem.stat(path)?.size ?? -1; } catch { return -1; } };

/** Downloads a file once into <data>/nexus/files and gives its path; one that's there whole already is used as it is.
 * `file` is one of getFiles'; hooks: onWait(page), onProgress(done, total), follow(task, onChange), alive() which throws once the job
 * was stopped (the page's link can come minutes later). */
export async function fetchFile({domain, gid, id, file}, {onWait, onProgress, alive, follow = task => task.done} = {}) {
  const folder = `${NEXUS_DIR}/files/${gid}-${id}-${file.id}`;
  const mark = `${folder}/done.json`;
  try {
    const {name, size} = JSON.parse(FileSystem.readFile(mark));
    if (name && sizeOf(`${folder}/${name}`) === size) return `${folder}/${name}`;
  } catch { /* not here yet */ }
  const url = await downloadUrl({domain, id, file: file.id}, {onWait});
  alive?.();
  FileSystem.mkdir(folder, {recursive: true});
  const part = `${folder}/download`;
  const task = Downloads.enqueue({url, destination: part, rejectHtml: true, recoverCompleted: true});
  try {
    await follow(task, snap => onProgress?.(snap.written, snap.total || file.size));
  } catch (error) {
    throw new Error(plain(error));
  }
  let kind = '';
  try { ({kind} = Archives.inspect([part])); } catch { kind = ''; }   // a single file, not an archive
  const name = fileNameOf(file, kind);
  if (FileSystem.exists(`${folder}/${name}`)) FileSystem.remove(`${folder}/${name}`);
  FileSystem.rename(part, `${folder}/${name}`);
  for (const sidecar of [`${part}.complete`, `${part}.resume`]) if (FileSystem.exists(sidecar)) FileSystem.remove(sidecar);
  FileSystem.writeFile(mark, JSON.stringify({name, size: sizeOf(`${folder}/${name}`)}), {sync: true});
  return `${folder}/${name}`;
}

/** The downloaded file goes once it's in the game: it can be downloaded again. */
export function dropFile(path) {
  const folder = path.slice(0, path.lastIndexOf('/'));
  if (folder.startsWith(`${NEXUS_DIR}/files/`) && FileSystem.exists(folder)) FileSystem.removeTree(folder);
}
