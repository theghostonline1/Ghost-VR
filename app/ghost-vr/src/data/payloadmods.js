// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// PS5 payload mods: a community mod for a PS5 game that runs as payloads beside the game, as VIVR (thenayr) puts
// GTA VI in PS VR2. A recipe (payloadmods.json) says where the mod's releases are, which of its files runs once
// with the game closed (`once`, when it has one), which one stays resident, and the log lines each writes.
//   Install VR takes the mod's newest release at the time of the press, checks each file against the SHA-256
// GitHub lists for it, and puts the files in Payload Manager's own folder, where PM's upload would (PM loads only
// from there). The resident file goes in PM's autoload, so it starts with the console as its README asks. Then
// PM runs the one-time file and starts the resident one now, and each step counts only once the mod's own log
// says it worked. A newer release replaces the files the same way; the mod's resident launcher takes over from a
// running older one by itself. Remove VR stops it, undoes the one-time step and takes the files and the autoload
// line away; the mod's own settings and logs stay.
import {Downloads, FileSystem, Http, Platform} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {liveFix} from './fixes.js';
import RECIPES from './payloadmods.json';

export const PM_PAYLOADS = '/data/pldmgr/payloads';
export const PM_AUTOLOAD = '/data/pldmgr/autoload.txt';
const GITHUB = 'https://api.github.com/repos';
const WORK = '/data/ghostvr/payloadmods';
const RECORD = 'ghostvr.json';
const START_WAIT_MS = 30000;

export const PM_MISSING = 'Needs Payload Manager, which isn’t on this console.';
export const PM_DOWN = 'Payload Manager isn’t answering. Open it once, then try again.';

// The console, or the desktop preview's stand-in for one: its files under a folder of the app's data, and the
// Payload Manager tests/app/dev_bridge.py simulates. Tests set their own.
let env = Platform.OS === 'ps5'
  ? {root: '', pm: 'http://127.0.0.1:8084'}
  : {root: `${DATA_DIR}/console`, pm: 'http://127.0.0.1:18084'};
export const setPayloadEnv = next => { env = {...env, ...next}; };

const later = ms => new Promise(resolve => { setTimeout(resolve, ms); });
const readText = path => { try { return FileSystem.readFile(path); } catch { return null; } };
/** A file a mod keeps under /data, its log for one; null when it isn't there. */
export const readOwn = path => readText(at(path));
/** The end of a file a mod keeps under /data, null when it isn't there. On the console through the eboot's tail, as
 * reports.js reads: FileSystem.readFile refuses a file over 8 MiB, and a mod's log of a long session can grow past that. */
export const tailOwn = (path, bytes) => {
  const engine = globalThis.__ghostvr?.tail ? globalThis.__ghostvr : null;
  try { return engine ? engine.tail(at(path), bytes) : FileSystem.readFile(at(path)).slice(-bytes); } catch { return null; }
};
const base = path => path.slice(path.lastIndexOf('/') + 1);
const stem = name => name.replace(/\.elf$/i, '');
const at = path => `${env.root}${path}`;
const lines = text => (text || '').split('\n').map(line => line.trim()).filter(Boolean);
const removeTree = path => {
  if (!FileSystem.exists(path)) return;
  if (FileSystem.removeTree) FileSystem.removeTree(path);
  else FileSystem.remove(path, {recursive: true});
};

/** The mod for a game, as the live fixes or the app have it, or null. */
export const payloadMod = game => (game && (liveFix('payloadmods', game.k) || RECIPES[game.k])) || null;

/** Every recipe, by catalog key (the catalog builder and the tests read the same file). */
export const PAYLOAD_MODS = RECIPES;

/** Whether the mod works with this copy of the game (its title ID). */
export const supports = (recipe, id) => Boolean(recipe && id && recipe.titles.includes(id));

