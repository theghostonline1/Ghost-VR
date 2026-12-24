// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A PC report's runs.txt (app/ghost-vr/src/data/reports.js earlierRuns): the tile's runs before the one session.log
// sends, a few lines each. Ace Combat 7 720 ("bad performance when activate FG2x") was sent after a run with frame
// generation off ("[ps5xr] settings: sharpen 0.25 headrumble 1 triggers 2 force 1"); the run with it on was in an older
// slot of the session-log ring and went nowhere.
import {mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-report-runs-'));
const root = join(temp, 'console');
const put = (path, text) => { mkdirSync(dirname(join(root, path)), {recursive: true}); writeFileSync(join(root, path), text); };

globalThis.__gvFs = {
  readFile: path => readFileSync(path.startsWith(root) ? path : join(root, path), 'utf8'),
  readDir: path => readdirSync(join(root, path)).map(name => {
    const info = statSync(join(root, path, name));
    return {name, isDirectory: info.isDirectory(), size: info.size, modified: info.mtimeMs};
  }),
};
globalThis.__gvInstalled = {};
const stubs = join(temp, 'stubs');
mkdirSync(stubs);
writeFileSync(join(stubs, 'core.mjs'), 'export const FileSystem = globalThis.__gvFs, Http = {}, DeviceInfo = {get: () => ({firmware: "13.60", model: "CFI-1216A"})};');
writeFileSync(join(stubs, 'console.mjs'), 'export const ON_CONSOLE = false, installInfo = game => globalThis.__gvInstalled[game.k] || null;');
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = async () => ({});');
writeFileSync(join(stubs, 'state.mjs'), "export const note = () => {}, rotateAppLog = () => {}; export const DATA_DIR = '/data/ghostvr';");
writeFileSync(join(stubs, 'works.mjs'), "export const consoleId = () => '0'.repeat(32);");
writeFileSync(join(stubs, 'unityvr.mjs'), readFileSync(join(source, 'unityvr.js'), 'utf8'));
const url = name => pathToFileURL(join(stubs, name)).href;
const code = readFileSync(join(source, 'reports.js'), 'utf8')
  .replace("import {fixesVersion} from './fixes.js';", "const fixesVersion = () => 'abc123';")
  .replace("import {VERSION as APP_VERSION} from '../version.js';", "const APP_VERSION = '0.9.0';")
  .replace("import {tgovrLine} from './tgovr.js';", "const tgovrLine = () => 'tgovr';")
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./console.js'", `'${url('console.mjs')}'`)
  .replace("'./works.js'", `'${url('works.mjs')}'`)
  .replace("'./engine.js'", `'${url('engine.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./unityvr.js'", `'${url('unityvr.mjs')}'`);
writeFileSync(join(stubs, 'reports.mjs'), code);
const {collectLogs, LOG_ABOUT} = await import(url('reports.mjs'));

let failed = 0, passed = 0;
const expect = (what, ok, got = '') => { if (ok) passed++; else { failed++; console.log(`FAIL ${what}${got ? `: ${got}` : ''}`); } };

const TILE = 'FAKE79032', DIR = '/data/pcvr/Ace Combat 7 Skies Unknown';
put(`data/ghostvr/games/${TILE}/entry.ini`, `[game]\nprofile = fake79032\ndir = ${DIR}\nexe = Ace7Game.exe\nmethod = uevr\n`);
const rec = (seq, t, text) => `REC seq=${seq} t=${t} ${text}`;
const run = (pid, time, t0, ...said) => [`PW_REPORT/1 build=2692c7d-vr profile=fake79032 cycle=0 pid=${pid} time=${time}`,
  rec(1, t0, `PW_WINE64 tile entry: /data/ghostvr/games/${TILE}/entry.ini profile=fake79032 dir=${DIR} exe=Ace7Game.exe launcher=`),
  ...said.map((text, i) => rec(i + 2, t0 + 1 + i, text)), ''].join('\n');
const noise = n => Array.from({length: n}, (_, i) => `WINESERVER [ps5xr] pace: frame ${i}: Hmd2 predicts -620 us from its locked refresh`);

// slot 2, the newest: the run the report is sent after, frame generation off (720's own settings line)
put('data/prospero-win/logs/session-2.log', run(181, 1798001604, 1005,
  'WINESERVER [ps5xr] settings: sharpen 0.25 headrumble 1 triggers 2 force 1',
  'WINESERVER [ps5xr] pace: each frame on 2 refreshes, 59.9 fps', 'PW_WINE64 tile exit reason=wine-exit'));
// slot 1: the run before, Frame generation 2x on and slow
put('data/prospero-win/logs/session-1.log', run(168, 1798001400, 700,
  'WINESERVER [ps5xr] settings: frames 2 sharpen 0.25 headrumble 1 triggers 2 force 1',
  'WINESERVER [ps5xr] made pictures on, turbo off: the headset\'s refreshes run on their own, 5 output buffers, up to 2 refreshes a frame of the game\'s',
  ...noise(30),
  'WINESERVER [ps5xr] performance: 22 fps, 1% low 14, 44 shown of 120 Hz; GPU game 41.0 ms, ours 6.2; game CPU 12.0 ms',
  'WINESERVER [ps5xr] made pictures: a second 22.0 of the game\'s, 22.0 made, 0.0 shown again; 0 cuts, 3 late, 5.1 ms GPU',
  'WINESERVER [wineopenxr] fault 1 (thread 0024): read 0x100fc1d902 at G_Rebels-Win64-Shipping.exe+0x13ba20b, before the game\'s handlers; Wine: reserved, not committed',
  'WINESERVER [wineopenxr] fault 1: the console maps nothing there (the next mapping, \'anon\' prot 0x33 type 12, starts 9.7 KB above, at 0x100fc20000)',
  'WINESERVER [wineopenxr] fault 1: code 0f b6 44 08 02; rax=100fc1d900',
  'WINE secret line the summary leaves out', 'PW_WINE64 tile exit reason=wine-exit'));
// slot 0: another game's run in between
put('data/prospero-win/logs/session-0.log', [`PW_REPORT/1 build=2692c7d-vr profile=fake79004 cycle=0 pid=160 time=1798001300`,
  rec(1, 600, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79004/entry.ini profile=fake79004 dir=/data/pcvr/Other exe=other.exe launcher='),
  rec(2, 601, 'WINESERVER [ps5xr] settings: frames 4'), ''].join('\n'));
// slot 7: the oldest one of this tile, long: its many lines are cut in the middle
put('data/prospero-win/logs/session-7.log', run(158, 1798001000, 400,
  ...Array.from({length: 60}, (_, i) => `WINESERVER [ps5xr] performance: ${30 + i} fps, 1% low 20, 60 shown of 120 Hz; GPU game 16.0 ms, ours 2.0; game CPU 9.0 ms`)));
put('data/prospero-win/logs/next.txt', '3\n');
globalThis.__gvInstalled['steam:502500'] = {tile: TILE};

const logs = collectLogs({k: 'steam:502500', t: 'uevr'}).logs || {};
const runs = logs['runs.txt'] || '';
expect('session.log is the newest run', (logs['session.log'] || '').includes('sharpen 0.25 headrumble 1 triggers 2 force 1') &&
  !(logs['session.log'] || '').includes('frames 2'));
expect('runs.txt is sent', runs.length > 0, Object.keys(logs).join(' '));
expect('the newest run is not in it again', !runs.includes('pid 181'), runs.slice(0, 200));
const at168 = runs.indexOf('== run pid 168 started 2026-12-23T'), at158 = runs.indexOf('== run pid 158 started ');
expect('the run before, newest first', at168 === 0 && at158 > at168, `${at168} ${at158}`);
expect('its settings: frame generation 2x', runs.includes('[ps5xr] settings: frames 2 sharpen 0.25'));
expect('made pictures and the frame rate', runs.includes('[ps5xr] made pictures on, turbo off') &&
  runs.includes('[ps5xr] performance: 22 fps, 1% low 14') && runs.includes('[ps5xr] made pictures: a second 22.0'));
expect('a fault the game caught: what, where and the console\'s view, not its code line (G-Rebels 712)',
  runs.includes('[wineopenxr] fault 1 (thread 0024): read 0x100fc1d902 at G_Rebels-Win64-Shipping.exe+0x13ba20b') &&
  runs.includes('[wineopenxr] fault 1: the console maps nothing there') && !runs.includes('rax=100fc1d900'));
expect('the line prefix goes, the time stays', runs.includes('t=') && !runs.includes('REC seq='));
expect('only what a run says of itself', !runs.includes('secret line') && !runs.includes('Hmd2 predicts'));
expect('another game\'s run left out', !runs.includes('settings: frames 4') && !runs.includes('pid 160'));
const old = runs.slice(at158).split('\n');
expect('a long run cut in the middle', old.includes('(20 lines left out)') && old.some(l => l.includes('performance: 30 fps')) &&
  old.some(l => l.includes('performance: 89 fps')) && !old.some(l => l.includes('performance: 45 fps')), old.length);
expect('the send screen says what it is', /runs before this one/.test(LOG_ABOUT['runs.txt'] || ''));

// a tile with one run only: no runs.txt
put('data/prospero-win/logs/session-1.log', ''), put('data/prospero-win/logs/session-7.log', '');
expect('one run: nothing more', !(collectLogs({k: 'steam:502500', t: 'uevr'}).logs || {})['runs.txt']);

rmSync(temp, {recursive: true, force: true});
console.log(`test_report_runs: ${passed} ok, ${failed} failed`);
process.exit(failed ? 1 : 0);
