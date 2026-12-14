// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The live fixes check (app/ghost-vr/src/data/fixes.js): the bundled data passes whole, a bad entry is
// dropped on its own.
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-fixes-'));
writeFileSync(join(temp, 'fixes.mjs'), readFileSync(join(source, 'fixes.js'), 'utf8')
  .replace("import {FileSystem, Http} from '@ps5-react/core';", 'const FileSystem = {readFile() { throw new Error(); }}, Http = {};')
  .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/x', note = () => {};"));
const {checkFixes} = await import(join(temp, 'fixes.mjs'));
const json = name => JSON.parse(readFileSync(join(source, `${name}.json`), 'utf8'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };

const bundled = {version: 'abc123', gamedata: json('gamedata'), modrecipes: json('modrecipes'), uevrpacks: json('uevrpacks')};
const whole = checkFixes(bundled);
expect('the bundled data passes whole', whole.dropped === 0
  && ['gamedata', 'modrecipes', 'uevrpacks'].every(name => Object.keys(whole.fixes[name]).length === Object.keys(bundled[name]).length));
expect('the version is kept', whole.fixes.version === 'abc123');
// a live entry replaces the bundled one whole (liveFix): HL:A's steam_net must come through it
expect('HL:A keeps steam_net through the live fixes', whole.fixes.gamedata['steam:546560']?.steam_net === 'on');

const recipe = bundled.modrecipes['steam:1465360'];
const bad = checkFixes({version: 'v', gamedata: {
  'steam:1': {exe: 'game.exe'},
  'steam:2': {exe: 'game.exe', unknown: 1},
  'steam:3': {exe: '../../../system/x.exe'},
  'steam:4': {env: 'not a list'},
  'nokey': {exe: 'a.exe'},
}, modrecipes: {
  'steam:5': recipe,
  'steam:6': {...recipe, parts: [{repo: 'https://evil.example/x', asset: 'a'}]},
  'steam:7': {...recipe, page: 'http://plain.example'},
  'steam:8': {...recipe, parts: [{repo: 'a/b', asset: 'x', files: ['/abs/path']}]},
}, uevrpacks: [1, 2]});
expect('a good entry stays', Boolean(bad.fixes.gamedata['steam:1']) && Boolean(bad.fixes.modrecipes['steam:5']));
expect('unknown field, path out of the folder, wrong type and bad key dropped',
  Object.keys(bad.fixes.gamedata).join() === 'steam:1');
expect('a download not from a GitHub repo, a plain http page and an absolute file dropped',
  Object.keys(bad.fixes.modrecipes).join() === 'steam:5');
expect('a file of the wrong shape is empty, not an error', Object.keys(bad.fixes.uevrpacks).length === 0);
expect('dropped counted', bad.dropped === 7);
expect('no file at all: empty, no version', checkFixes(null).fixes.version === '' && checkFixes(null).dropped === 0);
console.log(failed ? `fixes: ${failed} failed` : 'fixes: all passed');
process.exit(failed ? 1 : 0);
