// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A report of a game that didn't work, sent with the logs of the run that went wrong. Ghost VR collects
// them itself, so a report is never only "it doesn't work"; theghostonline.dev refuses one without them
// (tools/compat_server.py) and lists it publicly with them at /gvr.
//   PC game   the tile's newest run from prospero-win's session logs, its entry.ini and ps5xr.ini, the
//             logs its VR method writes (UEVR and its loader, REFramework, OpenComposite, BepInEx), the
//             game's own (Unity's Player.log, Unreal's Saved/Logs), the files in its folder, its install
//             record and the app's own log
//   PS4 game  TGOVR's agent.log from this game's last launch, with TGOVR's firmware and build lines
//   both      context.txt: app, fixes, firmware, console model, game and runtime; kernel.txt, the
//             kernel's own account of the game's newest crash (what killed it, registers, libraries)
// Together they're what fixing a game has needed so far, so a report rarely needs a question back.
import {DeviceInfo, FileSystem, Http} from '@ps5-react/core';
import {consoleId} from './works.js';
import {VERSION as APP_VERSION} from '../version.js';
import {fixesVersion} from './fixes.js';
import {ON_CONSOLE, installInfo} from './console.js';
import {tool} from './engine.js';
import {note} from './state.js';

const SERVER = 'https://theghostonline.dev/gvr/v1';
export const REPORTS_PAGE = 'theghostonline.dev/gvr';
const SESSION_LOGS = '/data/prospero-win/logs';
const PREFIXES = '/data/prospero-win/prefixes';
const AGENT_LOG = '/data/tgovr/agent.log';
const CRASHES = '/data/ghostvr/crashes';
const CRASH_AGE = 7 * 24 * 3600;
const engine = globalThis.__ghostvr?.tail ? globalThis.__ghostvr : null;

export const PROBLEMS = [
  {key: 'start', label: 'Doesn’t start, or goes back to Home'},
  {key: 'black', label: 'Nothing in the headset'},
  {key: 'picture', label: 'Wrong picture in the headset'},
  {key: 'controls', label: 'Controllers don’t work'},
  {key: 'crash', label: 'Crashes or freezes while playing'},
  {key: 'tweak', label: 'Plays, but needs a tweak'},
];
// A game that never got as far as a run: its install stopped. Sent with the app's log, which has the error.
export const INSTALL_PROBLEM = {key: 'install', label: 'The install stopped'};

const tail = (path, bytes = 1024 * 1024) => {
  if (engine) return engine.tail(path, bytes);
  try { return FileSystem.readFile(path).slice(-bytes); } catch { return null; }
};
const list = path => { try { return FileSystem.readDir(path) || []; } catch { return []; } };
const at = line => Number(/ t=([\d.]+)/.exec(line)?.[1] || 0);
// A run's clock only moves forward, a little at a time (stats every 10 s); an older run's leftover lines
// go back in time, or jump ahead when they come from before the console last started.
const sameRun = (before, after) => !at(after) || !at(before) || (at(after) >= at(before) - 1 && at(after) - at(before) < 900);

/** The tile's newest run in the session-log ring: each run writes over the file from its start, so an
 * older run's lines follow it in the same file. */
function sessionRun(tile) {
  let best = null;
  for (let n = 0; n < 8; n++) {
    const text = tail(`${SESSION_LOGS}/session-${n}.log`);
    if (!text) continue;
    const lines = text.split('\n');
    const entry = lines.findIndex(line => line.includes(`/games/${tile}/entry.ini`));
    if (entry < 0 || (best && at(lines[entry]) <= best.time)) continue;
    let start = entry;
    while (start > 0 && sameRun(lines[start - 1], lines[start])) start--;
    let end = entry + 1;
    while (end < lines.length && sameRun(lines[end - 1], lines[end])) end++;
    best = {time: at(lines[entry]), text: lines.slice(start, end).join('\n')};
  }
  return best?.text || null;
}

/** Unity's own log for the tile's Wine profile, when the game wrote one. */
function unityLog(entryIni) {
  const profile = /^profile = (.+)$/m.exec(entryIni || '')?.[1]?.trim();
  if (!profile) return null;
  const low = `${PREFIXES}/${profile}/drive_c/users/prospero/AppData/LocalLow`;
  for (const company of list(low)) {
    for (const game of list(`${low}/${company.name}`)) {
      const text = tail(`${low}/${company.name}/${game.name}/Player.log`, 512 * 1024);
      if (text) return text;
    }
  }
  return null;
}

/** TGOVR's log from this game's newest launch, up to the next PS VR game's (a player often tries
 * another game before reporting), after the lines that say which firmware profile and build it
 * started with. */
function agentRun(titleId) {
  // A long session's start can be further back than 1 MB (Squadrons logged 968 KB in a few minutes,
  // report 33): then the last 8 MB, so a report is never refused for a game that was played
  for (const bytes of [1024 * 1024, 8 * 1024 * 1024]) {
    const run = agentRunIn((tail(AGENT_LOG, bytes) || '').split('\n'), titleId);
    if (run) return run.length <= RUN_MAX ? run : `${run.slice(0, HEAD)}\n[... the middle left out ...]\n${run.slice(-(RUN_MAX - HEAD - 64))}`;
  }
  return null;
}
const RUN_MAX = 1024 * 1024; // a run's start (memory, profile) and its end (what went wrong) when longer

