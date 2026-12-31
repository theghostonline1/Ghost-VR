// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Per-game mod sets (app/ghost-vr/src/data/titlemods.js): every region of a game finds its set, the first
// "on" downloads the checked zip and puts its data folder at /data/tgovr/mods/<TITLEID>, off writes
// <TITLEID>.off (TGOVR's payload keeps the game's own files then) and on takes it away again; the desktop
// preview touches nothing.
import {cpSync, existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, renameSync, rmSync, unlinkSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {remove} from './realremove.mjs';

const app = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src');
const temp = mkdtempSync(join(tmpdir(), 'gv-titlemods-'));
const stubs = join(temp, 'stubs');
mkdirSync(stubs);
globalThis.__gvNotes = [];
globalThis.__gvDownloads = [];
globalThis.__gvFs = {
  writeFile: (path, text) => writeFileSync(path, text),
  readFile: path => readFileSync(path, 'utf8'),
  mkdir: path => mkdirSync(path, {recursive: true}),
  exists: path => existsSync(path),
  remove, removeTree: path => rmSync(path, {recursive: true, force: true}),
  rename: (a, b) => renameSync(a, b),
  chmod: () => {},
  readDir: path => readdirSync(path, {withFileTypes: true}).map(e => ({name: e.name, isDirectory: e.isDirectory()})),
};
// The download "fetches" a zip whose extract is a folder with data/ in it (as the release zip is).
globalThis.__gvDownloads = [];
globalThis.__gvDownloadsApi = {enqueue: job => { globalThis.__gvDownloads.push(job); writeFileSync(job.destination, 'zip'); return {done: Promise.resolve()}; }};
globalThis.__gvArchives = {extract: ({destination}) => {
  mkdirSync(join(destination, 'set/data/multi_platformer/gfx'), {recursive: true});
  writeFileSync(join(destination, 'set/data/multi_platformer/gfx/mup_controller.jxm'), 'model');
  return {done: Promise.resolve()};
}};
const files = {
  'core.mjs': "export const FileSystem = globalThis.__gvFs, Downloads = globalThis.__gvDownloadsApi, Archives = globalThis.__gvArchives, Platform = {OS: 'macos'};",
  'state.mjs': "export const DATA_DIR = '/data/ghostvr', note = text => globalThis.__gvNotes.push(text);",
  'fixes.js': 'export const liveFixes = () => ({});',
  'sets.json': JSON.stringify({s: {label: 'DualSense', titles: ['CUSA12392', 'CUSA12431'], url: 'https://x/s.zip', bytes: 3, sha256: 'ab'},
    nohash: {label: 'X', titles: ['CUSA00001'], url: 'u', bytes: 1, sha256: ''}}),
};
for (const [name, text] of Object.entries(files)) writeFileSync(join(stubs, name), text);
const url = name => pathToFileURL(join(stubs, name)).href;
const code = readFileSync(join(app, 'data/titlemods.js'), 'utf8')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("import SETS from './titlemods.json';", `import SETS from '${url('sets.json')}' with {type: 'json'};`);
writeFileSync(join(stubs, 'titlemods.mjs'), code);
const {MODS, modSetFor, modState, removeMods, setIn, setMods} = await import(url('titlemods.mjs'));
const real = JSON.parse(readFileSync(join(app, 'data/titlemods.json'), 'utf8'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };

expect('Astro Bot: all seven regions have the DualSense set', ['CUSA12392', 'CUSA12431', 'CUSA13610', 'CUSA14802', 'CUSA12307', 'CUSA11436', 'CUSA12308']
  .every(id => real['astrobot-dualsense'].titles.includes(id)));
const set = modSetFor('CUSA12431');
expect('another region finds the set under its own title', set && set.id === 'CUSA12431' && set.name === 's');
expect('a set without a checksum is never offered', modSetFor('CUSA00001') === null && modSetFor('CUSA99999') === null);

const root = join(temp, 'console');
mkdirSync(root);
expect('nothing yet', modState(set.id, root) === 'none');
expect('on: downloads the checked zip and installs the data folder', await setMods(set, true, root) === 'on'
  && globalThis.__gvDownloads.length === 1 && globalThis.__gvDownloads[0].sha256 === 'ab' && globalThis.__gvDownloads[0].expectedBytes === 3
  && existsSync(join(root, MODS, 'CUSA12431/data/multi_platformer/gfx/mup_controller.jxm'))
  && !existsSync(join(root, '/data/ghostvr/titlemods/s.zip')));
expect('off: writes <TITLEID>.off, keeps the files', await setMods(set, false, root) === 'off'
  && existsSync(join(root, MODS, 'CUSA12431.off')) && existsSync(join(root, MODS, 'CUSA12431/data')));
expect('on again: no second download, the .off goes', await setMods(set, true, root) === 'on'
  && globalThis.__gvDownloads.length === 1 && !existsSync(join(root, MODS, 'CUSA12431.off')));
expect('it says which set is in', setIn('CUSA12431', root).name === 's' && setIn('CUSA12392', root) === null);
// Another mod for the same game, and Remove.
writeFileSync(join(root, MODS, 'CUSA12431/data/first.txt'), 'the first set');
const other = {...set, name: 'other', sha256: 'cd'};
expect('another set takes its place, nothing of the first stays', await setMods(other, true, root) === 'on' && globalThis.__gvDownloads.length === 2
  && setIn('CUSA12431', root).name === 'other' && !existsSync(join(root, MODS, 'CUSA12431/data/first.txt'))
  && existsSync(join(root, MODS, 'CUSA12431/data/multi_platformer/gfx/mup_controller.jxm')));
await setMods(other, false, root);
removeMods('CUSA12431', root);
expect('Remove leaves nothing', modState('CUSA12431', root) === 'none' && readdirSync(join(root, MODS)).length === 0 && setIn('CUSA12431', root) === null);
expect('a copy from before records counts as the app’s own', (mkdirSync(join(root, MODS, 'CUSA12431/data'), {recursive: true}), setIn('CUSA12431', root).sha256 === 'ab'));
expect('the desktop preview touches nothing', await setMods(set, true) === 'none' && modState(set.id) === 'none');

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `${failed} failed` : 'all passed');
process.exit(failed ? 1 : 0);