/** Where Payload Manager keeps a payload file (its own upload puts <name>.elf in local/<name>/), and its autoload line. */
export const folderOf = asset => `${PM_PAYLOADS}/local/${stem(asset)}`;
export const entryOf = asset => `local/${stem(asset)}`;
/** The release files a recipe installs: the one-time payload when there is one, and the resident one; an app's zip (apps.js). */
const filesOf = recipe => (recipe.asset ? [recipe.asset] : [recipe.once?.asset, recipe.resident.asset].filter(Boolean));
const elfOf = asset => `${folderOf(asset)}/${asset}`;
/** The release file a recipe names: exactly that, or with * for the part that changes (an app's zip: BotW-VR-v*.zip). */
const isFile = (name, wanted) => (wanted.includes('*')
  ? new RegExp(`^${wanted.split('*').map(part => part.replace(/[.+?^${}()|[\]\\]/g, '\\$&')).join('.*')}$`).test(name) : name === wanted);

/** "13.60" from "13.60", "13.600.000" or "13.600.001"; null for anything else. */
export function firmwareOf(text) {
  const match = /^(\d{1,2})\.(\d{2})/.exec(String(text || '').trim());
  return match ? `${Number(match[1])}.${match[2]}` : null;
}

/** The firmware the mod is made for doesn't match this console's (null when either is unknown). */
export function firmwareMismatch(recipe, firmware) {
  const now = firmwareOf(firmware);
  if (!recipe?.firmware?.length || !now) return null;
  return recipe.firmware.includes(now) ? null : now;
}

// --- Payload Manager -----------------------------------------------------------------------------

/** Whether this console has Payload Manager, and whether its autoload lists the mod's resident payload. */
export function pmState(recipe) {
  const present = FileSystem.exists(at(PM_PAYLOADS));
  const list = lines(readText(at(PM_AUTOLOAD)));
  return {present, canAutoload: present && FileSystem.exists(at(PM_AUTOLOAD)), autoload: list.includes(entryOf(recipe.resident.asset))};
}

/** Puts the resident payload in Payload Manager's autoload (last, after the rest) or takes it out. Lines that start
 * the same payload from another folder (an earlier copy uploaded by hand) go too, so an older one never starts
 * after this one and takes over from it. */
export function setAutoload(recipe, on) {
  const path = at(PM_AUTOLOAD);
  if (!FileSystem.exists(path)) return false;
  const all = lines(readText(path));
  const ours = entryOf(recipe.resident.asset);
  const others = all.filter(line => line !== ours && !line.startsWith('!')
    && FileSystem.exists(at(`${PM_PAYLOADS}/${line}/${recipe.resident.asset}`)));
  const kept = all.filter(line => line !== ours && !others.includes(line));
  FileSystem.writeFile(path, `${(on ? [...kept, ours] : kept).join('\n')}\n`, {sync: true});
  if (others.length) note(`payloadmods: autoload lines for another copy of ${recipe.resident.asset} taken out: ${others.join(', ')}`);
  note(`payloadmods: ${recipe.mod} ${on ? 'starts with the console (Payload Manager autoload)' : 'is out of Payload Manager autoload'}`);
  return true;
}

/** Asks Payload Manager to start a payload from its folder, as its web UI does (0.6.1: POST with these headers). */
async function pmLoad(path) {
  let response;
  try {
    response = await Http.request(`${env.pm}/loadpayload:${path}`, {method: 'POST', maxBytes: 64 * 1024,
      headers: {'X-PLDMGR-Request': '1', Origin: env.pm}});
  } catch {
    throw new Error(PM_DOWN);
  }
  if (!response.ok) throw new Error(`Payload Manager didn’t start ${base(path)} (it answered ${response.status})`);
  note(`payloadmods: Payload Manager started ${path}`);
}

/** The text a log gained after `from` characters once `done` finds what it waits for; null after `ms`. */
async function waitForLog(path, from, done, ms) {
  const end = Date.now() + ms;
  for (;;) {
    const text = (readText(at(path)) || '').slice(from);
    if (done(text)) return text;
    if (Date.now() >= end) return null;
    await later(250);
  }
}

const has = (text, marks) => marks.some(mark => text.includes(mark));
const lastLine = text => lines(text).pop() || '';

