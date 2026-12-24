// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// "Did it work?" (user 11-23): when a game that got a fix was played since the app last started, its page asks
// once per app version whether it works now. It works confirms the fix on theghostonline.dev/gvr (the server
// counts a Works from this version or newer, compat_server.py report_states); Still broken opens Report a
// problem with the run's logs. Which games wait for that comes from /gvr/v1/confirm.json.
//
// The same question once for a shared fix the player put on that game (data/sharefix.js): their answer counts for it.
//
// Played since the last start: the newest session log of prospero-win's ring (a PC game, from its tile) or
// TGOVR's agent.log (a PS4 game, from its last "PS VR game:" line) changed since the app last looked. Only
// changes count, so no clock is compared, and the first start of this version only looks.
import {FileSystem, Http} from '@ps5-react/core';
import {getState, setPref, note} from './state.js';
import {fixToAsk} from './sharefix.js';
import {VERSION} from '../version.js';

const SERVER = 'https://theghostonline.dev/gvr/v1';
const SESSION_LOGS = '/data/prospero-win/logs';
const TGOVR = '/data/tgovr';

const versionOf = text => (/^(\d+)\.(\d+)\.(\d+)$/.exec(text || '') || []).slice(1).map(Number);
export function atLeast(have, want) {
  const a = versionOf(have), b = versionOf(want);
  if (a.length !== 3 || b.length !== 3) return false;
  for (let i = 0; i < 3; i++) if (a[i] !== b[i]) return a[i] > b[i];
  return true;
}

function modified(dir, name, fs = FileSystem) {
  try {
    const entry = (fs.readDir(dir) || []).find(e => e.name === name);
    return entry ? String(entry.modified ?? entry.size ?? '') : '';
  } catch { return ''; }
}
// FileSystem.readFile refuses a file over 8 MiB, and TGOVR's agent.log is never cut short: past that, no PS4 game was
// asked about again. The app's eboot's tail reads the end of any file (engine/gv_bridge.cpp, as reports.js).
function readTail(path, bytes, fs = FileSystem) {
  const bridge = fs === FileSystem ? globalThis.__ghostvr : null;
  if (bridge?.tail) return bridge.tail(path, bytes) || '';
  try {
    const text = fs.readFile(path);
    return text.length > bytes ? text.slice(-bytes) : text;
  } catch { return ''; }
}

/** What ran since the last look: {key, marks} or {key: null, marks}. marks is what to remember now. */
export function playedSince(seen, installed, fs = FileSystem) {
  const next = Number.parseInt(readTail(`${SESSION_LOGS}/next.txt`, 64, fs), 10);
  const slot = Number.isInteger(next) && next >= 0 && next <= 7 ? (next + 7) % 8 : null;
  const session = slot === null ? '' : `${slot}:${modified(SESSION_LOGS, `session-${slot}.log`, fs)}`;
  const agent = modified(TGOVR, 'agent.log', fs);
  const marks = {session, agent};
  if (!seen) return {key: null, marks};   // this version's first start: look only
  let key = null;
  if (agent && agent !== seen.agent) {
    const lines = readTail(`${TGOVR}/agent.log`, 256 * 1024, fs).split('\n');
    const line = [...lines].reverse().find(l => l.includes('PS VR game:'));
    const title = line && /\((CUSA\d{5})[,)]/.exec(line)?.[1];
    if (title) key = `ps4:${title}`;
  }
  if (!key && session && session !== seen.session) {
    const text = readTail(`${SESSION_LOGS}/session-${slot}.log`, 1024 * 1024, fs);
    // a run over 1 MB goes on in a new file, which starts with its profile's name alone (reports.js slotRun)
    const tile = /\/games\/(FAKE\d+)\/entry\.ini/.exec(text)?.[1] || /^PW_REPORT\/1 .*\bprofile=(fake\d+)/.exec(text)?.[1].toUpperCase();
    const game = tile && installed.find(g => g.tile === tile);
    if (game) key = game.key;
  }
  return {key, marks};
}

/** The games waiting for a Works, from the server: {key: {state, since}}; {} when it can't be reached. */
export async function confirmList() {
  try {
    const response = await Http.request(`${SERVER}/confirm.json`, {maxBytes: 1024 * 1024});
    if (!response.ok) throw new Error(`answered ${response.status}`);
    const {games} = await response.json();
    return games && typeof games === 'object' ? games : {};
  } catch (error) {
    note(`confirm: ${error.message}`);
    return {};
  }
}

/** Whether to ask now about key: listed, fixed in this version or older, not asked in this version. */
export function shouldAsk(key, listed, asked, version = VERSION) {
  const entry = key && listed[key];
  return Boolean(entry && atLeast(version, entry.since) && asked[key] !== version);
}

/** At start: the game to ask about ({key, since} or {key, fix}), or null. Remembers what it looked at and that it asked. */
export async function gameToConfirm(installed) {
  const saved = getState().prefs.fixCheck;
  const seen = saved && saved.version === VERSION ? saved : null;
  const {key, marks} = playedSince(seen, installed);
  const asked = saved?.asked || {};
  setPref('fixCheck', {version: VERSION, ...marks, asked});
  if (!key) return null;
  const fix = fixToAsk(key);
  if (fix) {
    note(`confirm: asking about ${fix.id} in ${key}`);
    return {key, fix: fix.id};
  }
  const listed = await confirmList();
  if (!shouldAsk(key, listed, asked)) return null;
  note(`confirm: asking about ${key} (${listed[key].state} since ${listed[key].since})`);
  return {key, ...listed[key]};
}

/** The player answered (or put it off): not asked again in this version. */
export function answered(key) {
  const saved = getState().prefs.fixCheck || {version: VERSION};
  setPref('fixCheck', {...saved, asked: {...(saved.asked || {}), [key]: VERSION}});
}
