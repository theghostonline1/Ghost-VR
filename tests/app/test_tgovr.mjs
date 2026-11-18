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
  'state.mjs': 'export const note = text => globalThis.__gvNotes.push(text), isSwapped = key => globalThis.__gvSwapped.has(key), prefs = globalThis.__gvPrefs, setPref = (k, v) => { globalThis.__gvPrefs[k] = v; };',
};
for (const [name, text] of Object.entries(files)) writeFileSync(join(stubs, name), text);
const url = name => pathToFileURL(join(stubs, name)).href;
const code = readFileSync(join(app, 'data/tgovr.js'), 'utf8')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'../catalog/index.js'", `'${url('catalog.mjs')}'`)
  .replace("'./console.js'", `'${url('console.mjs')}'`)
  .replace("'./entry.js'", `'${url('entry.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`);
writeFileSync(join(stubs, 'tgovr.mjs'), code);
const {PROFILES, flagsOf, tgovrProfiles, writeGameProfiles, writeTgovrProfiles, tgovrAutoload, setTgovrAutoload, applyAutoloadDefault, handsOn, setHands, TGOVR_HANDS, PLDMGR_AUTOLOAD, TGOVR_PAYLOAD} = await import(url('tgovr.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const byId = list => Object.fromEntries(list.map(({id, flags}) => [id, flags]));

const real = byId(tgovrProfiles());
expect('Squadrons: every region gets the memory flag', ['CUSA15080', 'CUSA15089', 'CUSA20093'].every(id => real[id] === '40'));
expect('Astro Bot: every region gets its flags', ['CUSA12431', 'CUSA12392', 'CUSA13610', 'CUSA14802', 'CUSA12307', 'CUSA11436', 'CUSA12308']
  .every(id => real[id] === '7'));
expect('Beat Saber: every region gets the Sense hand angle (report 338)', ['CUSA12878', 'CUSA14143', 'CUSA32319'].every(id => real[id] === '100000'));
expect('no other game gets flags', Object.keys(real).length === 13);
const odd = byId(tgovrProfiles([{k: 'ps4:A', t: 'psvr', i: {ps4: ['CUSA00001']}}, {k: 'ps4:B', t: 'psvr', i: {ps4: ['CUSA00002']}},
  {k: 'steam:1', t: 'openvr', i: {steam: 1}}], key => ({'ps4:A': {tgovr: '4; rm'}, 'ps4:B': {tgovr: 'FF'}, 'steam:1': {tgovr: '1'}})[key] || {}));
expect('a value that isn\'t hex is dropped, hex is lower case, PC games never', JSON.stringify(odd) === '{"CUSA00002":"ff"}');

const root = join(temp, 'console');
writeTgovrProfiles(root);
const us = join(root, PROFILES, 'CUSA15080');
expect('written under /data/tgovr/profiles', readFileSync(us, 'utf8') === '40\n' && globalThis.__gvNotes.length === 13);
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
console.log(failed ? `tgovr: ${failed} failed` : 'tgovr: all passed');
process.exit(failed ? 1 : 0);