/** Runs the one-time payload (or its undo) and resolves with its log's lines from this run; rejects with its reason. */
async function runOnce(recipe, undo = false) {
  const {once} = recipe;
  const marker = at(once.undo);
  if (undo) {
    FileSystem.mkdir(marker.slice(0, marker.lastIndexOf('/')), {recursive: true});
    FileSystem.writeFile(marker, 'undo\n', {sync: true});
  } else if (FileSystem.exists(marker)) {
    FileSystem.remove(marker);
  }
  try {
    const from = (readText(at(once.log)) || '').length;
    await pmLoad(elfOf(once.asset));
    const text = await waitForLog(once.log, from, run => has(run, once.done), START_WAIT_MS);
    if (text === null) throw new Error(`${once.asset} didn’t report back in ${START_WAIT_MS / 1000} s (its log: ${once.log})`);
    if (!has(text, once.ok)) throw new Error(`${once.asset}: ${lastLine(text)}`);
    return text;
  } finally {
    if (undo && FileSystem.exists(marker)) FileSystem.remove(marker);
  }
}

/** Starts the resident payload and resolves once its log says it's resident (at once for one that writes no log). */
async function startResident(recipe) {
  const {resident} = recipe;
  if (!resident.log || !resident.ready) return pmLoad(elfOf(resident.asset));
  // A new launcher writes its log from the top; an old line must not count as this start.
  if (FileSystem.exists(at(resident.log))) FileSystem.remove(at(resident.log));
  await pmLoad(elfOf(resident.asset));
  const text = await waitForLog(resident.log, 0, run => run.includes(resident.ready), START_WAIT_MS);
  if (text === null) throw new Error(`${resident.asset} didn’t start in ${START_WAIT_MS / 1000} s (its log: ${resident.log})`);
  return text;
}

/** Asks a running resident payload to end: its stop file, with a lock that isn't its own (it checks both). */
function stopResident(recipe) {
  const {resident} = recipe;
  if (!resident.stop || !resident.lock) return false;
  FileSystem.mkdir(at(resident.stop.slice(0, resident.stop.lastIndexOf('/'))), {recursive: true});
  FileSystem.writeFile(at(resident.stop), 'stop\n', {sync: true});
  if (FileSystem.exists(at(resident.lock))) FileSystem.remove(at(resident.lock));
  return true;
}

// --- releases -----------------------------------------------------------------------------------

/** The mod's newest release with every file the recipe needs, each with GitHub's SHA-256. */
export async function newestRelease(recipe) {
  const response = await Http.request(`${GITHUB}/${recipe.repo}/releases?per_page=20`, {maxBytes: 2 * 1024 * 1024,
    headers: {'User-Agent': 'ghost-vr', Accept: 'application/vnd.github+json'}});
  if (response.status === 403 || response.status === 429) {
    throw new Error('GitHub is turning away requests from this network for now (its hourly limit). Try again later.');
  }
  if (!response.ok) throw new Error(`GitHub said ${response.status} for ${recipe.repo}`);
  const wanted = filesOf(recipe);
  const releases = (await response.json())
    .filter(release => release && !release.draft && (recipe.pre || !release.prerelease))
    .sort((a, b) => String(b.published_at || '').localeCompare(String(a.published_at || '')));
  for (const release of releases) {
    if (recipe.tag && release.tag_name !== recipe.tag) continue;   // a community mod installs the release it was checked with
    const assets = wanted.map(name => (release.assets || []).find(asset => isFile(asset.name, name)));
    if (assets.some(asset => !asset)) continue;   // a release with notes only, or other files
    const files = {};
    for (const [n, asset] of assets.entries()) {
      const sha256 = /^sha256:([0-9a-f]{64})$/.exec(asset.digest || '')?.[1];
      if (!sha256) throw new Error(`${recipe.repo} ${release.tag_name}: GitHub lists no checksum for ${asset.name}, so it isn’t installed`);
      const pin = (recipe.pins || []).find(item => item.asset === asset.name);
      if (pin && pin.sha256 !== sha256) {
        throw new Error(`${asset.name} in ${release.tag_name} changed since ${recipe.mod} was checked, so it isn’t installed until it’s checked again`);
      }
      files[wanted[n]] = {name: asset.name, url: asset.browser_download_url, size: asset.size, sha256};   // under the recipe's name for it
    }
    return {tag: release.tag_name, published: release.published_at || '', page: release.html_url || recipe.page, files};
  }
  throw new Error(`${recipe.repo} has no release ${recipe.tag ? `${recipe.tag} ` : ''}with ${wanted.join(' and ')}`);
}