function agentRunIn(lines, titleId) {
  let next = lines.length;
  for (let i = lines.length - 1; i >= 0; i--) {
    if (!lines[i].includes('PS VR game:')) continue;
    if (!lines[i].includes(titleId)) { next = i; continue; }
    const head = [];
    // TGOVR from 0.9.5 starts each line with its time ("03:28:57.123 "): the same line from another launch differs only there
    const kind = line => line.replace(/^\d\d:\d\d:\d\d\.\d{3} /, '').split(',')[0];
    for (let j = i - 1; j >= 0 && head.length < 2; j--) {
      if (/tgovr: (firmware |resident, agent)/.test(lines[j]) && !head.some(line => kind(line) === kind(lines[j]))) head.unshift(lines[j]);
    }
    return [...head, ...lines.slice(i, next)].join('\n');
  }
  return null;
}

/** Keeps each game's crash block from the kernel's log (gv-tool `crashes`), run as the app starts: the
 * log is 128 KB and fills in minutes, and a game that crashed ends with the player back here. */
export async function saveCrashes() {
  if (!ON_CONSOLE) return;
  try {
    kernelFirmware = (await tool('crashes', {out: CRASHES})).firmware || null;
  } catch (error) {
    note(`crashes: ${error.message}`);
  }
}

// The kernel's firmware (gv-tool reads it with the crashes): the system's own number can be spoofed,
// and testers on 10.01 and 10.60 sent "12.090.001".
let kernelFirmware = null;

/** The kernel's newest crash block for one of these titles from the last week. */
function kernelCrash(titles) {
  let best = null;
  for (const file of list(CRASHES)) {
    const match = /^([A-Z]{4}\d{5})_(\d+)\.txt$/.exec(file.name);
    const time = Number(match?.[2]);
    if (match && titles.includes(match[1]) && time > Date.now() / 1000 - CRASH_AGE && (!best || time > best.time)) {
      best = {time, path: `${CRASHES}/${file.name}`};
    }
  }
  return best ? tail(best.path, 64 * 1024) : null;
}

const EXTRA = 256 * 1024;   // each extra log; the server takes 3 MB a report
const HEAD = 32 * 1024;     // a long log keeps its start too: what a tool found when it started

/** A log's end, and its start when it's longer than that: REFramework's start says which game build it
 * found, then the same warning can fill the rest (RE2 2019, 11-03). */
function headAndTail(path, bytes) {
  const end = tail(path, bytes);
  if (!end || end.length < bytes) return end;
  let start = '';
  try { start = FileSystem.readFile(path).slice(0, HEAD); } catch { /* the end alone, then */ }
  return start ? `${start}\n[... the middle left out ...]\n${end.slice(HEAD)}` : end;
}
const iniValue = (ini, key) => new RegExp(`^${key} = (.+)$`, 'm').exec(ini || '')?.[1]?.trim() || '';
const parentOf = path => path.slice(0, Math.max(path.lastIndexOf('/'), 0)) || path;
const stemOf = path => path.split('/').pop().replace(/\.exe$/i, '');

/** Names and sizes of the files in a folder and one level below, so a missing or extra DLL shows. */
function listing(dir, depth = 1, prefix = '', out = []) {
  for (const entry of list(dir)) {
    if (out.length >= 400) break;
    out.push(`${prefix}${entry.name}${entry.isDirectory ? '/' : ` ${entry.size ?? ''}`}`);
    if (entry.isDirectory && depth > 0) listing(`${dir}/${entry.name}`, depth - 1, `${prefix}${entry.name}/`, out);
  }
  return out;
}

/** The newest file named like `pattern` in a folder's subfolders `<any>/<sub>`. */
function newestIn(root, sub, pattern) {
  let best = null;
  for (const group of list(root)) {
    for (const file of list(`${root}/${group.name}/${sub}`)) {
      if (pattern.test(file.name) && (!best || (file.modified || 0) > best.modified)) {
        best = {path: `${root}/${group.name}/${sub}/${file.name}`, modified: file.modified || 0};
      }
    }
  }
  return best?.path || null;
}

/** What the run was made of: versions, firmware and the game. */
function context(game, extra = []) {
  let device = {};
  try { device = DeviceInfo.get() || {}; } catch { /* the preview has none */ }
  const firmware = kernelFirmware ? `${kernelFirmware} (system says ${device.firmware || '?'})` : device.firmware || '?';
  return [`app ${APP_VERSION}`, `fixes ${fixesVersion()}`, `firmware ${firmware}`, `model ${device.model || '?'}`,
    `game ${game.k} ${game.n} (${game.t})`, ...extra].join('\n');
}

