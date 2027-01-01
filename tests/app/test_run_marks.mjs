// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A run's mark (app/ghost-vr/src/data/reports.js lastRunFacts), with the reader and what waits for it as they are in the
// app: Medal of Honor: Above and Beyond 813 used the console's memory up three times and never got Unreal's smaller
// texture pool (data/graphics.js), because the mark was the clock of the run's first line and that line, the log's
// header, has none. The log lines are that report's.
import {existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, unlinkSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-run-marks-')), root = join(temp, 'console'), stubs = join(temp, 'stubs');
const real = path => (path.startsWith(temp) ? path : join(root, path));
const text = path => readFileSync(real(path), 'utf8');
const put = (path, body) => { mkdirSync(dirname(real(path)), {recursive: true}); writeFileSync(real(path), body); };
let failed = 0;
const expect = (what, ok, got = '') => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}${ok || got === '' ? '' : `: ${got}`}`); if (!ok) failed += 1; };

const GAMES = '/data/ghostvr/games', T = 'FAKE79085', LOGS = '/data/prospero-win/logs', notes = [];
globalThis.__gv = {
  FileSystem: {exists: path => existsSync(real(path)), readFile: text, writeFile: put, remove: path => unlinkSync(real(path)),
    mkdir: path => mkdirSync(real(path), {recursive: true}), readDir: () => []},
  GAMES, note: line => notes.push(line), ASTRO_ID: 'CUSA12392', DATA_DIR: '/data/ghostvr', windowsDir: () => '/prefix/local', writeUevrScripts() {},
};
mkdirSync(stubs, {recursive: true});
const stub = (name, body) => writeFileSync(join(stubs, `${name}.mjs`), body);
const url = name => pathToFileURL(join(stubs, `${name}.mjs`)).href;
stub('core', 'export const FileSystem = globalThis.__gv.FileSystem, Http = {}, DeviceInfo = {get: () => ({})};');
stub('console', 'export const ON_CONSOLE = true, installInfo = () => null;');
stub('engine', 'export const tool = async () => ({});');
stub('state', "export const note = globalThis.__gv.note, rotateAppLog = () => {}, DATA_DIR = '/data/ghostvr';");
stub('works', "export const consoleId = () => '0'.repeat(32);");
stub('fixes', "export const fixesVersion = () => 'abc123';");
stub('tgovr', "export const tgovrLine = () => 'tgovr';");
stub('version', "export const VERSION = '1.5.6';");
stub('tiles', 'export const {GAMES, windowsDir, writeUevrScripts} = globalThis.__gv;');
stub('titlesettings', 'export const {ASTRO_ID} = globalThis.__gv;');
const load = (name, drop = body => body) => stub(name, drop(readFileSync(join(source, `${name}.js`), 'utf8'))
  .replace(/from '@ps5-react\/core'/g, `from '${url('core')}'`).replace(/from '\.\.?\/(\w+)\.js'/g, (_, other) => `from '${url(other)}'`));
load('unityvr');
load('uevr', body => body.replace(/^import .*$/gm, '').replace(/export function uevrPack[\s\S]*?\n}\n/, '').replace(/^export const uevrPicked.*$/m, ''));
for (const name of ['vrset', 'reports', 'graphics']) load(name);
const {lastRunFacts, explainRun} = await import(url('reports')), {syncGraphics, systemSetting} = await import(url('graphics'));

const DIR = '/data/pcvr/Medal of Honor Above and Beyond VR', EXE = 'Mohab/Binaries/Win64/Mohab-Win64-Shipping.exe', INI = '/prefix/local/Mohab/Saved/Config/WindowsNoEditor/Engine.ini';
const head = (pid, time) => `PW_REPORT/1 build=2692c7d-vr profile=fake79085 cycle=0 pid=${pid} time=${time}`;
const entry = `REC seq=9 t=8468.2 PW_WINE64 tile entry: ${GAMES}/${T}/entry.ini profile=fake79085 dir=${DIR} exe=${EXE} launcher=`;
const box = 'REC seq=3409 t=8496.640255325 WINE 0224:trace:msgbox:MSGBOX_OnInit L"Cannot create DX texture swap chain: err -2"';
const out = 'REC seq=3452 t=8498.102360777 WINESERVER [ps5xr] render: "OpenComposite_Mohab-Win64-Shipping" ran the console\'s direct memory out at 2608x2660 (largest free block 60 MB; graphics heap 9194 of 8192 MB; frame 1): the next launch tries smaller';
const end = 'REC seq=3983 t=8538.11 PW_WINE64 tile exit reason=wine-exit';
const run = (pid, time, ...lines) => [head(pid, time), entry, ...lines, end, ''].join('\n');
put(`${GAMES}/${T}/entry.ini`, `[game]\nid = ${T}\nprofile = fake79085\ndir = ${DIR}\nexe = ${EXE}\nmethod = openvr\n`);
put(`${GAMES}/${T}/game.json`, JSON.stringify({dir: DIR, exe: EXE, method: 'openvr'}));
mkdirSync(real(`${DIR}/Mohab/Content/Paks`), {recursive: true});
put(INI, '');

put(`${LOGS}/next.txt`, '1');
put(`${LOGS}/session-0.log`, run(183, 1798636849, box, out));
const first = lastRunFacts(T);
expect('a run has a mark, from its header', first?.mark === '1798636849-183', JSON.stringify(first?.mark));
expect('why it ended says the memory', explainRun(first?.text)?.text === 'It used up the console’s memory: lower its texture or quality settings', explainRun(first?.text)?.text);
expect('the memory it used up: Unreal’s smaller pool at the next start', syncGraphics(T) && systemSetting(text(INI), 'r.Streaming.PoolSize') === '800', notes.join(' | '));
expect('once for a run', !syncGraphics(T) && systemSetting(text(INI), 'r.Streaming.PoolSize') === '800');

put(`${LOGS}/next.txt`, '2');
put(`${LOGS}/session-1.log`, run(198, 1798637070, box, out));
expect('the next run is another', lastRunFacts(T).mark === '1798637070-198');
expect('and a step further', syncGraphics(T) && systemSetting(text(INI), 'r.Streaming.PoolSize') === '500');

// over 1 MB: the newest chunk has the same header, and the run keeps its mark
put(`${LOGS}/next.txt`, '3');
put(`${LOGS}/session-2.log`, run(212, 1798637170, box));
const before = lastRunFacts(T).mark;
put(`${LOGS}/session-2.previous.log`, [head(212, 1798637170), entry, box, ''].join('\n'));
put(`${LOGS}/session-2.log`, [head(212, 1798637170), out, end, ''].join('\n'));
expect('a run’s later chunk keeps its mark', before === '1798637170-212' && lastRunFacts(T).mark === before, lastRunFacts(T)?.mark);

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `run marks: ${failed} failed` : 'run marks: all passed');
process.exit(failed ? 1 : 0);