// --- state --------------------------------------------------------------------------------------

/** What's on the console: {installed, tag, published} (tag '' for files put there by hand), from PM's folder. */
export function modStatus(recipe) {
  const installed = filesOf(recipe).every(asset => FileSystem.exists(at(elfOf(asset))));
  let record = {};
  try { record = JSON.parse(readText(at(`${folderOf(recipe.resident.asset)}/${RECORD}`)) || '{}') || {}; } catch { record = {}; }
  return {installed, tag: installed ? record.tag || '' : '', published: installed ? record.published || '' : ''};
}

/** The release to offer when it's newer than the one installed, else null. */
export function newerThan(status, release) {
  if (!release || !status.installed) return null;
  if (!status.tag) return release;   // put there by hand: Ghost VR can't tell which one, so it offers the newest
  if (release.tag === status.tag) return null;
  return String(release.published) > String(status.published) ? release : null;
}

// One look at the releases per game while the app runs (GitHub allows 60 an hour without an account).
const looked = new Map();
/** The newest release, looked up once per app run (again with `fresh`); null when GitHub can't be asked. */
export async function lookNewest(recipe, fresh = false) {
  if (!fresh && looked.has(recipe.repo)) return looked.get(recipe.repo);
  let release = null;
  try { release = await newestRelease(recipe); } catch (error) { note(`payloadmods: ${recipe.repo}: ${error.message}`); }
  looked.set(recipe.repo, release);
  return release;
}

/** The release that was just installed, so the page doesn't offer it as an update. */
export const seenRelease = (recipe, release) => { looked.set(recipe.repo, release); };

/** How the game's last session with the mod ended, from the resident payload's log ("frame generation ran"). */
export function lastSession(recipe) {
  const mark = recipe.resident.log && recipe.resident.closed;
  const line = mark ? lines(readText(at(recipe.resident.log))).filter(item => item.includes(mark)).pop() : null;
  if (!line) return null;
  const text = line.slice(line.indexOf(mark) + mark.length);
  return text.endsWith(')') ? text.slice(0, -1) : text;
}

// --- install and remove -------------------------------------------------------------------------

function follow(job, task, onChange) {
  job.stop = () => task.cancel?.();
  const off = onChange && task.subscribe ? task.subscribe(onChange) : null;
  return Promise.resolve(task.done).finally(() => { off?.(); job.stop = null; });
}

/** PM's own record of an upload, which its list shows (written once; PM keeps its own fields). */
function pmMeta(dir, asset) {
  if (FileSystem.exists(`${dir}/meta.json`)) return;
  const when = new Date().toISOString().replace(/\.\d+Z$/, '+0000');
  FileSystem.writeFile(`${dir}/meta.json`, `${JSON.stringify({schema: 2, kind: 'local', filename: asset, installed_at: when,
    origin: 'web_upload', origin_detail: 'Ghost VR'}, null, 2)}\n`, {sync: true});
}

