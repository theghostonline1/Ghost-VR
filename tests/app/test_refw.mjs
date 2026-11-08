// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The REFramework install step on node's file system: everything lands beside the game's program, also
// when a folder install's exe is a level down (report 115: RESIDENT EVIL 2 DX12/re2.exe, MFReadWrite.dll
// not found). Downloads and unpacking are stand-ins that make each zip's known contents.
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync,
  writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {basename, dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-refw-'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const list = path => readdirSync(path).map(name => {
  const info = statSync(join(path, name));
  return {name, isDirectory: info.isDirectory(), size: info.size};
});
const text = path => readFileSync(path, 'utf8');
const task = work => ({done: Promise.resolve().then(work), cancel() {}, subscribe: () => () => {}});
const put = (root, files) => {
  for (const [rel, body] of Object.entries(files)) {
    mkdirSync(dirname(join(root, rel)), {recursive: true});
    writeFileSync(join(root, rel), body);
  }
};

// What each zip holds, by file name.
const ZIPS = {
  'refw-settings.zip': {'ps5vr_settings.lua': 'settings'},
  'mfreadwrite.zip': {'MFReadWrite.dll': 'mf'},
  'REFramework.zip': {'dinput8.dll': 'refw', 'reframework_revision.txt': 'rev'},
  'VR.zip': {'openxr_loader.dll': 'loader', 'reframework/autorun/re2_vr.lua': 'lua'},
};
const asked = [];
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
globalThis.__gvArchives = {extract: ({sources, destination}) => task(() => {
  mkdirSync(destination, {recursive: true});
  put(destination, ZIPS[basename(sources[0])] || {});
})};
globalThis.__gvDownloads = {enqueue: ({url, destination}) => task(() => {
  asked.push(url);
  if (url.includes('Missing')) throw new Error('HTTP 404');
  mkdirSync(dirname(destination), {recursive: true});
  writeFileSync(destination, 'zip');
})};
globalThis.__gvHttp = {request: async url => {
  asked.push(url);
  const repo = /repos\/(.+?)\/releases/.exec(url)[1];
  const tag = /tags\/(.+)$/.exec(url)?.[1] || `${repo.split('/')[1]}-latest`;
  const names = [...Object.keys(ZIPS), 'Missing.zip'];
  return {ok: true, json: async () => ({tag_name: tag,
    assets: names.map(name => ({name, size: 3, browser_download_url: `https://github.com/${repo}/${tag}/${name}`}))})};
}};
const PACKS_UNUSED = {
  'steam:1': {profile: {repo: 'someone/racer', tag: 'v2', asset: 'Racer-Win64-Shipping.zip'}, backend: {repo: 'fork/UEVR', tag: 'racerfix', asset: 'uevr.zip'}},
  'steam:2': {archive: 'Nested-Win64-Shipping.zip'},
  'steam:4': {profile: {repo: 'someone/bad', asset: 'NotAProfile.zip'}},
  'steam:5': {profile: {repo: 'someone/gone', asset: 'Missing.zip'}},
};

const stubs = join(temp, 'stubs');
mkdirSync(stubs);
const url = name => pathToFileURL(join(stubs, name)).href;
writeFileSync(join(stubs, 'core.mjs'), `export const FileSystem = globalThis.__gvFs, Archives = globalThis.__gvArchives,
  Downloads = globalThis.__gvDownloads, Http = globalThis.__gvHttp, Platform = {OS: 'test'};`);
writeFileSync(join(stubs, 'state.mjs'), 'export const DATA_DIR = globalThis.__gvData, note = text => globalThis.__gvNotes.push(text);');
writeFileSync(join(stubs, 'tiles.mjs'), "export const publishTile = async () => 'FAKE79009', removeTile = async () => {};");
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = async () => ({});');
writeFileSync(join(stubs, 'entry.mjs'), 'export const gameData = () => ({});');
writeFileSync(join(stubs, 'steam.mjs'), 'export const downloadApp = async () => {}, steamState = () => ({signedIn: false});');
writeFileSync(join(stubs, 'mods.mjs'), text(join(source, 'mods.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;').replace("import RECIPES from './modrecipes.json';", 'const RECIPES = {};'));
// The real uevr.js, with its JSON as the test's (the app's bundler resolves the bare import).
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


const install = async (dir, exe, source_ = 'folder') => {
  const path = join(temp, 'games', dir);
  if (!existsSync(path)) put(path, {[exe]: 'exe', [`${dirname(exe)}/re_chunk_000.pak`.replace(/^\.\//, '')]: 'pak'});
  asked.length = 0;
  const job = {source: source_, state: 'running', detail: {path, exe}};
  const record = await runInstall(job, {k: 'steam:883710', n: 'Resident Evil 2', t: 'refw', i: {}}, () => {});
  return {path, record};
};

// A folder whose program is a level down: everything beside re2.exe, nothing at the folder's top.
let {path, record} = await install('re2', 'RESIDENT EVIL 2 DX12/re2.exe');
const home = join(path, 'RESIDENT EVIL 2 DX12');
expect('the method is REFramework', record.method === 'refw' && record.exe === 'RESIDENT EVIL 2 DX12/re2.exe');
expect('MFReadWrite.dll beside the program', existsSync(join(home, 'MFReadWrite.dll')));
expect('REFramework beside the program', existsSync(join(home, 'dinput8.dll')) && existsSync(join(home, 'reframework/autorun/re2_vr.lua')));
expect('the settings script in its autorun', existsSync(join(home, 'reframework/autorun/ps5vr_settings.lua')));
expect('OpenXR beside the program', existsSync(join(home, 'openxr_loader.dll')));
expect('nothing at the folder top', !['MFReadWrite.dll', 'dinput8.dll', 'openxr_loader.dll', 'reframework'].some(name => existsSync(join(path, name))));
expect('the record lists them under the program folder', record.files.some(file => file.path === 'RESIDENT EVIL 2 DX12/MFReadWrite.dll'));
({record} = await install('re2', 'RESIDENT EVIL 2 DX12/re2.exe'));
expect('a second install fetches no REFramework', !asked.some(u => u.includes('REFramework-nightly')));
restoreFolder(path);
expect('removal takes the parts and keeps the game', !existsSync(join(home, 'dinput8.dll')) && existsSync(join(home, 're2.exe')));

// A Steam-style folder with the program at the top: as before.
({path, record} = await install('re7', 're7.exe'));
expect('program at the top: parts at the top', existsSync(join(path, 'MFReadWrite.dll')) && existsSync(join(path, 'dinput8.dll')));

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `test_refw: ${failed} FAILED` : 'test_refw: all ok');
process.exit(failed ? 1 : 0);
