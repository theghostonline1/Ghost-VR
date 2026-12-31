// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A 7z PS5 React refuses for memory goes to gv-tool (install.js extract, engine/gv_unpack7z.c). Report 769: the
// upscaler's OptiScaler download stopped at "Archives.extract /data/ghostvr/upscale/.part: This archive needs more
// memory to extract than the console app can use." five times. Here the engine refuses a 7z the same way and the real
// gv-tool, built for the Mac, unpacks it: through unzip (the upscaler, the makers' releases, Nexus Mods) and through
// a pasted link's unpack. Any other refusal, and the same refusal of a file that isn't a 7z, stay as they were.
// (tests/app/test_tool_unpack7z.sh shows PS5 React's own preflight refusing such an archive, and the tool's bytes.)
import {execFileSync, spawnSync} from 'node:child_process';
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {remove} from './realremove.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const repo = join(here, '../..');
const source = join(repo, 'app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-unpack-'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const text = path => readFileSync(path, 'utf8');
const task = work => ({done: Promise.resolve().then(work), cancel() {}, subscribe: () => () => {}});

const gvTool = join(temp, 'gv-tool');
execFileSync('bash', [join(repo, 'engine/build_tool.sh'), 'mac'], {env: {...process.env, GV_TOOL_OUT: gvTool}, stdio: 'ignore'});
const content = join(temp, 'content');
mkdirSync(join(content, 'Licenses'), {recursive: true});
writeFileSync(join(content, 'OptiScaler.dll'), Buffer.alloc(300000, 'MZ opti '));
writeFileSync(join(content, 'Licenses', 'LICENSE.txt'), 'license');
execFileSync('7z', ['a', '-t7z', join(temp, 'Optiscaler.7z'), '.', '-m0=LZMA2:d=20'], {cwd: content, stdio: 'ignore'});
writeFileSync(join(temp, 'other.zip'), 'PK\x03\x04 not really');

const REFUSED = 'This archive needs more memory to extract than the console app can use.';
const calls = [];
globalThis.__gvData = join(temp, 'data');
globalThis.__gvNotes = [];
globalThis.__gvFs = {
  readDir: path => readdirSync(path).map(name => ({name, isDirectory: statSync(join(path, name)).isDirectory(), size: statSync(join(path, name)).size})),
  exists: existsSync, rename: renameSync, chmod: chmodSync, mkdir: (path, options) => mkdirSync(path, options),
  remove, removeTree: path => rmSync(path, {recursive: true, force: true}),
  readFile: text, writeFile: (path, body) => writeFileSync(path, body),
};
const magic = file => readFileSync(file).subarray(0, 6).toString('latin1');
// PS5 React as the console ran it: a 7z with big decoder windows is refused before anything is written
globalThis.__gvArchives = {
  inspect: ([file]) => ({kind: magic(file) === '7z\xBC\xAF\x27\x1C' ? '7z' : magic(file).startsWith('PK') ? 'zip' : '', refusal: ''}),
  extract: ({sources: [file], destination}) => task(() => {
    calls.push(['extract', file]);
    if (magic(file).startsWith('7z') || file.endsWith('.rar')) throw new Error(`Archives.extract ${destination}: ${REFUSED}`);
    throw new Error(`Archives.extract ${destination}: Archive exceeds the extraction size limit.`);
  }),
};
globalThis.__gvDownloads = {enqueue: ({destination}) => task(() => {
  mkdirSync(dirname(destination), {recursive: true});
  writeFileSync(destination, readFileSync(join(temp, 'Optiscaler.7z')));
})};
// engine.js's line to gv-tool, with the real program at the other end
globalThis.__gvTool = async (verb, args, {onProgress = null} = {}) => {
  calls.push(['tool', verb, args]);
  const request = ['GVT1', verb, ...Object.entries(args).map(([key, value]) => `${key}=${value}`), '', ''].join('\n');
  const run = spawnSync(gvTool, {input: request, encoding: 'utf8'});
  for (const line of run.stdout.split('\n')) {
    if (line.startsWith('ok')) return JSON.parse(line.slice(2).trim() || '{}');
    if (line.startsWith('fail')) throw new Error(line.slice(4).trim());
    if (line.startsWith('p ') && onProgress) onProgress(...line.slice(2).split(' ').map(Number));
  }
  throw new Error('Ghost VR’s tool stopped answering');
};

const stubs = join(temp, 'stubs');
mkdirSync(stubs);
const url = name => pathToFileURL(join(stubs, name)).href;
const data = body => `'data:text/javascript,${encodeURIComponent(body).replace(/'/g, '%27')}'`;
writeFileSync(join(stubs, 'core.mjs'), `export const FileSystem = globalThis.__gvFs, Archives = globalThis.__gvArchives,
  Downloads = globalThis.__gvDownloads, Http = {request: async () => { throw new Error('offline'); }}, Platform = {OS: 'test'};`);
writeFileSync(join(stubs, 'state.mjs'), 'export const DATA_DIR = globalThis.__gvData, note = text => globalThis.__gvNotes.push(text);');
writeFileSync(join(stubs, 'mods.mjs'), text(join(source, 'mods.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;')
  .replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';").replace("import RECIPES from './modrecipes.json';", 'const RECIPES = {};'));
writeFileSync(join(stubs, 'uevr.mjs'), text(join(source, 'uevr.js')).replace("import {feedFix, liveFix} from './fixes.js';", 'const feedFix = () => undefined, liveFix = () => undefined;')
  .replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';").replace("import PACKS from './uevrpacks.json';", 'const PACKS = {};'));
writeFileSync(join(stubs, 'publisher.mjs'), text(join(source, 'publisher.js')).replace("'@ps5-react/core'", `'${url('core.mjs')}'`));
writeFileSync(join(stubs, 'install.mjs'), text(join(source, 'install.js'))
  .replace("import {syncEyes} from './eyes.js';", 'const syncEyes = () => false;').replace("import {syncFirstPerson} from './firstperson.js';", 'const syncFirstPerson = () => false;')
  .replace("import {syncGraphics} from './graphics.js';", 'const syncGraphics = () => false;')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`).replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./tiles.js'", data("export const OPENVR_0911 = /x^/, dotnetProgram = async () => null, is32Bit = async () => false, writeUevrScripts = () => 0, uevrDpadOnce = () => false, uevrFrameLagOnce = () => false, syncUevrProfile = async () => {}, unityVrArg = () => '', hmdArgFor = (m, a) => a, publishTile = async () => 'FAKE79009', removeTile = async () => {}, refreshQuestTile = () => [];"))
  .replace("'./launchfile.js'", data('export const cleanArgs = text => String(text ?? "").trim();'))
  .replace("'./engine.js'", data('export const tool = (...a) => globalThis.__gvTool(...a);'))
  .replace("'./entry.js'", data('export const gameData = () => ({});'))
  .replace("'./steam.js'", data('export const downloadApp = async () => {}, steamState = () => ({signedIn: false}), verifiedOwned = async () => null;'))
  .replace("'./nexus.js'", data('export const dropFile = () => {}, recipeFile = async () => { throw new Error("no Nexus here"); }, fetchFile = recipeFile;'))
  .replace("'./nexuslayout.js'", `'${pathToFileURL(join(source, 'nexuslayout.js')).href}'`)
  .replace("'./uevr.js'", `'${url('uevr.mjs')}'`).replace("'./mods.js'", `'${url('mods.mjs')}'`)
  .replace("'./publisher.js'", `'${url('publisher.mjs')}'`)
  .replace("'./detect.js'", `'${pathToFileURL(join(source, 'detect.js')).href}'`)
  .replace("'./realvr.js'", `'${pathToFileURL(join(source, 'realvr.js')).href}'`));
const {unzip, runInstall} = await import(url('install.mjs'));

// unzip: the upscaler's part(), a maker's release, a Nexus Mods file
const stage = join(temp, 'data/upscale/.part');
mkdirSync(stage, {recursive: true});
writeFileSync(join(stage, 'left from before'), 'x');
await unzip({state: 'running'}, join(temp, 'Optiscaler.7z'), stage);
expect('the app tried its own unpacker first', calls[0]?.[0] === 'extract');
expect('then gv-tool unpacked the refused 7z', calls[1]?.[0] === 'tool' && calls[1][1] === 'unpack7z' && calls[1][2].limit === 8 * 1024 ** 3);
expect('every file arrived, the same bytes', readFileSync(join(stage, 'OptiScaler.dll')).equals(readFileSync(join(content, 'OptiScaler.dll')))
  && text(join(stage, 'Licenses/LICENSE.txt')) === 'license');
expect('nothing from before is left', !existsSync(join(stage, 'left from before')));
expect('app.log says who unpacked it and what it took', globalThis.__gvNotes.some(line => /^unpack: Optiscaler\.7z by Ghost VR’s tool .*2 files, \d+ MiB to decode$/.test(line)));

calls.length = 0;
let error = null;
try { await unzip({state: 'running'}, join(temp, 'other.zip'), join(temp, 'zipped')); } catch (e) { error = e; }
expect('another refusal stays as it was, no tool', /exceeds the extraction size limit/.test(error?.message) && !calls.some(call => call[0] === 'tool'));
writeFileSync(join(temp, 'big.rar'), 'Rar!\x1a\x07\x01\x00');
calls.length = 0;
error = null;
try { await unzip({state: 'running'}, join(temp, 'big.rar'), join(temp, 'rar')); } catch (e) { error = e; }
expect('a refused archive that isn’t a 7z keeps its refusal', error?.message.endsWith(REFUSED) && !calls.some(call => call[0] === 'tool'));

// A pasted link: downloaded, checked, unpacked into <data>/pc/<folder>, then looked through (this one holds no game)
calls.length = 0;
const steps = [];
error = null;
try {
  await runInstall({source: 'link', state: 'running', detail: {url: 'https://example.com/Optiscaler.7z'}}, {k: 'steam:3917090', n: 'Some Game', t: 'uevr'},
    (step, progress, extra) => steps.push([step, extra?.bytes]));
} catch (e) { error = e; }
const pc = join(temp, 'data/pc/steam-3917090');
expect('a pasted link’s 7z the app refuses is unpacked by gv-tool too', calls.some(call => call[0] === 'tool' && call[2].limit === 1024 ** 4)
  && readFileSync(join(pc, 'OptiScaler.dll')).equals(readFileSync(join(content, 'OptiScaler.dll'))));
expect('its unpack step shows the bytes', steps.some(([step, bytes]) => step === 'unpack' && bytes > 0));
expect('and the install goes on to look for the game', Boolean(error) && !/needs more memory|tool/.test(error.message));

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `${failed} failed` : 'unpack fallback: all passed');
process.exit(failed ? 1 : 0);