/** Install VR (and Update VR): job.detail.id is the game's title ID on this console. Resolves with the record. */
export async function installPayloadMod(job, game, report) {
  const recipe = payloadMod(game);
  if (!recipe) throw new Error(`${game.n} has no PS5 mod Ghost VR installs`);
  if (!supports(recipe, job.detail?.id)) {
    throw new Error(`${recipe.mod} works with ${recipe.titles.join(', ')} only, and this console has ${job.detail?.id || 'another copy'}`);
  }
  if (!pmState(recipe).present) throw new Error(PM_MISSING);

  report('download', 0);
  const release = await newestRelease(recipe);
  note(`payloadmods: ${recipe.mod} ${release.tag} for ${game.k}`);
  const work = at(`${WORK}/${stem(recipe.repo.split('/')[1])}/${release.tag}`);
  FileSystem.mkdir(work, {recursive: true});
  const names = Object.keys(release.files);
  const total = names.reduce((sum, name) => sum + release.files[name].size, 0);
  let done = 0;
  for (const name of names) {
    const file = release.files[name];
    await follow(job, Downloads.enqueue({url: file.url, destination: `${work}/${name}`, sha256: file.sha256, expectedBytes: file.size,
      rejectHtml: true, recoverCompleted: true}), snap => report('download', total ? (done + (snap.written || 0)) / total : 0,
      {bytes: done + (snap.written || 0), total}));
    done += file.size;
  }
  // The download checked each file against GitHub's SHA-256; a file that isn't there now never gets placed.
  report('verify', 0);
  for (const name of names) {
    if ((FileSystem.stat(`${work}/${name}`)?.size ?? -1) !== release.files[name].size) throw new Error(`${name} didn’t download whole`);
  }
  report('verify', 1);

  report('vr', 0);
  for (const name of names) {
    const dir = at(folderOf(name));
    const target = `${dir}/${name}`;
    FileSystem.mkdir(dir, {recursive: true});
    if (FileSystem.exists(target)) {
      if (FileSystem.exists(`${target}.previous`)) FileSystem.remove(`${target}.previous`);
      FileSystem.rename(target, `${target}.previous`);
    }
    FileSystem.rename(`${work}/${name}`, target);
    FileSystem.chmod(target, 0o777);
    pmMeta(dir, name);
  }
  const autoload = setAutoload(recipe, true);
  report('vr', 1);

  report('start', 0);
  if (recipe.once) await runOnce(recipe);
  report('start', 0.5);
  await startResident(recipe);
  const record = {mod: recipe.mod, tag: release.tag, published: release.published, page: release.page,
    installed: new Date().toISOString(), title: job.detail.id, autoload,
    files: Object.fromEntries(names.map(name => [name, release.files[name].sha256]))};
  FileSystem.writeFile(at(`${folderOf(recipe.resident.asset)}/${RECORD}`), `${JSON.stringify(record, null, 1)}\n`, {sync: true});
  removeTree(work);
  looked.set(recipe.repo, release);
  report('start', 1);
  note(`payloadmods: ${recipe.mod} ${release.tag} installed and running${autoload ? ', starts with the console' : ' (no autoload list: load it once per console start)'}`);
  return record;
}

/** Remove VR: stops the resident payload, undoes the one-time step, takes the files and the autoload line away. */
export async function removePayloadMod(job, game, report) {
  const recipe = payloadMod(game);
  if (!recipe) throw new Error(`${game.n} has no PS5 mod Ghost VR installs`);
  report('remove', 0);
  // The undo first: with Payload Manager down nothing changes, so Remove VR can be pressed again once it's up.
  let undone = false;
  if (recipe.once && FileSystem.exists(at(elfOf(recipe.once.asset)))) {
    try {
      await runOnce(recipe, true);
      undone = true;
    } catch (error) {
      if (error.message === PM_DOWN) throw error;
      note(`payloadmods: ${recipe.once.asset} undo: ${error.message}`);   // e.g. the game itself is gone
    }
  }
  const stopped = FileSystem.exists(at(elfOf(recipe.resident.asset))) && stopResident(recipe);
  report('remove', 0.6);
  setAutoload(recipe, false);
  for (const asset of filesOf(recipe)) removeTree(at(folderOf(asset)));
  report('remove', 1);
  note(`payloadmods: ${recipe.mod} removed (${stopped ? 'asked to stop' : 'was not installed'}, ${recipe.once ? `one-time step ${undone ? 'undone' : 'not undone'}` : 'no one-time step'})`);
  return {stopped, undone};
}
