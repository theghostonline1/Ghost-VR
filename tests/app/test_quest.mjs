// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A Quest game through the app's real install step (install.js) on node's file system: a folder with an
// APK and its OBB, read by the real gv-tool (engine/out/gv-tool, `apk`), gets the plan.json Venture reads,
// and its tile entry starts Venture from the shared runtime folder. A pasted .apk link stays a file.
import {chmodSync, cpSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync,
  writeFileSync} from 'node:fs';
import {spawnSync} from 'node:child_process';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const gvTool = join(here, '../../engine/out/gv-tool');
const temp = mkdtempSync(join(tmpdir(), 'gv-quest-'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const list = path => readdirSync(path).map(name => {
  const info = statSync(join(path, name));
  return {name, isDirectory: info.isDirectory(), size: info.size};
});
const text = path => readFileSync(path, 'utf8');
const task = work => ({done: Promise.resolve().then(work), cancel() {}, subscribe: () => () => {}});

globalThis.__gvData = join(temp, 'data');
globalThis.__gvNotes = [];
globalThis.__gvFs = {
  readDir: list, exists: existsSync, rename: renameSync, chmod: chmodSync,
  mkdir: (path, options) => mkdirSync(path, options),
  remove: path => rmSync(path, {recursive: true, force: true}),
  removeTree: path => rmSync(path, {recursive: true, force: true}),
  readFile: text,
  writeFile: (path, body) => writeFileSync(path, body),
};
globalThis.__gvArchives = {
  extract: () => task(() => { throw new Error('an APK must not be unpacked'); }),
  inspect: () => ({kind: 'zip'}),
};
globalThis.__gvDownloads = {enqueue: ({url, destination}) => task(() => {
  mkdirSync(dirname(destination), {recursive: true});
  cpSync(join(here, 'samples/quest-apk/base.apk'), destination);
})};
globalThis.__gvHttp = {request: async () => ({ok: false})};
// gv-tool for real: the same line the app sends on the console.
globalThis.__gvTool = async (verb, args) => {
  const request = `GVT1\n${verb}\n${Object.entries(args).map(([k, v]) => `${k}=${v}`).join('\n')}\n\n`;
  const out = spawnSync(gvTool, {input: request}).stdout.toString().trim();
  if (!out.startsWith('ok')) throw new Error(out);
  return JSON.parse(out.slice(3) || '{}');
};

const stubs = join(temp, 'stubs');
mkdirSync(stubs);
const url = name => pathToFileURL(join(stubs, name)).href;
writeFileSync(join(stubs, 'core.mjs'), `export const FileSystem = globalThis.__gvFs, Archives = globalThis.__gvArchives,
  Downloads = globalThis.__gvDownloads, Http = globalThis.__gvHttp, Platform = {OS: 'test'};`);
writeFileSync(join(stubs, 'state.mjs'), 'export const DATA_DIR = globalThis.__gvData, note = text => globalThis.__gvNotes.push(text);');
writeFileSync(join(stubs, 'tiles.mjs'), "export const publishTile = async () => 'FAKE79010', removeTile = async () => {};");
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = (verb, args) => globalThis.__gvTool(verb, args);');
writeFileSync(join(stubs, 'steam.mjs'), 'export const downloadApp = async () => {}, steamState = () => ({signedIn: false});');
const data = text(join(source, 'gamedata.json'));
writeFileSync(join(stubs, 'entry.mjs'), text(join(source, 'entry.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;')
  .replace("import GAME_DATA from './gamedata.json';", `const GAME_DATA = ${data};`)
  .replace("import RELEASE from './runtimes.json';", "const RELEASE = {current: 'kit020'};"));
writeFileSync(join(stubs, 'mods.mjs'), text(join(source, 'mods.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;').replace("import RECIPES from './modrecipes.json';", 'const RECIPES = {};'));
writeFileSync(join(stubs, 'uevr.mjs'), text(join(source, 'uevr.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;')
  .replace("import PACKS from './uevrpacks.json';", 'const PACKS = {};'));
writeFileSync(join(stubs, 'install.mjs'), text(join(source, 'install.js'))
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./tiles.js'", `'${url('tiles.mjs')}'`)
  .replace("'./engine.js'", `'${url('engine.mjs')}'`)
  .replace("'./entry.js'", `'${url('entry.mjs')}'`)
  .replace("'./steam.js'", `'${url('steam.mjs')}'`)
  .replace("'./uevr.js'", `'${url('uevr.mjs')}'`)
  .replace("'./mods.js'", `'${url('mods.mjs')}'`)
  .replace("'./detect.js'", `'${pathToFileURL(join(source, 'detect.js')).href}'`)
  .replace("'./realvr.js'", `'${pathToFileURL(join(source, 'realvr.js')).href}'`));
const {runInstall, restoreFolder} = await import(url('install.mjs'));
const {makeEntry, entryIni} = await import(url('entry.mjs'));

const GAME = {k: 'quest:3600360710032222', n: 'Open Brush', t: 'quest', i: {quest: '3600360710032222'}};

// A folder of the player's own: the APK and its OBB, the way `adb pull` leaves them.
const folder = join(temp, 'games', 'Quest Games', 'hello');
mkdirSync(folder, {recursive: true});
cpSync(join(here, 'samples/quest-apk'), folder, {recursive: true});
let record = await runInstall({source: 'folder', state: 'running', detail: {path: folder}}, GAME, () => {});
const plan = JSON.parse(text(join(folder, 'plan.json')));
expect('the method is quest, the APK its program', record.method === 'quest' && record.exe === 'base.apk');
expect('plan.json: package and version from the APK', plan.package === 'org.khronos.openxr.hello_xr.vulkan' &&
  plan.versionCode === 1065 && plan.version === '1.1.65' && plan.source === 'import');
expect('plan.json: the APK and its OBB', JSON.stringify(plan.files) === JSON.stringify([{kind: 'apk', name: 'base.apk'},
  {kind: 'obb', name: 'main.1065.org.khronos.openxr.hello_xr.vulkan.obb'}]));
expect('the record lists plan.json as ours', record.files.some(file => file.path === 'plan.json' && !file.original));
expect('the version recorded', record.version === '1.1.65');
const entry = makeEntry(GAME, {...record, tile: 'FAKE79010'}, '/data/ghostvr/runtime');
expect('the tile starts Venture with the game folder', entry.dir === '/data/ghostvr/runtime/venture-0201' &&
  entry.exe === 'venture-runtime.exe' && entry.args.includes(`--game "Z:${folder.replace(/\//g, '\\')}"`));
expect('entry.ini says quest', entryIni(entry).includes('method = quest'));
writeFileSync(join(folder, 'plan.json'), '{"source":"meta","package":"org.khronos.openxr.hello_xr.vulkan","files":[{"kind":"apk","name":"base.apk"}]}\n');
record = await runInstall({source: 'vr', state: 'running', detail: {path: folder}}, GAME, () => {});
expect("a plan Venture wrote itself stays", JSON.parse(text(join(folder, 'plan.json'))).source === 'meta');
restoreFolder(folder);
expect('Remove keeps the APK', existsSync(join(folder, 'base.apk')));

// A pasted link to an APK (Open Brush's own release page): kept as a file, not unpacked.
const linked = await runInstall({source: 'link', state: 'running',
  detail: {url: 'https://github.com/icosa-foundation/open-brush/releases/download/2.32.0/OpenBrush_Quest_2.32.0.apk'}}, GAME, () => {});
expect('a linked APK is the game', linked.method === 'quest' && linked.exe === 'OpenBrush_Quest_2.32.0.apk' &&
  existsSync(join(linked.dir, 'plan.json')));

// Not an Android app: says so.
const junk = join(temp, 'games', 'junk');
mkdirSync(junk, {recursive: true});
writeFileSync(join(junk, 'game.apk'), 'not a zip');
let error = '';
try { await runInstall({source: 'folder', state: 'running', detail: {path: junk}}, GAME, () => {}); } catch (e) { error = e.message; }
expect('a broken APK is refused with a reason', /Android|manifest/i.test(error));

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `test_quest: ${failed} FAILED` : 'test_quest: all ok');
process.exit(failed ? 1 : 0);
