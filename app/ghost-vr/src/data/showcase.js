// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The showcase: a player sends a clip they recorded in a game to theghostonline.dev, and once
// theghostonline has watched it, it's posted on Discord (tools/compat_server.py).
//   Clips come from the PS5's own captures. gv-tool's `clips` lists those filed under this game's title
// IDs whose .meta names the same title, and writes their thumbnails as small JPEGs; the native upload
// checks the path against the same titles before it reads a byte (engine/gv_showcase.cpp). So a clip
// can only go out from the page of the game it was recorded in.
//   Sending: start (the server answers with an id and a token), the file in parts (native, since PS5
// React's requests take only text), done. The id and token stay in <data>/showcase.json, so a stopped
// upload carries on from what the server has, and the sender can see where the clip is and remove it.
import {FileSystem, Http} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {ON_CONSOLE, installInfo} from './console.js';
import {consoleId} from './works.js';
import {tool} from './engine.js';
import {VERSION} from '../version.js';

const LIVE = 'https://theghostonline.dev/gvr/v1';
const RECORDS = `${DATA_DIR}/showcase.json`;
const THUMBS = `${DATA_DIR}/cache/clips`;
const DEV = 'http://127.0.0.1:9787';
const engine = globalThis.__ghostvr?.call ? globalThis.__ghostvr : null;
export const MAX_BYTES = 600 * 1024 * 1024;   // the server's limits (compat_server.py)
export const MAX_SECONDS = 15 * 60;

const readText = path => { try { return FileSystem.readFile(path); } catch { return null; } };
// The desktop preview can point at a local server with a file holding its address.
const SERVER = ON_CONSOLE ? LIVE : (readText(`${DATA_DIR}/dev-showcase-server`) || LIVE).trim();
const later = ms => new Promise(resolve => { setTimeout(resolve, ms); });

let records = null;
const listeners = new Set();
export const subscribeShowcase = listener => { listeners.add(listener); return () => listeners.delete(listener); };

function load() {
  if (!records) {
    try { records = JSON.parse(readText(RECORDS) || '{}'); } catch { records = {}; }
  }
  return records;
}

function save() {
  FileSystem.mkdir(DATA_DIR, {recursive: true});
  FileSystem.writeFile(RECORDS, JSON.stringify(records), {sync: true});
  for (const listener of listeners) listener();
}

export const recordOf = clip => load()[clip.path] || null;

/** The title IDs a clip may be filed under to belong to this game: the copy on this console (a PS4 or
 * PS5 title, or a PC game's Home tile) and the game's other regions. */
export function titlesOf(game) {
  const info = installInfo(game);
  return [...new Set([info?.id, info?.tile, ...(game.i?.ps4 || []), ...(game.i?.ps5 || [])]
    .filter(id => /^(CUSA|PPSA|FAKE)\d{5}$/.test(id || '')))];
}

/** This game's clips, newest first: {path, title, name, bytes, seconds, edited, thumb, when}. */
export async function listClips(game) {
  const titles = titlesOf(game);
  if (!titles.length) return [];
  const list = `${THUMBS}/list.json`;
  FileSystem.mkdir(THUMBS, {recursive: true});
  await tool('clips', {titles: titles.join(' '), out: THUMBS, list, ...(ON_CONSOLE ? {} : {root: `${DATA_DIR}/dev-av`})});
  const clips = JSON.parse(readText(list) || '[]');
  for (const clip of clips) {
    const [, y, mo, d, h, mi] = /^(\d{4})(\d\d)(\d\d)_(\d\d)(\d\d)/.exec(clip.name) || [];
    clip.when = y ? new Date(+y, mo - 1, +d, +h, +mi) : null;
  }
  return clips.sort((a, b) => (a.name < b.name ? 1 : -1));
}

let thumbBase = null;
/** Where a clip's thumbnail is drawn from: this process serves them on 127.0.0.1 (pictures come only
 * from http URLs); the preview's dev bridge does the same. */
export function thumbUrl(clip) {
  if (!clip.thumb) return null;
  const name = clip.thumb.slice(clip.thumb.lastIndexOf('/') + 1);
  if (!engine) return `${DEV}/thumb/${name}`;
  if (!thumbBase) {
    const reply = JSON.parse(engine.call('showcase.thumbs', '{}'));
    if (reply.error) return null;
    thumbBase = reply.base;
  }
  return thumbBase + name;
}

async function request(path, {method = 'GET', body, token} = {}) {
  const response = await Http.request(`${SERVER}${path}`, {method, maxBytes: 64 * 1024,
    ...(body ? {body: JSON.stringify(body)} : {}),
    headers: {'Content-Type': 'application/json', 'User-Agent': 'ghost-vr', ...(token ? {'X-Token': token} : {})}});
  let reply = {};
  try { reply = await response.json(); } catch { /* not JSON */ }
  return {status: response.status, ok: response.ok, reply};
}