/** A PC game's logs beside its session log. */
function pcLogs(entry) {
  const logs = {};
  const add = (name, path, bytes = EXTRA) => {
    const text = path && headAndTail(path, bytes);
    if (text) logs[name] = text;
  };
  const profile = iniValue(entry, 'profile');
  const dir = iniValue(entry, 'dir');
  const exe = iniValue(entry, 'exe');
  const exeDir = exe ? parentOf(`${dir}/${exe}`) : dir;
  const user = profile ? `${PREFIXES}/${profile}/drive_c/users/prospero` : null;
  const runtime = iniValue(entry, 'runtime');
  if (runtime) add('ps5xr.ini', `/data/ghostvr/runtime/${runtime}/pcvr/ps5xr.ini`, 64 * 1024);
  if (dir) {
    add('reframework.log', `${exeDir}/re2_framework_log.txt`);
    add('bepinex.log', `${exeDir}/BepInEx/LogOutput.log`);
    add('install.json', `${dir}/ghostvr.json`, 64 * 1024);
    const deep = exeDir !== dir && exeDir.startsWith(`${dir}/`);
    const files = [...listing(dir), ...(deep ? listing(exeDir, 0, `${exeDir.slice(dir.length + 1)}/`) : [])];
    if (files.length) logs['files.txt'] = files.join('\n');
  }
  if (user) {
    add('uevr.log', exe ? `${user}/AppData/Roaming/UnrealVRMod/${stemOf(exe)}/log.txt` : null);
    if (dir) add('uevr_loader.log', `${exeDir}/uevr_loader.log`, 64 * 1024);
    add('opencomposite.log', `${user}/AppData/Local/OpenComposite/logs/opencomposite.log`);
    if (!logs['opencomposite.log']) add('opencomposite.log', `${exeDir}/opencomposite.log`);
    add('unreal.log', newestIn(`${user}/AppData/Local`, 'Saved/Logs', /\.log$/i));
  }
  add('app.log', '/data/ghostvr/app.log', 64 * 1024);
  return logs;
}

/** The logs a report of this game sends, or why there are none: {logs, missing}. */
export function collectLogs(game, failed) {
  const info = installInfo(game);
  if (!info && failed) {
    const app = tail('/data/ghostvr/app.log', 64 * 1024);
    if (!app) return {logs: null, missing: 'The app’s log is missing, so there’s nothing to send.'};
    const logs = {'app.log': app, 'context.txt': context(game, [`install ${failed.source} stopped: ${failed.error}`,
      ...(failed.detail?.path ? [`folder ${failed.detail.path}`] : [])])};
    // What the folder held: report 79 said "No VR files in /mnt/usb0/pcvr/RE2" and nothing showed why.
    const files = failed.detail?.path ? listing(failed.detail.path, 2) : [];
    if (files.length) logs['files.txt'] = files.join('\n');
    return {logs, install: true};
  }
  if (!info) return {logs: null, missing: 'Install it and play it once first: the report sends that run’s log.'};
  if (game.t === 'psvr') {
    const agent = agentRun(info.id);
    if (!agent) return {logs: null, missing: 'Play it once with TGOVR running first: the report sends TGOVR’s log of that run.'};
    const logs = {'agent.log': agent, 'context.txt': context(game, [`title ${info.id}`])};
    const kernel = kernelCrash([info.id]);
    if (kernel) logs['kernel.txt'] = kernel;
    return {logs};
  }
  const tile = info.tile;
  const run = tile && sessionRun(tile);
  if (!run) return {logs: null, missing: 'Start it once from its tile first: the report sends the log of that run.'};
  const logs = {'session.log': run};
  const entry = tail(`/data/ghostvr/games/${tile}/entry.ini`, 64 * 1024);
  if (entry) logs['entry.ini'] = entry;
  const unity = unityLog(entry);
  if (unity) logs['Player.log'] = unity;
  Object.assign(logs, pcLogs(entry));
  const kernel = kernelCrash([tile]);
  if (kernel) logs['kernel.txt'] = kernel;
  logs['context.txt'] = context(game, [`tile ${tile}`, `method ${iniValue(entry, 'method')}`, `runtime ${iniValue(entry, 'runtime')}`,
    `runtime release ${tail(`/data/ghostvr/runtime/${iniValue(entry, 'runtime')}/.ghostvr-runtime`, 256) || 'dev'}`]);
  return {logs};
}

/** Sends the report; resolves with its number on the list. */
export async function sendReport(game, problem, logs) {
  const body = JSON.stringify({key: game.k, name: game.n, type: game.t, problem, console: consoleId(), app: APP_VERSION,
    fixes: fixesVersion(), logs});
  const response = await Http.request(`${SERVER}/report`, {method: 'POST', body, maxBytes: 64 * 1024,
    headers: {'Content-Type': 'application/json'}});
  let reply = {};
  try { reply = await response.json(); } catch { /* not JSON */ }
  if (!response.ok) throw new Error(reply.error ? `The report wasn’t taken: ${reply.error}.` : 'Couldn’t reach theghostonline.dev. Try again later.');
  return reply.id;
}
