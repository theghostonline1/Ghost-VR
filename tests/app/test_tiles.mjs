// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Tile numbers and registration (app/ghost-vr/src/data/tiles.js) against ShadowMount lists like the
// ones testers' consoles had, and prospero-win's launcher index: reports 58 and 70 (11-04, 11-05).
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-tiles-'));
const files = new Map();
const dirs = new Map();
let games = [];
globalThis.__gv = {
  FileSystem: {
    exists: path => files.has(path) || dirs.has(path),
    readFile: path => { if (!files.has(path)) throw new Error('none'); return files.get(path); },
    writeFile: (path, text) => { files.set(path, text); },
    readDir: path => (dirs.get(path) || []).map(name => ({name, isDirectory: true})),
  },
  Http: {request: async () => ({json: () => ({status: 0, games})})},
  notes: [],
};
writeFileSync(join(temp, 'tiles.mjs'), readFileSync(join(source, 'tiles.js'), 'utf8')
  .replace("import {Archives, Downloads, FileSystem, Http, Platform} from '@ps5-react/core';",
    "const {FileSystem, Http} = globalThis.__gv, Archives = {}, Downloads = {}, Platform = {OS: 'ps5'};")
  .replace("import {coverOf, loadHero} from '../art.js';", 'const coverOf = () => null, loadHero = () => null;')
  .replace("import {typeOf} from '../theme.js';", 'const typeOf = () => null;')
  .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = text => globalThis.__gv.notes.push(text);")
  .replace("import {makeEntry, entryIni, paramJson, OLD_WINEDEBUG, WINEDEBUG} from './entry.js';",
    "const makeEntry = null, entryIni = null, paramJson = null, OLD_WINEDEBUG = ['err+all,+loaddll'], WINEDEBUG = 'err+all,+loaddll,+dialog,+msgbox';")
  .replace("import {tool} from './engine.js';", 'const tool = null;')
  .replace("import {UEVR_PROFILE, withTopSettings} from './uevr.js';", "const UEVR_PROFILE = 'uevr-profile', withTopSettings = x => x;")
  .replace("import RELEASE from './runtimes.json';", 'const RELEASE = {};')
  .replace('async function freeTitle()', 'export async function freeTitle()'));
const {registration, freeTitle, listTilesInIndex, refreshWinedebug} = await import(join(temp, 'tiles.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const row = (title, extra) => ({title_id: title, path: `/data/homebrew/${title}`, source_type: 'folder',
  managed: true, installed: true, mounted: true, source_available: true, ...extra});

// 70: the game's own tile, installed again by ShadowMount's folder scan (no manual mark)
games = [row('FAKE79002', {managed: false})];
expect('report 70: our own tile without the manual mark is ready, not a collision', await registration('FAKE79002') === 'ready');
games = [row('FAKE79002', {managed: false, installed: false})];
expect('the same, not installed yet: pending', await registration('FAKE79002') === 'pending');
games = [row('FAKE79002', {path: '/data/homebrew/SomeoneElse'})];
expect('another folder under that number is a collision', await registration('FAKE79002') === 'collision');
games = [row('FAKE79002', {managed: false, installed: false, mounted: false, source_available: false})];
expect('a removed tile\'s leftover row counts as gone', await registration('FAKE79002') === 'absent');

// a number ShadowMount still lists is not free, though no folder of it is left
dirs.set('/data/ghostvr/games', ['FAKE79000']);
games = [row('FAKE79000'), row('FAKE79001', {path: '/data/elsewhere/FAKE79001'})];
expect('a free number skips ShadowMount\'s rows', await freeTitle() === 'FAKE79002');

// 58: prospero-win's index named none of the tiles, so the shell opened its launcher
dirs.set('/data/ghostvr/games', ['FAKE79000', 'FAKE79001']);
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nid = FAKE79000\nprofile = fake79000\n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\nid = FAKE79001\nprofile = hla\n');
expect('no index: nothing written', listTilesInIndex().length === 0 && !files.has('/data/prospero-win/profiles/profiles.lst'));
files.set('/data/prospero-win/profiles/profiles.lst', '# my games\nnotepad.profile');
const added = listTilesInIndex();
const index = files.get('/data/prospero-win/profiles/profiles.lst');
expect('report 58: the tiles\' profiles are listed', added.join() === 'fake79000.profile,hla.profile' &&
  index === '# my games\nnotepad.profile\nfake79000.profile\nhla.profile\n');
expect('a second start adds nothing', listTilesInIndex().length === 0);

// reports 37, 42, 50: existing tiles get the dialog lines in their logs; a hand-set line stays
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nprofile = fake79000\nwinedebug = err+all,+loaddll\nargs = \n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\nprofile = hla\nwinedebug = err+all,+loaddll,+relay\n');
expect('old class winedebug refreshed, a hand-set one kept', refreshWinedebug().join() === 'FAKE79000' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini').includes('winedebug = err+all,+loaddll,+dialog,+msgbox\nargs') &&
  files.get('/data/ghostvr/games/FAKE79001/entry.ini').includes('+relay'));
expect('and only once', refreshWinedebug().length === 0);
console.log(failed ? `${failed} failed` : 'all passed');
process.exit(failed ? 1 : 0);
