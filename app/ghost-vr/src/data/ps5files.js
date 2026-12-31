// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// PS5 game file mods: a mod that changes or adds files of a PS5 game the player has. Its pack (tools/gvmod.py) holds the
// maker's own data and which pieces to take from the player's copy, never the game. gv-tool (engine/gv_mod.h) checks the
// copy is the right one, puts the files together and places them in ShadowMount's backports/<TITLE> folder, which lies
// over the game while it runs. The game itself isn't changed, and Remove takes out exactly what went in.
//   A game in an image can only be opened by ShadowMount while nothing runs, not Ghost VR either: for that one Ghost VR
// closes, the tool does the work, and it opens Ghost VR again (finishFileMods says how it went).
//   A maker who hands out finished files on their own Yandex Disk has a recipe in diskmods.json instead (SazanOFF's VR mode
// for Resident Evil 7): the download comes from their link each time, never from us, and has to be the one that was checked.
// The recipe says which files in it go over the game, so the plan is written here and nothing of the game is read.
import {Archives, BackHandler, Downloads, FileSystem, Http, Platform} from '@ps5-react/core';
import {needSpace} from './drives.js';
import {tool} from './engine.js';
import {appFixes, feedFix} from './fixes.js';
import {DATA_DIR, note} from './state.js';
import DISK from './diskmods.json';

const WORK = `${DATA_DIR}/ps5mods`;
const APP_TITLE = 'PPSA99480';
// The console, or the desktop preview's stand-in for one: its files in a folder of the app's data.
let env = {root: Platform.OS === 'ps5' ? '' : `${DATA_DIR}/console`};
export const setFileModEnv = next => { env = {...env, ...next}; };

const readText = path => { try { return FileSystem.readFile(path); } catch { return null; } };
const drop = path => { if (FileSystem.exists(path)) FileSystem.removeTree(path); };
const recordOf = id => `${WORK}/${id}.txt`;
const resultOf = id => `${WORK}/${id}.result.txt`;

/** Every mod from its maker's own disk, by id. */
export const diskMods = () => ({...DISK, ...appFixes('diskmods')});
/** The one for a game, or null. */
export const diskModFor = game => (game && Object.values(diskMods()).find(recipe => recipe.key === game.k)) || null;
const recipeOf = mod => feedFix('filemods', mod) || diskMods()[mod];

/** The file mod a PS5 title has: {mod, sha256, version, state, target, vr2, has(path)}, or null. `state` is 'on', or 'placing' for one that was cut
 * off on its way in. The folder it's in can be gone (the player deleted it): then there's none. */
export function fileModIn(id) {
  const text = readText(recordOf(id));
  if (!text?.startsWith('gvmod-in 1\n')) return null;
  const value = name => new RegExp(`^${name} (.*)$`, 'm').exec(text)?.[1] || '';
  const record = {mod: value('mod'), sha256: value('sha256'), version: value('version'), state: value('state'), target: value('root'),
    vr2: Boolean(value('vr2')), has: path => text.includes(` ${path}\n`)};
  return record.mod && FileSystem.exists(`${env.root}${record.target}`) ? record : null;
}

/** Whether a disk mod went in with its extra, the part the player chooses (the Russian voices). */
export const hasExtra = (recipe, record) => Boolean(recipe.extra && record?.has(recipe.extra.files[0].path));

/** What a PS5 title is on this console: {kind: 'folder' | 'image' | 'package' | 'none', version, readable, backport, shadowmount}. */
export const gameFiles = id => tool('modinfo', {title: id, root: env.root});

/** Why a mod can't go in with this copy of the game, or ''. */
export function fileModBlocker(name, recipe, id, files) {
  if (!recipe.titles.includes(id)) return `${name} works with ${recipe.titles.join(', ')}, and this console has ${id}.`;
  if (!files) return '';
  if (files.version && !recipe.versions.includes(files.version)) return `${name} is made for game version ${recipe.versions.join(' or ')}. This console has ${files.version}.`;
  if (recipe.changes && files.kind === 'package') return `${name} changes the game’s own files. That takes the game as a folder or an image in ShadowMount, and this one is an installed package.`;
  return '';
}