// The parts of the file, native on the console; the preview's dev bridge sends them from the Mac.
async function sendParts(job, clip, game, record, offset, chunk, onProgress) {
  const args = {path: clip.path, titles: titlesOf(game).join(' '), url: `${SERVER}/showcase/${record.id}/data`,
    token: record.token, offset, bytes: clip.bytes, chunk};
  const poll = async () => {
    if (engine) return JSON.parse(engine.call('showcase.upload.poll', '{}'));
    return (await Http.request(`${DEV}/upload/${job.dev}`)).json();
  };
  if (engine) {
    const started = JSON.parse(engine.call('showcase.upload.start', JSON.stringify(args)));
    if (started.error) throw new Error(started.error);
    job.stop = () => engine.call('showcase.upload.stop', '{}');
  } else {
    const real = await Http.request(`${DEV}/upload`, {method: 'POST', body: JSON.stringify(args)});
    job.dev = (await real.json()).id;
    job.stop = () => Http.request(`${DEV}/upload/${job.dev}/stop`, {method: 'POST'});
  }
  for (;;) {
    const state = await poll();
    if (state.error) throw new Error(state.error);
    if (state.done) return;
    onProgress(state.total ? state.sent / state.total : 0);
    await later(300);
  }
}

/** Sends a clip, or carries on with one that stopped. Resolves when it's waiting for theghostonline. */
export async function sendClip(game, clip, onProgress, job = {}, report = null) {
  if (!titlesOf(game).includes(clip.title)) throw new Error('That clip wasn’t recorded in this game.');
  load();
  // A report's evidence (data/evidence.js) has a record of its own: the same clip can be in the showcase too.
  const recordKey = report ? `report:${report}:${clip.path}` : clip.path;
  let record = records[recordKey];
  let offset = 0;
  let chunk = 8 * 1024 * 1024;
  if (record?.token) {
    const {ok, reply} = await request(`/showcase/${record.id}`, {token: record.token});
    if (ok && reply.state !== 'uploading') {
      records[recordKey] = {...record, state: reply.state, page: reply.page || ''};
      save();
      return;
    }
    if (ok) offset = reply.received;
    else record = null;   // the server let it go (an upload that stopped for a day): start again
  }
  if (!record) {
    const {ok, reply} = await request('/showcase', {method: 'POST', body: {key: game.k, name: game.n, type: game.t,
      title: clip.title, clip: clip.name, bytes: clip.bytes, seconds: clip.seconds, console: consoleId(), app: VERSION,
      ...(report ? {report} : {})}});
    if (!ok) throw new Error(reply.error ? `The server didn’t take it: ${reply.error}.` : 'Couldn’t reach theghostonline.dev. Try again later.');
    record = records[recordKey] = {id: reply.id, token: reply.token, state: 'uploading', game: game.k, sent: Date.now(),
      ...(report ? {report} : {})};
    chunk = reply.chunk || chunk;
    save();
    note(`showcase ${reply.id} ${game.k} ${clip.name}`);
  }
  await sendParts(job, clip, game, record, offset, chunk, onProgress);
  const {ok, reply} = await request(`/showcase/${record.id}/done`, {method: 'POST', token: record.token});
  if (!ok) throw new Error(reply.error ? `The server didn’t take it: ${reply.error}.` : 'Couldn’t reach theghostonline.dev. Try again later.');
  records[recordKey] = {...record, state: reply.state || 'review'};
  save();
  note(`showcase ${record.id} sent${report ? ` (report ${report})` : ''}`);
}

/** Asks the server where each of these clips is now (waiting, posted, removed by theghostonline). */
export async function refreshClips(clips) {
  load();
  let changed = false;
  for (const clip of clips) {
    const record = records[clip.path];
    if (!record?.token || record.state === 'public') continue;
    try {
      const {status, ok, reply} = await request(`/showcase/${record.id}`, {token: record.token});
      if (ok && (reply.state !== record.state || (reply.page || '') !== (record.page || ''))) {
        records[clip.path] = {...record, state: reply.state, page: reply.page || ''};
        changed = true;
      } else if (status === 404 && record.state !== 'uploading') {
        delete records[clip.path];   // theghostonline deleted it
        changed = true;
      }
    } catch {
      // offline: it says what it said last time
    }
  }
  if (changed) save();
}

/** Takes a sent clip off the server and Discord. */
export async function removeClip(clip) {
  const record = recordOf(clip);
  if (!record) return;
  const {ok, status, reply} = await request(`/showcase/${record.id}`, {method: 'DELETE', token: record.token});
  if (!ok && status !== 404) throw new Error(reply.error || 'Couldn’t reach theghostonline.dev. Try again later.');
  delete records[clip.path];
  save();
  note(`showcase ${record.id} removed`);
}
