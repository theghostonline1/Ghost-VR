// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The logs a problem report sends (app/ghost-vr/src/data/reports.js), over a console's files laid out in
// a temporary folder: the tile's newest run from the session-log ring, without the older run's lines
// that follow it in the same file, and TGOVR's log only when its last game is this one.
import {mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-reports-'));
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
writeFileSync(join(stubs, 'console.mjs'), 'export const installInfo = game => globalThis.__gvInstalled[game.k] || null;');
writeFileSync(join(stubs, 'works.mjs'), "export const consoleId = () => '0'.repeat(32);");
const url = name => pathToFileURL(join(stubs, name)).href;
const code = readFileSync(join(source, 'reports.js'), 'utf8')
  .replace("import {fixesVersion} from './fixes.js';", "const fixesVersion = () => 'abc123';")
  .replace("import {VERSION as APP_VERSION} from '../version.js';", "const APP_VERSION = '0.9.0';")
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./console.js'", `'${url('console.mjs')}'`)
  .replace("'./works.js'", `'${url('works.mjs')}'`);
writeFileSync(join(stubs, 'reports.mjs'), code);
const {collectLogs} = await import(url('reports.mjs'));

const line = (seq, t, text) => `REC seq=${seq} t=${t} ${text}`;
// session-3: The Lab's run at t=200 over the start of an older ELDEN RING run at t=100.
put('data/prospero-win/logs/session-3.log', [
  line(4, 200, 'PW_WINE64 tile start'), line(5, 200.1, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79002/entry.ini'),
  line(6, 201, 'gvr: stats lab'), line(7, 120, 'older run line'), line(8, 121, 'older run line 2'),
].join('\n'));
// session-5: another tile's run at t=300, then lines of a run from before the console last started.
put('data/prospero-win/logs/session-5.log', [
  line(5, 300, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79003/entry.ini'), line(6, 310, 'gvr: stats new'),
  line(7, 88000, 'run from the last boot'),
].join('\n'));
// session-4: an older run of the same tile.
put('data/prospero-win/logs/session-4.log', [
  line(5, 50, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79002/entry.ini'), line(6, 51, 'gvr: stats old'),
].join('\n'));
put('data/ghostvr/games/FAKE79002/entry.ini', '[game]\nprofile = fake79002\ndir = /data/pcvr/Lab\nexe = bin/win64/TheLab.exe\nmethod = uevr\nruntime = kit012\n');
put('data/pcvr/Lab/bin/win64/TheLab.exe', 'MZ');
put('data/pcvr/Lab/bin/win64/dinput8.dll', 'MZ');
put('data/pcvr/Lab/ghostvr.json', '{"key":"steam:450390"}');
put('data/prospero-win/prefixes/fake79002/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/TheLab/log.txt', 'uevr hooked');
put('data/prospero-win/prefixes/fake79002/drive_c/users/prospero/AppData/Local/Lab/Saved/Logs/Lab.log', 'unreal says hi');
put('data/ghostvr/runtime/kit012/pcvr/ps5xr.ini', 'eye_scale = 1.0');
put('data/ghostvr/runtime/kit012/.ghostvr-runtime', 'v0.9.0-beta');
put('data/tgovr/agent.log', 'x\ntgovr: firmware 13.60\ntgovr: resident, agent 1 bytes\nPS VR game: ASTRO BOT (CUSA12392, version 01.00)\nframes\nPS VR game: Moss (CUSA09760, version 01.00)\nmore\n');

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };

globalThis.__gvInstalled = {'steam:450390': {tile: 'FAKE79002'}, 'ps4:CUSA09760': {id: 'CUSA09760'}, 'ps4:CUSA12392': {id: 'CUSA12392'}};
const lab = collectLogs({k: 'steam:450390', t: 'openvr'});
expect('PC: newest run picked', lab.logs?.['session.log']?.includes('gvr: stats lab'));
expect('PC: the older run after it left out', lab.logs && !lab.logs['session.log'].includes('older run'));
expect('PC: the lines before its entry kept', lab.logs?.['session.log']?.includes('tile start'));
expect('PC: entry.ini sent', lab.logs?.['entry.ini']?.includes('profile = fake79002'));
expect('PC: the VR method\'s log (UEVR) and the game\'s own (Unreal)', lab.logs?.['uevr.log'] === 'uevr hooked' && lab.logs['unreal.log'] === 'unreal says hi');
expect('PC: files in its folder', lab.logs?.['files.txt']?.includes('bin/win64/dinput8.dll') && lab.logs['files.txt'].includes('TheLab.exe'));
expect('PC: ps5xr.ini, install record and context', lab.logs?.['ps5xr.ini'] === 'eye_scale = 1.0' && lab.logs['install.json']?.includes('450390')
  && /fixes abc123[\s\S]*firmware 13.60[\s\S]*runtime release v0.9.0-beta/.test(lab.logs['context.txt'] || ''));
expect('PC: every log name the server takes', Object.keys(lab.logs || {}).every(name => /^[\w.-]{1,40}$/.test(name)));
globalThis.__gvInstalled['steam:2'] = {tile: 'FAKE79003'};
const boot = collectLogs({k: 'steam:2', t: 'openvr'}).logs?.['session.log'] || '';
expect('PC: a run from the last boot left out', boot.includes('stats new') && !boot.includes('last boot'));
const moss = collectLogs({k: 'ps4:CUSA09760', t: 'psvr'}).logs;
expect('PS4: last game is this one, after TGOVR\'s firmware and build', moss?.['agent.log']?.startsWith('tgovr: firmware 13.60\ntgovr: resident')
  && moss['agent.log'].includes('PS VR game: Moss') && !moss['agent.log'].includes('ASTRO'));
expect('PS4: context', moss?.['context.txt']?.includes('firmware 13.60') && moss['context.txt'].includes('title CUSA09760'));
expect('PS4: another game was last, nothing sent', collectLogs({k: 'ps4:CUSA12392', t: 'psvr'}).missing);
expect('not installed, nothing sent', collectLogs({k: 'steam:1', t: 'openvr'}).missing);
put('data/ghostvr/app.log', 'job link steam:7: Existing extraction has no matching, valid completion receipt\n');
const stopped = collectLogs({k: 'steam:7', n: 'Racer', t: 'uevr'}, {source: 'link', error: 'Existing extraction'});
expect('stopped install: app log and the error', stopped.install && stopped.logs['app.log'].includes('job link steam:7:')
  && stopped.logs['context.txt'].includes('install link stopped: Existing extraction'));

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `reports: ${failed} failed` : 'reports: all passed');
process.exit(failed ? 1 : 0);
