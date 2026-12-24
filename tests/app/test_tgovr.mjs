// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// TGOVR's per-title flags (app/ghost-vr/src/data/tgovr.js) from the real catalog and gamedata.json: every
// region of a PS4 game gets its game's flags (Squadrons' US copy had none, so it ran out of memory),
// files are written only when they differ, a bad value never reaches TGOVR, and Swap hands adds the Move
// swap to a game's flags and takes it off again.
import {existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, statSync, unlinkSync, utimesSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const app = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src');
const temp = mkdtempSync(join(tmpdir(), 'gv-tgovr-'));
const stubs = join(temp, 'stubs');
mkdirSync(stubs);
const catalog = JSON.parse(readFileSync(join(app, 'catalog/catalog.json'), 'utf8'));
const gamedata = JSON.parse(readFileSync(join(app, 'data/gamedata.json'), 'utf8'));
globalThis.__gvVersions = catalog.games.flatMap(game => [game, ...(game.v || [])]);
globalThis.__gvData = key => gamedata[key] || {};
globalThis.__gvNotes = [];
globalThis.__gvSwapped = new Set();
globalThis.__gvPrefs = {};
globalThis.__gvFs = {
  readFile: path => readFileSync(path, 'utf8'),
  writeFile: (path, text) => writeFileSync(path, text),
  mkdir: path => mkdirSync(path, {recursive: true}),
  exists: path => existsSync(path),
  remove: path => unlinkSync(path),
};
const files = {
  'core.mjs': 'export const FileSystem = globalThis.__gvFs;',
  'catalog.mjs': "export const VERSIONS = globalThis.__gvVersions, isPs4 = game => game.t === 'psvr';",
  'console.mjs': 'export const ON_CONSOLE = false;',
  'entry.mjs': 'export const gameData = key => globalThis.__gvData(key);',
  'state.mjs': 'export const note = text => globalThis.__gvNotes.push(text), isSwapped = key => globalThis.__gvSwapped.has(key), prefs = globalThis.__gvPrefs, setPref = (k, v) => { globalThis.__gvPrefs[k] = v; }, getState = () => ({prefs: globalThis.__gvPrefs}), toggleSwapped = key => { const s = globalThis.__gvSwapped; if (s.has(key)) s.delete(key); else s.add(key); return s.has(key); };',
};
for (const [name, text] of Object.entries(files)) writeFileSync(join(stubs, name), text);
const url = name => pathToFileURL(join(stubs, name)).href;
const code = readFileSync(join(app, 'data/tgovr.js'), 'utf8')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'../catalog/index.js'", `'${url('catalog.mjs')}'`)
  .replace("'./console.js'", `'${url('console.mjs')}'`)
  .replace("'./entry.js'", `'${url('entry.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("import TGOVR_BUILD from './tgovr_build.json';", "const TGOVR_BUILD = {agent: 'dfd53f3d'};");
writeFileSync(join(stubs, 'tgovr.mjs'), code);
const {settleSwapDefaults, SWAP_NOW_DEFAULT, runningBuild, tgovrStale, tgovrLine, staleLine, PROFILES, flagsOf, tgovrProfiles, writeGameProfiles, writeTgovrProfiles, tgovrAutoload, setTgovrAutoload, applyAutoloadDefault, handsOn, setHands, TGOVR_HANDS, PLDMGR_AUTOLOAD, TGOVR_PAYLOAD} = await import(url('tgovr.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const byId = list => Object.fromEntries(list.map(({id, flags}) => [id, flags]));

const real = byId(tgovrProfiles());
expect('Squadrons: every region gets the memory flag', ['CUSA15080', 'CUSA15089', 'CUSA20093'].every(id => real[id] === '40'));
expect('Astro Bot: every region gets its flags', ['CUSA12431', 'CUSA12392', 'CUSA13610', 'CUSA14802', 'CUSA12307', 'CUSA11436', 'CUSA12308']
  .every(id => real[id] === '7'));
expect('Beat Saber: every region gets the Sense hand angle (report 338)', ['CUSA12878', 'CUSA14143', 'CUSA32319'].every(id => real[id] === '100000'));
// 13 + DEEMO -Reborn-'s 6 regions + Arashi's 3 (Move 0 the left hand) + 9 with no hand tracking
expect('no other game gets flags', Object.keys(real).length === 31);
const odd = byId(tgovrProfiles([{k: 'ps4:A', t: 'psvr', i: {ps4: ['CUSA00001']}}, {k: 'ps4:B', t: 'psvr', i: {ps4: ['CUSA00002']}},
  {k: 'steam:1', t: 'openvr', i: {steam: 1}}], key => ({'ps4:A': {tgovr: '4; rm'}, 'ps4:B': {tgovr: 'FF'}, 'steam:1': {tgovr: '1'}})[key] || {}));
expect('a value that isn\'t hex is dropped, hex is lower case, PC games never', JSON.stringify(odd) === '{"CUSA00002":"ff"}');

const root = join(temp, 'console');
writeTgovrProfiles(root);
const us = join(root, PROFILES, 'CUSA15080');
expect('written under /data/tgovr/profiles', readFileSync(us, 'utf8') === '40\n' && globalThis.__gvNotes.length === 31);
utimesSync(us, 1000, 1000);
writeFileSync(join(root, PROFILES, 'CUSA12431'), '1\n');
globalThis.__gvNotes = [];
writeTgovrProfiles(root);
expect('the same value is left alone', statSync(us).mtimeMs === 1000000);
expect('a different value is put right', readFileSync(join(root, PROFILES, 'CUSA12431'), 'utf8') === '7\n'
  && globalThis.__gvNotes.join() === 'tgovr profile CUSA12431 7');
writeTgovrProfiles();
expect('the desktop preview writes nothing', globalThis.__gvNotes.length === 1);

const versions = globalThis.__gvVersions;
const gorn = versions.find(game => game.k === 'ps4:CUSA18144');
const astro = versions.find(game => game.k === 'ps4:CUSA12431');
globalThis.__gvSwapped = new Set([gorn.k, astro.k]);
expect('Swap hands: a game without flags gets the Move swap, one with flags gets it added', flagsOf(gorn) === '8' && flagsOf(astro) === 'f');
writeGameProfiles(gorn, root);
const gornFiles = gorn.i.ps4.map(id => join(root, PROFILES, id));
expect('every region of the game gets it', gornFiles.length > 0 && gornFiles.every(path => readFileSync(path, 'utf8') === '8\n'));
globalThis.__gvSwapped = new Set();
globalThis.__gvPrefs = {};
writeGameProfiles(gorn, root);
writeGameProfiles(astro, root);
expect('swapped back: a game without flags has no files, one with flags has its own again',
  gornFiles.every(path => !existsSync(path)) && readFileSync(join(root, PROFILES, 'CUSA12431'), 'utf8') === '7\n');

// Flags the payload learned (0x8000 Unity's own size, 0x400000 RE7's memory layout) stay through the app's writes
writeFileSync(join(root, PROFILES, 'CUSA12431'), '8007\n');
globalThis.__gvNotes = [];
writeTgovrProfiles(root);
expect('app start: a learned flag stays beside the catalog\'s', readFileSync(join(root, PROFILES, 'CUSA12431'), 'utf8') === '8007\n'
  && !globalThis.__gvNotes.length);
globalThis.__gvSwapped = new Set([gorn.k]);
writeFileSync(gornFiles[0], '400000\n');
writeGameProfiles(gorn, root);
const gornSwapped = readFileSync(gornFiles[0], 'utf8');
globalThis.__gvSwapped = new Set();
writeGameProfiles(gorn, root);
expect('Swap hands on and off: the learned memory flag stays, the file isn\'t removed',
  gornSwapped === '400008\n' && readFileSync(gornFiles[0], 'utf8') === '400000\n' && gornFiles.slice(1).every(path => !existsSync(path)));

// Start TGOVR with the console: Payload Manager's autoload list gets it last, after a wait, and loses it again.
{
  const root = join(temp, 'pm');
  expect('no Payload Manager: not offered', !tgovrAutoload(root).possible && !setTgovrAutoload(true, root));
  mkdirSync(join(root, '/data/pldmgr/payloads/local/tgovr'), {recursive: true});
  writeFileSync(join(root, PLDMGR_AUTOLOAD), 'repo/ftpsrv@e8cce5d1\nlocal/elfldr\n!5000\nlocal/nuvio\n');
  expect('no TGOVR payload there: not offered', !tgovrAutoload(root).possible);
  writeFileSync(join(root, TGOVR_PAYLOAD), 'elf');
  expect('offered, off', tgovrAutoload(root).possible && !tgovrAutoload(root).on);
  setTgovrAutoload(true, root);
  expect('on: last, after a wait, the rest kept', readFileSync(join(root, PLDMGR_AUTOLOAD), 'utf8') ===
    'repo/ftpsrv@e8cce5d1\nlocal/elfldr\n!5000\nlocal/nuvio\n!3000\nlocal/tgovr\n' && tgovrAutoload(root).on);
  setTgovrAutoload(true, root);
  expect('on again: still once, one wait', readFileSync(join(root, PLDMGR_AUTOLOAD), 'utf8').split('local/tgovr').length === 2 &&
    readFileSync(join(root, PLDMGR_AUTOLOAD), 'utf8').split('!3000').length === 2);
  setTgovrAutoload(false, root);
  expect('off: back as it was', readFileSync(join(root, PLDMGR_AUTOLOAD), 'utf8') === 'repo/ftpsrv@e8cce5d1\nlocal/elfldr\n!5000\nlocal/nuvio\n');
  // on by default (user 11-08): once, unless the player chose
  expect('a choice made: left alone', !applyAutoloadDefault(root, false) && !tgovrAutoload(root).on);
  expect('no choice yet: switched on, remembered', applyAutoloadDefault(root, undefined) && tgovrAutoload(root).on && globalThis.__gvPrefs.tgovrAutoload === true);
  // hand tracking: off by default, a file TGOVR reads
  mkdirSync(join(root, '/data/tgovr'), {recursive: true});
  expect('hand tracking off by default', !handsOn(root));
  expect('on: the file', setHands(true, root) && existsSync(join(root, TGOVR_HANDS)));
  expect('off: gone', !setHands(false, root) && !existsSync(join(root, TGOVR_HANDS)));
}

rmSync(temp, {recursive: true, force: true});
// The TGOVR running against this app's (L.A. Noire 391, RE7 375, Blood & Truth 407 ran pre-0.9.19 TGOVRs on app 1.0.9)
{
  const old = 'x\n12:00:00.000 tgovr: resident, agent 497352 bytes\n';
  const mine = old + '13:00:00.000 tgovr: resident, agent 508832 bytes, build dfd53f3d\n';
  const other = mine + '14:00:00.000 tgovr: resident, agent 508832 bytes, build 0badc0de\n';
  expect('no run logged: nothing to say', runningBuild('') === null && !tgovrStale('').stale && tgovrLine('') === 'tgovr: no run logged');
  expect('a TGOVR from before 1.0.10 (no build) is another one', runningBuild(old) === '' && tgovrStale(old).stale
    && tgovrLine(old).includes('build not logged (older than this app') && tgovrLine(old).includes('restart the console'));
  expect('this app\'s TGOVR, last started: fine', runningBuild(mine) === 'dfd53f3d' && !tgovrStale(mine).stale
    && !tgovrLine(mine).includes('restart'));
  expect('the newest start counts: another build after it is stale', tgovrStale(other).running === '0badc0de' && tgovrStale(other).stale);
  // Everybody's Golf VR 675: app 1.4.4 with 1.4.1's TGOVR still running, and only one toast had said so
  const pm = mkdtempSync(join(tmpdir(), 'gv-stale-'));
  expect('a game\'s page says nothing when this app\'s TGOVR runs, or none ran', staleLine(mine, pm) === null && staleLine('', pm) === null);
  expect('an older one, loaded by hand: load the new file', /load this version.s tgovr\.elf/.test(staleLine(other, pm)));
  mkdirSync(join(pm, '/data/pldmgr/payloads/tgovr'), {recursive: true});
  writeFileSync(join(pm, '/data/pldmgr/payloads/tgovr/tgovr.elf'), 'x');
  expect('an older one, with the new file in Payload Manager: restart', /^Restart the console first/.test(staleLine(other, pm)));
  rmSync(pm, {recursive: true, force: true});
}
// ASTRO BOT 724 (app 1.4.10, "performance not showing"): 1.0.21's TGOVR ran, which has no performance view, and the
// report said "tgovr: no run logged" with "resident, agent 570168 bytes, build be75c19a" in its own agent.log. The
// engine's readFile refuses a file over 8 MiB, and TGOVR's log is never cut short; the eboot's tail reads its end, 4 MiB
// at most. Stand-ins for both, as engine/gv_bridge.cpp js_tail and ps5-react's fs.readFile behave; synthetic lines.
{
  const MiB = 1024 * 1024, real = globalThis.__gvFs.readFile, dir = mkdtempSync(join(tmpdir(), 'gv-agentlog-'));
  const file = join(dir, 'agent.log'), reads = [];
  globalThis.__gvFs.readFile = path => {
    const at = path === '/data/tgovr/agent.log' ? file : path;
    if (existsSync(at) && statSync(at).size > 8 * MiB) throw new Error(`fs.readFile ${path}: File is larger than ${8 * MiB} bytes`);
    return real(at);
  };
  const bridge = {tail: (path, bytes) => {
    reads.push(bytes);
    if (path !== '/data/tgovr/agent.log' || !existsSync(file)) return null;
    const all = readFileSync(file), n = Math.min(all.length, Math.max(0, Math.min(bytes, 4 * MiB)));
    return all.subarray(all.length - n).toString('utf8').replace(/\0/g, ' ');
  }};
  const filler = (bytes, what) => {
    const line = `10:00:00.000 vr2: frame ${what} 2 x 2576x2728, layer 0 kind 0 uv L 0.4186 0.3959 0.5055 0.5000 ’\n`;
    return line.repeat(Math.ceil(bytes / Buffer.byteLength(line)));
  };
  const start = build => `12:51:13.992 tgovr: firmware 13.60\n12:51:13.996 tgovr: resident, agent 570168 bytes${build ? `, build ${build}` : ''}\n`;
  const game = build => '14:31:13.984 tgovr: PS VR game: ASTRO BOT Rescue Mission (CUSA12392, version 01.00), pid 743\n'
    + `14:31:13.986 tgovr: game pid 743 (CUSA12392)${build ? `, agent 836176 bytes, build ${build}` : ''}\n`
    + filler(64 * 1024, 'run');
  const write = text => writeFileSync(file, text);
  const run = () => { reads.length = 0; return tgovrStale(); };

  // 724: older runs, 1.0.21's start 3 MiB back, another game, then ASTRO BOT: 9.1 MiB in all
  write(filler(6 * MiB, 'old') + start('be75c19a') + filler(3 * MiB, 'other') + game(''));
  globalThis.__ghostvr = undefined;
  expect('724 without the eboot\'s tail: readFile refuses the log, nothing to tell', tgovrStale().running === null);
  globalThis.__ghostvr = bridge;
  const r724 = run();
  expect('724: 1.0.21\'s TGOVR found 3 MiB back, another than the app\'s', r724.running === 'be75c19a' && r724.stale);
  expect('724: the log\'s end only, 1 MiB then 4, never the whole', reads.join() === `${MiB},${4 * MiB}`);
  expect('724: the report says which and to restart', tgovrLine() === 'tgovr: build be75c19a, this app\'s dfd53f3d (another TGOVR: restart the console)');
  const pm = mkdtempSync(join(tmpdir(), 'gv-stale-'));
  expect('724: its page says so', /load this version.s tgovr\.elf/.test(staleLine(null, pm) || ''));
  rmSync(pm, {recursive: true, force: true});

  // this app's TGOVR names its build at each game: its start 8 MiB back needn't be in reach
  write(start('dfd53f3d') + filler(8 * MiB, 'long') + game('dfd53f3d'));
  const mine = run();
  expect('this app\'s TGOVR, its start out of reach: the game\'s line says it, from the last MiB', mine.running === 'dfd53f3d' && !mine.stale && reads.join() === `${MiB}`);
  expect('... and its page says nothing', staleLine(null, '/nonexistent') === null);
  // an older one's game start names none and its start is out of reach: older than this app's
  write(start('0aa438c1') + filler(8 * MiB, 'long') + game(''));
  const bare = run();
  expect('an older TGOVR, its start out of reach: stale, build not logged', bare.running === '' && bare.stale
    && tgovrLine().includes('build not logged (older than this app') && tgovrLine().includes('restart the console'));
  // a re-send of this app's TGOVR after an older one's game: the newest start counts
  write(start('be75c19a') + game('') + start('dfd53f3d'));
  expect('this app\'s TGOVR sent after an older one\'s game: fine', !run().stale && run().running === 'dfd53f3d');
  // an older game line, then a game under this one: the newest game's line counts
  write(start('be75c19a') + game('') + game('dfd53f3d'));
  expect('the newest game\'s line counts', run().running === 'dfd53f3d');
  // no log at all: nothing to say
  rmSync(file);
  expect('no agent.log: no run logged', run().running === null && tgovrLine() === 'tgovr: no run logged');
  globalThis.__gvFs.readFile = real;
  globalThis.__ghostvr = undefined;
  rmSync(dir, {recursive: true, force: true});
}
// DEEMO -Reborn- 398 and Arashi 167 take Move 0 as the left hand: their data says so for every region
expect('DEEMO and Arashi: Move 0 is the left hand in their data', real['CUSA13140'] === '8' && real['CUSA28024'] === '8');
expect('hand tracking never starts where its start took the console down (DOOM 3 VR 409, Spice and Wolf, KTANE, Richie\'s Plank)',
  ['CUSA23402', 'CUSA23403', 'CUSA16705', 'CUSA16667', 'CUSA16637', 'CUSA06477', 'CUSA06561', 'CUSA14576', 'CUSA13902'].every(id => real[id] === '200000'));
{
  globalThis.__gvSwapped.add('ps4:CUSA13242');   // a player who had fixed DEEMO with Swap hands
  globalThis.__gvPrefs.swapDefaultsSettled = undefined;
  const undone = settleSwapDefaults();
  expect('a Swap hands press made before the default changed goes, once', undone.join() === 'ps4:CUSA13242'
    && !globalThis.__gvSwapped.has('ps4:CUSA13242'));
  globalThis.__gvSwapped.add('ps4:CUSA13242');   // pressed again now: kept
  expect('a press after that stays', settleSwapDefaults().length === 0 && globalThis.__gvSwapped.has('ps4:CUSA13242'));
  globalThis.__gvSwapped.delete('ps4:CUSA13242');
}
console.log(failed ? `tgovr: ${failed} failed` : 'tgovr: all passed');
process.exit(failed ? 1 : 0);
