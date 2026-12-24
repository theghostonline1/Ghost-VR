// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// "Did it work?" (app/ghost-vr/src/data/confirm.js): which game was played since the app last looked (the newest
// session log of prospero-win's ring for a PC tile, TGOVR's agent.log for a PS4 game), and whether to ask.
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-confirm-'));
writeFileSync(join(temp, 'confirm.mjs'), readFileSync(join(source, 'confirm.js'), 'utf8')
  .replace("import {FileSystem, Http} from '@ps5-react/core';", 'const FileSystem = globalThis.__cfFs, Http = {};')
  .replace("import {getState, setPref, note} from './state.js';", 'const getState = () => ({prefs: {}}), setPref = () => {}, note = () => {};')
  .replace("import {fixToAsk} from './sharefix.js';", 'const fixToAsk = () => null;')
  .replace("import {VERSION} from '../version.js';", "const VERSION = '1.0.10';"));
globalThis.__cfFs = {};
const {playedSince, shouldAsk, atLeast} = await import(join(temp, 'confirm.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };

// A console's files: path -> {text, modified}
function fs(files) {
  return {
    readDir(dir) { return Object.entries(files).filter(([p]) => dirname(p) === dir).map(([p, f]) => ({name: p.slice(dir.length + 1), modified: f.modified})); },
    readFile(path) { if (!files[path]) throw new Error('none'); return files[path].text; },
  };
}
const installed = [{key: 'steam:620980', tile: 'FAKE79002'}, {key: 'steam:356400', tile: 'FAKE79012'}];
const files = {
  '/data/prospero-win/logs/next.txt': {text: '3', modified: 1},
  '/data/prospero-win/logs/session-2.log': {text: 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79002/entry.ini profile=x', modified: 100},
  '/data/tgovr/agent.log': {text: '12:00:00.000 tgovr: PS VR game: Beat Saber (CUSA12878, version 02.04), pid 1\n', modified: 50},
};

const first = playedSince(null, installed, fs(files));
expect('the first start of a version only looks', first.key === null && first.marks.session === '2:100' && first.marks.agent === '50');
const same = playedSince(first.marks, installed, fs(files));
expect('nothing changed: nothing to ask about', same.key === null);
const pc = playedSince(first.marks, installed, fs({...files, '/data/prospero-win/logs/session-2.log': {...files['/data/prospero-win/logs/session-2.log'], modified: 200}}));
expect('a PC tile ran: its game, from the newest session log', pc.key === 'steam:620980');
const ps4 = playedSince(first.marks, installed, fs({...files, '/data/tgovr/agent.log': {text: files['/data/tgovr/agent.log'].text + '13:00:00.000 tgovr: PS VR game: Statik (CUSA06929, version 01.00), pid 2\n', modified: 60}}));
expect('a PS4 game ran: its title from TGOVR\'s last PS VR game line', ps4.key === 'ps4:CUSA06929');
const ring = playedSince(first.marks, installed, fs({...files, '/data/prospero-win/logs/next.txt': {text: '4', modified: 2},
  '/data/prospero-win/logs/session-3.log': {text: 'tile entry: /data/ghostvr/games/FAKE79012/entry.ini', modified: 300}}));
expect('the ring moved on: the new newest slot is read', ring.key === 'steam:356400');

const chunk = playedSince(first.marks, installed, fs({...files, '/data/prospero-win/logs/session-2.log': {text: 'PW_REPORT/1 build=x profile=fake79012 cycle=0 pid=9 time=1\nREC seq=90000 t=9 alive', modified: 400}}));
expect('a run over 1 MB: its game from the chunk\'s first line', chunk.key === 'steam:356400');

const listed = {'steam:620980': {state: 'fixed', since: '1.0.10'}, 'ps4:CUSA06929': {state: 'waiting', since: '1.0.11'}};
expect('fixed in this version: ask', shouldAsk('steam:620980', listed, {}, '1.0.10'));
expect('asked already in this version: don\'t', !shouldAsk('steam:620980', listed, {'steam:620980': '1.0.10'}, '1.0.10'));
expect('asked in an older version: ask again', shouldAsk('steam:620980', listed, {'steam:620980': '1.0.9'}, '1.0.10'));
expect('a fix from a newer version than this app: don\'t ask', !shouldAsk('ps4:CUSA06929', listed, {}, '1.0.10'));
expect('not listed: don\'t ask', !shouldAsk('steam:1', listed, {}, '1.0.10'));
expect('versions compare by number', atLeast('1.0.10', '1.0.9') && !atLeast('1.0.9', '1.0.10') && atLeast('1.0.10', '1.0.10'));

// The console's own files (no fs given): the engine's readFile refuses a file over 8 MiB and TGOVR's agent.log is never
// cut short, so past that no PS4 game was asked about again (ASTRO BOT 724's log was over it). The eboot's tail
// (engine/gv_bridge.cpp js_tail, 4 MiB at most) reads its end. Stand-ins for both; synthetic lines.
{
  const MiB = 1024 * 1024;
  const big = '10:00:00.000 vr2: frame 2 x 2576x2728\n'.repeat(Math.ceil(9 * MiB / 37))
    + '14:31:13.984 tgovr: PS VR game: ASTRO BOT Rescue Mission (CUSA12392, version 01.00), pid 743\n'
    + '14:31:13.986 tgovr: game pid 743 (CUSA12392), agent 836176 bytes, build 0aa438c1\n';
  const files = {'/data/tgovr/agent.log': {text: big, modified: 70}};
  const console_ = fs(files);
  Object.assign(globalThis.__cfFs, {
    readDir: console_.readDir,
    readFile(path) {
      if (files[path] && files[path].text.length > 8 * MiB) throw new Error(`fs.readFile ${path}: File is larger than ${8 * MiB} bytes`);
      return console_.readFile(path);
    },
  });
  const asked = [];
  globalThis.__ghostvr = {tail: (path, bytes) => { if (path.endsWith('/agent.log')) asked.push(bytes); return files[path] ? files[path].text.slice(-Math.min(bytes, 4 * MiB)) : null; }};
  const ps4 = playedSince({session: '', agent: '50'}, installed);
  expect('a PS4 game in a 9 MiB agent.log: asked about, from the log\'s last 256 KB', ps4.key === 'ps4:CUSA12392' && asked.join() === String(256 * 1024));
  globalThis.__ghostvr = undefined;
  expect('... and without the eboot\'s tail, nothing to ask (readFile refuses it)', playedSince({session: '', agent: '50'}, installed).key === null);
}

console.log(failed ? `confirm: ${failed} failed` : 'confirm: all passed');
process.exit(failed ? 1 : 0);