export const NO_SHADOWMOUNT = 'ShadowMount+ isn’t answering, and it lays the mod over the game. Start it from Payload Manager before you play.';
/** Whether Ghost VR has to close while the mod goes in. */
export const closesFor = (recipe, files) => Boolean(files && recipe.changes && !recipe.files && files.kind === 'image' && !files.readable);

const YANDEX = 'https://cloud-api.yandex.net/v1/disk/public/resources';
/** Where a disk mod's file can be fetched right now: Yandex gives each download an address of its own. Asked by the link
 * its maker shares, and nothing about the player goes with it. */
async function diskAddress(name, recipe) {
  const ask = async path => {
    const answer = await Http.request(`${YANDEX}${path}public_key=${encodeURIComponent(recipe.disk)}`, {maxBytes: 256 * 1024});
    if (answer.ok) return answer.json();
    note(`ps5files: Yandex Disk answered ${answer.status} for ${recipe.disk}`);
    throw new Error(answer.status === 404 ? `${recipe.by} has taken the download of ${name} down`
      : [403, 423, 429].includes(answer.status) ? 'Yandex Disk has handed this file out too often for now. Try again tomorrow' : 'Yandex Disk isn’t answering. Try again later');
  };
  const file = await ask('?fields=size,sha256&');
  if (file.sha256 !== recipe.sha256) throw new Error(`${recipe.by} has a newer ${name} up, and Ghost VR hasn’t checked it yet. Try again in a few days`);
  const {href} = await ask('/download?');
  if (!/^https:\/\/[\w.-]+\.yandex\.(net|ru)\//.test(href || '')) throw new Error('Yandex Disk isn’t answering. Try again later');
  return href;
}

/** The plan for gv-tool (engine/gv_mod.h): each file whole, from where it is in the download. */
export function diskPlan(recipe, extra) {
  const files = [...recipe.files, ...(extra && recipe.extra ? recipe.extra.files : [])];
  return ['gvmod 1', ...recipe.titles.map(id => `title ${id}`), ...recipe.versions.map(version => `version ${version}`),
    ...files.flatMap(({path, size, sha256}) => [`file ${size} ${sha256} ${path}`, `take ${size} ${recipe.folder}/${path}`]),
    `end ${files.length} ${files.reduce((sum, file) => sum + file.size, 0)}`, ''].join('\n');
}

const DEAD_MS = 180000;   // a job done with Ghost VR closed says it's alive every few seconds
/** What a job done with Ghost VR closed last said: {state: 'busy' | 'ok' | 'fail', text, percent}, or null. */
function resultAt(path) {
  const text = readText(path) || '';
  const [, at, percent, mod] = /^busy (\d+) (\d+) (.*)/.exec(text) || [];
  if (mod) return Date.now() - at * 1000 < DEAD_MS ? {state: 'busy', text: mod, percent: Number(percent)} : {state: 'fail', text: 'It was cut off on its way in.'};
  const [, state, rest] = /^(ok|fail) (.*)/.exec(text) || [];
  return state ? {state, text: rest} : null;
}

/** Puts a mod in, or a newer version of it in its place. job.detail: {id, mod, name, closes, extra}. */
export async function installFileMod(job, game, report) {
  const {id, mod, name} = job.detail;
  const recipe = recipeOf(mod);
  if (!recipe) throw new Error('This mod isn’t on the list any more');
  if (resultAt(resultOf(id))?.state === 'busy') throw new Error(`A mod is still going into ${game.n}. Give it a moment.`);
  const files = await gameFiles(id);
  const why = fileModBlocker(name, recipe, id, files);
  if (why) throw new Error(why);
  if (closesFor(recipe, files) && !job.detail.closes) throw new Error(`Ghost VR has to close to put ${name} in. Install it from the mod’s own page.`);
  FileSystem.mkdir(WORK, {recursive: true});
  const zip = `${WORK}/${id}.zip`, pack = `${WORK}/${id}.pack`, stop = `${WORK}/${id}.${job.id}.stop`;
  drop(pack);
  drop(resultOf(id));
  try {
    report('download', 0);
    // the download and what's in it, beside each other for a moment
    if (recipe.disk) needSpace(DATA_DIR, recipe.bytes + recipe.size + 256 * 1024 * 1024, name);
    const url = recipe.disk ? await diskAddress(name, recipe) : recipe.url;
    if (job.state && job.state !== 'running') throw new Error('Cancelled');
    const task = Downloads.enqueue({url, destination: zip, sha256: recipe.sha256, expectedBytes: recipe.bytes, rejectHtml: true, recoverCompleted: true});
    job.stop = () => task.cancel?.();
    const off = task.subscribe?.(snap => report('download', (snap.written || 0) / recipe.bytes, {bytes: snap.written || 0, total: recipe.bytes}));
    try { await task.done; } finally { off?.(); }
    report('unpack', 0);
    const out = Archives.extract({sources: [zip], destination: pack, maxBytes: recipe.size + 256 * 1024 * 1024});
    job.stop = () => out.cancel?.();
    await out.done;
    drop(zip);
    if (job.state && job.state !== 'running') throw new Error('Cancelled');
    if (recipe.disk) FileSystem.writeFile(`${pack}/gvmod.txt`, diskPlan(recipe, job.detail.extra));
    job.stop = () => FileSystem.writeFile(stop, 'stop\n');
    report('files', 0);
    note(`ps5files: ${mod} into ${id}`);
    const done = await tool('modput', {title: id, mod, sha256: recipe.sha256, from: pack, record: recordOf(id), result: resultOf(id), stop, root: env.root,
      wait: APP_TITLE, reopen: APP_TITLE, says: `${name} is going into ${game.n}. Ghost VR opens again when it’s done.`},
    {onProgress: (at, total) => { if (total) report('files', at / total, {bytes: at, total}); }, onReady: () => BackHandler.exitApp()});
    report('files', 1);
    note(`ps5files: ${mod} in ${id}: ${done.files} files`);
    return done;
  } finally {
    job.stop = null;
    for (const path of [zip, `${zip}.complete`, pack, stop]) drop(path);   // half a download stays till the next start, to go on from
  }
}

/** Takes a title's mod out: its own files and nothing else. */
export async function removeFileMod(job, game, report) {
  report('remove', 0);
  const done = await tool('modout', {title: job.detail.id, record: recordOf(job.detail.id), root: env.root});
  note(`ps5files: ${job.detail.mod} out of ${job.detail.id}: ${done.files} files`);
  report('remove', 1);
  return done;
}

/** Before a PS5 game starts: a mod that brings PS VR2 to it needs the console to know it as a PS VR2 game, and the console
 * forgets that when the game is added to it anew (moved, or its database rebuilt). */
export async function readyFileMod(id) {
  if (!fileModIn(id)?.vr2) return;
  const {marked} = await tool('modmark', {title: id, record: recordOf(id), root: env.root});
  if (marked) note(`ps5files: ${id} is marked for PS VR2 again`);
}

/** At the app's start: how the mods went that it closed for, [{id, state, text, percent}] (`text` is the mod's id, or why it failed),
 * with what they left behind taken away. One that's still going in (the player opened Ghost VR before it was done) is 'busy':
 * ask again in a moment. */
export function finishFileMods() {
  let names = [];
  try { names = (FileSystem.readDir(WORK) || []).map(entry => entry.name); } catch { return []; }
  const out = names.map(name => /^(PPSA\d{5})\.result\.txt$/.exec(name)?.[1]).filter(Boolean).map(id => ({id, ...resultAt(resultOf(id))})).filter(one => one.state);
  const busy = new Set(out.filter(one => one.state === 'busy').map(one => one.id));
  for (const name of names) {
    if (/\.(zip|pack|stop|part|resume|complete|result\.txt)$/.test(name) && !busy.has(name.slice(0, 9))) drop(`${WORK}/${name}`);
  }
  for (const {id, state, text} of out) if (state !== 'busy') note(`ps5files: while Ghost VR was closed, ${id}: ${state} ${text}`);
  return out;
}
