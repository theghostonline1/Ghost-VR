// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The community-mod install step (recipes in modrecipes.json) on node's file system: which releases it
// fetches, which files land beside the game, OpenComposite in place of a mod's OpenVR, and the folder
// put back by Remove. Downloads and unpacking are stand-ins that make each archive's known contents.
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync,
  writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {basename, dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {remove} from './realremove.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-mods-'));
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

const RECIPES = {
  'steam:1': {game: 'Pick', mod: 'Pick VR', by: 'a', page: 'p', exe: 'Pick_Steam.exe',
    parts: [{repo: 'a/pick', asset: '^PICK_v.*\\.zip$', from: 'files', files: ['proxy.dll', 'pick.ini'], keep: ['pick.ini']}],
    overrides: 'dinput8=n,b'},
  'steam:2': {game: 'Bare', mod: 'Bare VR', by: 'b', page: 'p', exe: 'Bare.exe',
    parts: [{repo: 'b/bare', asset: '^dxgi\\.dll$'}], overrides: 'dxgi=n,b'},
  'steam:3': {game: 'Unity', mod: 'Unity VR', by: 'c', page: 'p', exe: 'Unity.exe', args: '-vrmode OpenVR',
    parts: [{repo: 'c/unity', asset: '^UnityVR_v.*\\.zip$'}], overrides: 'winhttp=n,b',
    writes: [{path: 'VRMODE.txt', text: 'SteamVR'}]},
  'steam:4': {game: 'Two', mod: 'Two VR', by: 'd', page: 'p', exe: 'Two.exe',
    parts: [{repo: 'Loader/Loader', tag: 'v6', asset: '^Loader-x64\\.zip$'}, {repo: 'd/two', asset: '^Two-.*\\.zip$', pre: true}]},
  'steam:5': {game: 'Old', mod: 'Old VR', by: 'e', page: 'p', exe: 'Old.exe', parts: [{repo: 'e/old', asset: '^OldVR\\.zip$'}]},
  // A community mod, with the file it was checked with; 'steam:7' says another one than the release holds now.
  'steam:6': {game: 'Pick', mod: 'Pick Other', by: 'f', page: 'p', exe: 'Pick_Steam.exe', parts: [{repo: 'f/other', tag: 'v1', asset: '^dxgi\\.dll$', sha256: 'a'.repeat(64)}]},
  'steam:7': {game: 'Pick', mod: 'Pick Other', by: 'f', page: 'p', exe: 'Pick_Steam.exe', parts: [{repo: 'f/other', tag: 'v1', asset: '^dxgi\\.dll$', sha256: 'b'.repeat(64)}]},
  'steam:8': {game: 'Pick', mod: 'Pick Gone', by: 'g', page: 'p', exe: 'Pick_Steam.exe', parts: [{repo: 'f/other', tag: 'v1', asset: '^gone\\.zip$'}]},
  // Titanfall 2's shape: a publisher's sign-in, one archive for several folders, files made from the game's own archives.
  'steam:20': {game: 'Fall', mod: 'Fall VR', by: 'h', page: 'p', exe: 'Fall.exe', publisher: 'EA', overrides: 'wsock32=n,b', vr: 'openxr',
    parts: [{repo: 'h/fall', tag: 'v1', asset: '^Fall\\.zip$', places: [{files: ['mods', 'NOTICE'], to: 'FALLVR'}, {files: ['Fall.dll'], to: 'FALLVR/plugins'},
      {files: ['steam_api64.dll'], to: 'FALLVR/tools'}, {from: 'bin/x64', files: ['wsock32.dll'], to: 'bin/x64_retail'}, {from: 'patches', make: 'vpkpatch', to: 'FALLVR'}]}],
    writes: [{path: 'args.txt', text: '-windowed\n'}]},
  // One maker's entry and the version after it.
  'steam:10': {game: 'Pick', mod: 'Pinned', by: 'f', page: 'p', exe: 'Pick_Steam.exe', parts: [{repo: 'f/other', tag: 'v1', asset: '^dxgi\\.dll$', sha256: 'a'.repeat(64)}]},
  'steam:11': {game: 'Pick', mod: 'Pinned', by: 'f', page: 'p', exe: 'Pick_Steam.exe', args: '-vr', parts: [{repo: 'f/other', tag: 'v1', asset: '^dxgi\\.dll$', sha256: 'a'.repeat(64)}]},
};
// Archive contents by asset name; '32' marks a 32-bit DLL for the api stand-in.
const ZIPS = {
  'PICK_v1.zip': {'PICK/files/proxy.dll': 'mod', 'PICK/files/pick.ini': 'defaults', 'PICK/README.md': 'x', 'PICK/source/a.cpp': 'x'},
  'UnityVR_v2.zip': {'UnityVR/BepInEx/plugins/vr.dll': 'plugin', 'UnityVR/winhttp.dll': 'doorstop',
    'UnityVR/Unity_Data/Plugins/openvr_api.dll': 'modopenvr', 'UnityVR/Unity_Data/globalgamemanagers': 'modded'},
  'Loader-x64.zip': {'BepInEx/core/Loader.dll': 'loader', 'winhttp.dll': 'doorstop'},
  'Two-1.zip': {'BepInEx/plugins/two.dll': 'plugin', 'Two_Data/Plugins/x86_64/openvr_api.dll': 'modopenvr'},
  'OldVR.zip': {'openvr_api.dll': '32', 'oldvr.dll': 'mod'},
  'Fall.zip': {'mods/Fall/mod.json': 'mod', 'mods/Fall/deep/a.nut': 'script', 'NOTICE': 'n', 'Fall.dll': 'plugin', 'steam_api64.dll': 'mods own', 'README.md': 'x',
    'bin/x64/wsock32.dll': 'loader', 'bin/x64/other.dll': 'x', 'patches/manifest.json': '{}'},
  'opencomposite.zip': {'openvr_api.dll': 'opencomposite'},
  'opencomposite32.zip': {'openvr_api.dll': 'opencomposite32'},
};
let held = '', noDigest = false;   // the checksum the last download was held to; a release from before GitHub had any
const RELEASES = {
  'a/pick': ['PICK_v1.zip', 'PICK_v1.zip.sha256'], 'b/bare': ['dxgi.dll'], 'c/unity': ['UnityVR_v2.zip'],
  'Loader/Loader': ['Loader-x64.zip', 'Loader-x86.zip'], 'd/two': ['Two-1.zip'], 'e/old': ['OldVR.zip'], 'f/other': ['dxgi.dll'], 'h/fall': ['Fall.zip'],
};
const asked = [];
globalThis.__gvData = join(temp, 'data');
globalThis.__gvFs = {
  readDir: list, exists: existsSync, rename: renameSync, chmod: chmodSync,
  mkdir: (path, options) => mkdirSync(path, options),
  remove,
  removeTree: path => rmSync(path, {recursive: true, force: true}),
  readFile: text,
  writeFile: (path, body) => writeFileSync(path, body),
};
globalThis.__gvArchives = {extract: ({sources, destination}) => task(() => {
  mkdirSync(destination, {recursive: true});
  put(destination, ZIPS[basename(sources[0])] || {});
})};
globalThis.__gvDownloads = {enqueue: ({url, destination, sha256}) => task(() => {
  asked.push(url);
  held = sha256;
  mkdirSync(dirname(destination), {recursive: true});
  writeFileSync(destination, basename(destination) === 'dxgi.dll' ? 'bare' : 'zip');
})};
globalThis.__gvHttp = {request: async url => {
  asked.push(url);
  const repo = /repos\/(.+?)\/releases/.exec(url)[1];
  const release = tag => ({tag_name: tag, draft: false,
    assets: RELEASES[repo].map(name => ({name, size: 3, digest: noDigest ? null : `sha256:${'a'.repeat(64)}`, browser_download_url: `https://github.com/${repo}/${tag}/${name}`}))});
  if (url.endsWith('?per_page=10')) return {ok: true, json: async () => [{tag_name: 'draft', draft: true, assets: []}, release('pre-1')]};
  return {ok: true, json: async () => release(/tags\/(.+)$/.exec(url)?.[1] || `${repo.split('/')[1]}-latest`)};
}};
globalThis.__gvTool = async (verb, args) => {
  if (verb !== 'api') throw new Error(`no ${verb} here`);
  return {machine: text(args.path) === '32' ? 0x14c : 0x8664};
};

const stubs = join(temp, 'stubs');
mkdirSync(stubs);
const url = name => pathToFileURL(join(stubs, name)).href;
writeFileSync(join(stubs, 'core.mjs'), `export const FileSystem = globalThis.__gvFs, Archives = globalThis.__gvArchives,
  Downloads = globalThis.__gvDownloads, Http = globalThis.__gvHttp, Platform = {OS: 'test'};`);
writeFileSync(join(stubs, 'state.mjs'), 'export const DATA_DIR = globalThis.__gvData, note = () => {};');
writeFileSync(join(stubs, 'tiles.mjs'), "export const OPENVR_0911 = /(^|\\/)OpenVRv0\\.9\\.11(\\/|$)/i; export const dotnetProgram = async () => null; export const is32Bit = async path => { try { return (await globalThis.__gvTool('api', {path})).machine === 0x14c; } catch { return false; } }; export const writeUevrScripts = () => 0, uevrDpadOnce = () => false, uevrFrameLagOnce = () => false, syncUevrProfile = async (...a) => globalThis.__gvSync?.(...a), unityVrArg = () => '', hmdArgFor = (method, args) => args, publishTile = async () => 'FAKE79009', removeTile = async () => {}, refreshQuestTile = () => [];");
writeFileSync(join(stubs, 'launchfile.mjs'), "export const cleanArgs = text => String(text ?? '').replace(/[\\u0000-\\u001f\\u007f]+/g, ' ').replace(/ {2,}/g, ' ').trim().slice(0, 500);");
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = (...args) => globalThis.__gvTool(...args);');
writeFileSync(join(stubs, 'entry.mjs'), 'export const gameData = () => ({});');
writeFileSync(join(stubs, 'steam.mjs'), 'export const downloadApp = async () => {}, steamState = () => ({signedIn: false}), ownsApp = () => true, verifiedOwned = async () => globalThis.__gvOwned ?? null;');
writeFileSync(join(stubs, 'uevr.mjs'), text(join(source, 'uevr.js')).replace("import {feedFix, liveFix} from './fixes.js';", 'const feedFix = () => undefined, liveFix = () => undefined;').replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';")
  .replace("import PACKS from './uevrpacks.json';", 'const PACKS = {};'));
writeFileSync(join(stubs, 'mods.mjs'), text(join(source, 'mods.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;').replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';")
  .replace("import RECIPES from './modrecipes.json';", `const RECIPES = ${JSON.stringify(RECIPES)};`));
writeFileSync(join(stubs, 'publisher.mjs'), text(join(source, 'publisher.js')).replace("'@ps5-react/core'", `'${url('core.mjs')}'`));
writeFileSync(join(stubs, 'install.mjs'), text(join(source, 'install.js'))
  .replace("import {syncEyes} from './eyes.js';", 'const syncEyes = () => false;').replace("import {syncFirstPerson} from './firstperson.js';", 'const syncFirstPerson = () => false;').replace("import {syncGraphics} from './graphics.js';", 'const syncGraphics = () => false;')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./tiles.js'", `'${url('tiles.mjs')}'`)
  .replace("'./launchfile.js'", `'${url('launchfile.mjs')}'`)
  .replace("'./engine.js'", `'${url('engine.mjs')}'`)
  .replace("'./entry.js'", `'${url('entry.mjs')}'`)
  .replace("'./steam.js'", `'${url('steam.mjs')}'`)
  .replace("'./nexus.js'", `'data:text/javascript,${encodeURIComponent('export const dropFile = () => {}, recipeFile = async () => { throw new Error("no Nexus here"); }, fetchFile = recipeFile;')}'`).replace("'./nexuslayout.js'", `'${pathToFileURL(join(source, 'nexuslayout.js')).href}'`)
  .replace("'./uevr.js'", `'${url('uevr.mjs')}'`)
  .replace("'./mods.js'", `'${url('mods.mjs')}'`)
  .replace("'./publisher.js'", `'${url('publisher.mjs')}'`)
  .replace("'./detect.js'", `'${pathToFileURL(join(source, 'detect.js')).href}'`)
  .replace("'./realvr.js'", `'${pathToFileURL(join(source, 'realvr.js')).href}'`));
const {runInstall, restoreFolder} = await import(url('install.mjs'));

const install = async (id, files, jobSource = 'folder') => {
  const path = join(temp, 'games', String(id));
  if (!existsSync(path)) put(path, files);
  asked.length = 0;
  const record = await runInstall({source: jobSource, state: 'running', detail: {path}},
    {k: `steam:${id}`, n: RECIPES[`steam:${id}`]?.game || 'None', t: 'mod', i: {}}, () => {});
  return {path, record};
};
const has = (path, rel) => existsSync(join(path, rel));

// A part taken from one folder of the zip, two files of it; the recipe names the program.
let {path, record} = await install(1, {'Pick_Steam.exe': 'exe', 'tools/BiggerHelper.exe': 'x'.repeat(50)});
expect('method is mod', record.method === 'mod');
expect("the recipe's program, not the biggest", record.exe === 'Pick_Steam.exe');
expect('only the named files, beside the program', text(join(path, 'proxy.dll')) === 'mod' && has(path, 'pick.ini') &&
  !has(path, 'README.md') && !has(path, 'source') && !has(path, 'files'));
expect('overrides recorded for the entry', record.overrides === 'dinput8=n,b');
expect('version is the release', record.version === 'pick-latest');
expect('no stage left', !has(path, '.ghostvr-stage'));
writeFileSync(join(path, 'pick.ini'), 'mine');
({record} = await install(1));
expect('a second install fetches nothing', asked.length === 0 && record.version === 'pick-latest');
await install(1, null, 'vr');
expect("Reinstall VR fetches again and keeps the player's settings", asked.length > 0 && text(join(path, 'pick.ini')) === 'mine');
expect('and replaces its own file without calling it the original', !has(path, `proxy.dll.ghostvr-orig`));
restoreFolder(path);
expect('Remove takes the mod out, the game stays', !has(path, 'proxy.dll') && has(path, 'Pick_Steam.exe'));

// A release that is one bare DLL, beside a program deep in the folder.
({path, record} = await install(2, {'Sources/Bin/Bare.exe': 'exe', 'Bare.exe.lnk': 'x'}));
expect('bare DLL beside the program', record.exe === 'Sources/Bin/Bare.exe' && text(join(path, 'Sources/Bin/dxgi.dll')) === 'bare');

// A Unity mod with its own loader and OpenVR: the game's openvr_api.dll was there first.
({path, record} = await install(3, {'Unity.exe': 'exe', 'Unity_Data/Plugins/openvr_api.dll': 'gameopenvr',
  'Unity_Data/globalgamemanagers': 'original'}));
expect('the zip folder goes in the root', text(join(path, 'BepInEx/plugins/vr.dll')) === 'plugin' && has(path, 'winhttp.dll'));
expect("the game's file stays as its original", text(join(path, 'Unity_Data/globalgamemanagers')) === 'modded' &&
  text(join(path, 'Unity_Data/globalgamemanagers.ghostvr-orig')) === 'original');
expect('OpenComposite in place of OpenVR', text(join(path, 'Unity_Data/Plugins/openvr_api.dll')) === 'opencomposite');
expect("the game's own OpenVR kept as the original, not the mod's",
  text(join(path, 'Unity_Data/Plugins/openvr_api.dll.ghostvr-orig')) === 'gameopenvr');
expect('OpenComposite settings beside it', has(path, 'Unity_Data/Plugins/opencomposite.ini'));
expect('launch arguments from the recipe', record.args === '-vrmode OpenVR');
expect('a written file', text(join(path, 'VRMODE.txt')) === 'SteamVR');
restoreFolder(path);
expect('Remove brings back the game OpenVR and data', text(join(path, 'Unity_Data/Plugins/openvr_api.dll')) === 'gameopenvr' &&
  text(join(path, 'Unity_Data/globalgamemanagers')) === 'original');
expect('and leaves no mod file', !has(path, 'winhttp.dll') && !has(path, 'BepInEx') && !has(path, 'VRMODE.txt') &&
  !has(path, 'Unity_Data/Plugins/opencomposite.ini'));

// Two parts in order: a loader pinned to its tag, then a mod that only has pre-releases.
({path, record} = await install(4, {'Two.exe': 'exe'}));
expect('loader asked for at its tag', asked.some(u => u.endsWith('/repos/Loader/Loader/releases/tags/v6')));
expect('pre-releases listed, the draft skipped', asked.some(u => u.endsWith('/repos/d/two/releases?per_page=10')) && record.version === 'v6 + pre-1');
expect('both parts in place', has(path, 'BepInEx/core/Loader.dll') && has(path, 'BepInEx/plugins/two.dll'));
expect('the 64-bit mod OpenVR became OpenComposite', text(join(path, 'Two_Data/Plugins/x86_64/openvr_api.dll')) === 'opencomposite');

// A 32-bit OpenVR mod: its DLL leaves and the 32-bit OpenComposite goes in (Home Sweet Home 515, Qantas VR 394).
({path} = await install(5, {'Old.exe': 'exe'}));
expect('32-bit OpenVR mod gets the 32-bit OpenComposite', text(join(path, 'openvr_api.dll')) === 'opencomposite32' && has(path, 'opencomposite.ini'));

// Another mod of the same game, picked over the one that's in: the first one's files come out, the game's own return.
let message = '';
{
  const path = join(temp, 'games', 'switch');
  put(path, {'Pick_Steam.exe': 'exe', 'proxy.dll': 'the game’s'});
  const go = key => runInstall({source: 'vr', state: 'running', detail: {path}}, {k: key, n: 'Pick', t: 'mod', i: {}}, () => {});
  let rec = await go('steam:1');
  expect('the record names the mod', rec.mod === 'Pick VR' && text(join(path, 'proxy.dll')) === 'mod');
  rec = await go('steam:6');
  expect('another mod takes its place cleanly', rec.mod === 'Pick Other' && has(path, 'dxgi.dll') && !has(path, 'pick.ini')
    && text(join(path, 'proxy.dll')) === 'the game’s' && !has(path, 'proxy.dll.ghostvr-orig'));
  try { await go('steam:7'); } catch (error) { message = error.message; }
  try { await go('steam:8'); } catch { /* its file isn't there */ }
  expect('a mod that can’t be fetched leaves the one that’s in', has(path, 'dxgi.dll') && JSON.parse(text(join(path, 'ghostvr.json'))).mod === 'Pick Other');
  expect('a file changed since the mod was checked isn’t installed', /changed since it was checked/.test(message));
  noDigest = true;
  await go('steam:7');
  expect('a file GitHub has no checksum for is held to the pin as it downloads', held === 'b'.repeat(64));
  noDigest = false;
}

// A maker's own entry pins its files: the record says which setup went in, so the next one shows as an update.
{
  const {setupOf} = await import(url('uevr.mjs'));
  const path = join(temp, 'games', 'pinned');
  put(path, {'Pick_Steam.exe': 'exe'});
  const go = (key, source = 'vr') => runInstall({source, state: 'running', detail: {path}}, {k: key, n: 'Pick', t: 'mod', i: {}}, () => {});
  expect('the app’s own recipe has no setup to compare', setupOf(RECIPES['steam:1']) === undefined && (await go('steam:1')).mod_setup === undefined);
  const first = await go('steam:10');
  expect('a maker’s recipe is recorded with its files', first.mod_setup === setupOf(RECIPES['steam:10']) && first.mod_setup.includes('a'.repeat(16)) && first.version === 'v1');
  expect('a changed launch argument counts as a new setup', setupOf(RECIPES['steam:11']) !== first.mod_setup);
  expect('adding the folder again leaves what’s in, and says so', (await go('steam:11', 'folder')).mod_setup === first.mod_setup);
  expect('the update puts the new one in', (await go('steam:11')).mod_setup === setupOf(RECIPES['steam:11']));
}

// No recipe: a clear error.
message = '';
try { await install(9, {'Game.exe': 'exe'}); } catch (error) { message = error.message; }
expect('no recipe, no install', /No VR mod recipe/.test(message));

// Fallout 4 VR 207: the copy has Fallout4VR.exe and no openvr_api.dll; the program imports it by name, so it is an
// OpenVR game and OpenComposite's DLL goes beside it. A folder whose programs import no OpenVR still has no VR files.
{
  const tool0 = globalThis.__gvTool;
  globalThis.__gvTool = async (verb, args) => (verb === 'api' ? {openvr: /Fallout4VR\.exe$/.test(args.path)} : tool0(verb, args));
  const path = join(temp, 'games', 'fo4vr');
  put(path, {'Fallout4VR.exe': 'x'.repeat(40), 'bink2w64.dll': 'x', 'Data/Fallout4_VR.esm': 'x'});
  const rec = await runInstall({source: 'folder', state: 'running', detail: {path}}, {k: 'steam:611660', n: 'Fallout 4 VR', t: 'openvr', i: {}}, () => {});
  expect('207: OpenVR from the import table', rec.method === 'openvr' && rec.exe === 'Fallout4VR.exe');
  expect('207: OpenComposite beside the program', text(join(path, 'openvr_api.dll')) === 'opencomposite' && has(path, 'opencomposite.ini'));
  expect('207: no 0.9.11 key for a newer OpenVR', !text(join(path, 'opencomposite.ini')).includes('openvr0911'));
  // Trials on Tatooine 536: Unreal 4.10's OpenVR 0.9.11 folder; OpenComposite is told to answer that SDK's versions
  const ue = join(temp, 'games', 'tatooine');
  const sdk = 'Engine/Binaries/ThirdParty/OpenVR/OpenVRv0.9.11/Win64';
  put(ue, {'Tatooine.exe': 'x', [`${sdk}/openvr_api.dll`]: 'gameopenvr'});
  const rec2 = await runInstall({source: 'folder', state: 'running', detail: {path: ue}}, {k: 'steam:9536', n: 'Tatooine', t: 'openvr', i: {}}, () => {});
  expect('536: OpenComposite in the 0.9.11 folder', rec2.method === 'openvr' && text(join(ue, `${sdk}/openvr_api.dll`)) === 'opencomposite');
  expect('536: its opencomposite.ini says openvr0911 = on', /^openvr0911 = on$/m.test(text(join(ue, `${sdk}/opencomposite.ini`))));
  const none = join(temp, 'games', 'nonevr');
  put(none, {'Game.exe': 'x'});
  let error = '';
  try { await runInstall({source: 'folder', state: 'running', detail: {path: none}}, {k: 'steam:9', n: 'Flat', t: 'openvr', i: {}}, () => {}); } catch (e) { error = e.message; }
  expect('no OpenVR import: still no VR files', /no openvr_api\.dll was found/.test(error));
  globalThis.__gvTool = tool0;
}

// IRON REBELLION 621: added from /data/pcvr, the folder 25 other games sit in, and the tile started one of those.
// Ziggy 575 and 654: every .pak still called .pak.sndr, a copy that never finished.
{
  const all = join(temp, 'games', 'pcvr'), tryIt = async (path, k, n, t = 'openvr', exe = undefined) => {
    try { await runInstall({source: 'folder', state: 'running', detail: {path, exe}}, {k, n, t, i: {}}, () => {}); return ''; } catch (e) { return e.message; } };
  put(all, {'Synth Riders/SynthRiders.exe': 'x', 'Synth Riders/UnityPlayer.dll': 'x', 'Synth Riders/openvr_api.dll': 'game', 'Synth Riders/ghostvr.json': '{"key": "steam:885000", "files": []}',
    'EarthVR/Earth.exe': 'x', 'EarthVR/openvr_api.dll': 'game', 'EarthVR/ghostvr.json': '{"key": "steam:348250", "files": []}',
    'Iron Rebellion v1/IronRebellion.exe': 'x', 'Iron Rebellion v1/UnityPlayer.dll': 'x', 'Iron Rebellion v1/openvr_api.dll': 'game', 'steam_settings/steam_appid.txt': '1'});
  const said = await tryIt(all, 'steam:1192900', 'IRON REBELLION');
  expect('621: a folder of games isn’t added as one, and its own folder is named', /holds 3 games\. Pick Iron Rebellion v1 in it$/.test(said));
  expect('621: nothing in the others was touched', text(join(all, 'EarthVR/openvr_api.dll')) === 'game' && !existsSync(join(all, 'ghostvr.json')));
  expect('621: not there at all: pick its own folder', /Pick Beat Saber’s own folder$/.test(await tryIt(all, 'steam:620980', 'Beat Saber')));
  expect('621: its own folder is added', (await tryIt(join(all, 'Iron Rebellion v1'), 'steam:1192900', 'IRON REBELLION')) === '');
  // games with folders of their own: a flat and a VR build side by side, and one whose program sits further in
  const two = join(temp, 'games', 'twobuilds');
  put(two, {'Flat/Pools.exe': 'x', 'Flat/UnityPlayer.dll': 'x', 'VR/PoolsVR.exe': 'x', 'VR/UnityPlayer.dll': 'x', 'VR/openvr_api.dll': 'game'});
  expect('a game with two builds in it is one game', (await tryIt(two, 'steam:2663530', 'POOLS')) === '');
  const ziggy = join(temp, 'games', 'ziggy'), paks = 'Ziggy/Content/Paks';
  put(ziggy, {'ZiggyGame.exe': 'x', 'Engine/Binaries/ThirdParty/OpenVR/openvr_api.dll': 'game', 'Ziggy/Binaries/Win64/ZiggyGame-Win64-Shipping.exe': 'x',
    [`${paks}/pakchunk0-WindowsNoEditor.pak.sndr`]: 'x', [`${paks}/pakchunk1-WindowsNoEditor.pak.sndr`]: 'x'});
  expect('575: an unfinished copy says so', /^This copy isn’t finished: 2 files are still .* \(\.sndr\)\. Copy the game again$/.test(await tryIt(ziggy, 'steam:1644820', 'Ziggy')));
  rmSync(join(ziggy, paks), {recursive: true});
  put(ziggy, {[`${paks}/pakchunk0-WindowsNoEditor.pak`]: 'x', [`${paks}/pakchunk0-WindowsNoEditor.pak.part`]: 'x', [`${paks}/read.part`]: 'x'});
  expect('finished, with a leftover beside it: added', (await tryIt(ziggy, 'steam:1644820', 'Ziggy')) === '');
}

// FlatOut 4 VR 415: listed as OpenVR, OpenXR on Steam, no VR DLL anywhere in the folder; its program carries
// OpenXR's loader (gv-tool api xr=1). Native OpenXR, nothing of ours beside it. Only asked with xr=1; a program
// without the loader still has no VR files.
{
  const tool0 = globalThis.__gvTool;
  const asks = [];
  globalThis.__gvTool = async (verb, args) => {
    if (verb !== 'api') return tool0(verb, args);
    asks.push(args);
    return {openvr: false, openxr: false, openxr_built_in: args.xr === '1' && /Flatout\.exe$/.test(args.path)};
  };
  const path = join(temp, 'games', 'flatout4');
  put(path, {'Flatout.exe': 'x'.repeat(60), 'CrashSender1403_x64.exe': 'x'.repeat(20), 'steam_api64.dll': 'x',
    'fmod64.dll': 'x', 'WIN32/PACLOG/CUSTOMPAC/VR_ENGINE.PACLOG': 'x'});
  const rec = await runInstall({source: 'folder', state: 'running', detail: {path}}, {k: 'steam:3844750', n: 'FlatOut 4: Total Insanity VR', t: 'openvr', i: {}}, () => {});
  expect('415: native OpenXR from the built-in loader', rec.method === 'openxr' && rec.exe === 'Flatout.exe');
  expect('415: nothing of ours beside it', !has(path, 'openvr_api.dll') && !has(path, 'openxr_loader.dll') && !has(path, 'opencomposite.ini'));
  expect('415: asked with xr=1', asks.some(a => a.xr === '1'));
  const none = join(temp, 'games', 'noxr');
  put(none, {'Game.exe': 'x'});
  let error = '';
  try { await runInstall({source: 'folder', state: 'running', detail: {path: none}}, {k: 'steam:8', n: 'Flat', t: 'openxr', i: {}}, () => {}); } catch (e) { error = e.message; }
  expect('no built-in loader: still no VR files', /no openxr_loader\.dll was found/.test(error));
  globalThis.__gvTool = tool0;
}

// Titanfall 2's shape (Ghost-VR issue 27)
{
  const tool0 = globalThis.__gvTool;
  const made = [];
  globalThis.__gvTool = async (verb, args) => {
    if (verb !== 'vpkpatch') return tool0(verb, args);
    made.push(args);
    put(args.out, {'mods/Fall/vpk/made_dir.vpk': 'made', 'mods/Fall/made.nut': 'made'});
    return {files: 2, bytes: 8};
  };
  let refused = '';
  try { await install(20, {'Fall.exe': 'exe', 'bin/x64_retail/client.dll': 'x', 'vpk/frenchclient_frontend.bsp.pak000_dir.vpk': 'x', 'vpk/englishclient_frontend.bsp.pak000_dir.vpk': 'x'}); } catch (e) { refused = e.message; }
  expect('EA: a copy that isn’t signed in is refused, and says what to do', /sign in to EA/.test(refused) && /Playden/.test(refused));
  expect('EA: refused before anything is put in', !has(join(temp, 'games', '20'), 'FALLVR') && !made.length);
  put(join(temp, 'games', '20'), {'.playden-publisher-stage': JSON.stringify({version: 1, placed: {'wintrust.dll': 'a', 'EACore.ini': 'b'}, credential: 'pdea.token'}), 'pdea.token': 'secret'});
  const {path, record} = await install(20);
  expect('one archive into several folders', text(join(path, 'FALLVR/mods/Fall/mod.json')) === 'mod' && has(path, 'FALLVR/mods/Fall/deep/a.nut') && has(path, 'FALLVR/NOTICE')
    && text(join(path, 'FALLVR/plugins/Fall.dll')) === 'plugin' && has(path, 'FALLVR/tools/steam_api64.dll') && text(join(path, 'bin/x64_retail/wsock32.dll')) === 'loader');
  expect('nothing else of it', !has(path, 'FALLVR/README.md') && !has(path, 'README.md') && !has(path, 'bin/x64_retail/other.dll') && !has(path, 'FALLVR/manifest.json'));
  expect('the made files, from the game’s own', made.length === 1 && made[0].game === path && /patches$/.test(made[0].patches) && text(join(path, 'FALLVR/mods/Fall/vpk/made_dir.vpk')) === 'made' && has(path, 'FALLVR/mods/Fall/made.nut'));
  expect('downloaded once', asked.filter(url => url.endsWith('Fall.zip')).length === 1);
  expect('the publisher’s DLL is loaded too', record.publisher_overrides === 'wintrust=n,b' && record.overrides === 'wsock32=n,b');
  expect('the start arguments file', text(join(path, 'args.txt')) === '-windowed\n');
  const again = await install(20);
  expect('a second install knows its own files', !again.record.files.some(file => file.path === 'FALLVR/plugins/Fall.dll' && file.original));
  await restoreFolder(path, again.record);
  expect('Remove takes the mod out and leaves the sign-in', !has(path, 'FALLVR/plugins/Fall.dll') && !has(path, 'bin/x64_retail/wsock32.dll') && text(join(path, 'pdea.token')) === 'secret' && has(path, '.playden-publisher-stage'));
  globalThis.__gvTool = tool0;

  const {playdenCopy, publisherOverrides, archiveLocale} = await import(url('publisher.mjs'));
  expect('Playden’s copy is found, an unsigned one isn’t', playdenCopy('Fall.exe', [join(temp, 'none'), join(temp, 'games')]) === path && playdenCopy('Pick_Steam.exe', [join(temp, 'games')]) === null);
  expect('32-bit and an override already there', publisherOverrides(['winhttp.dll']) === 'winhttp=n,b' && publisherOverrides(['x64/WinTrust.dll', 'winhttp.dll'], 'winhttp,dinput8=n,b') === 'wintrust=n,b' && publisherOverrides(null) === '');
  expect('the copy’s language', archiveLocale(path) === 'fr_FR' && archiveLocale(join(temp, 'none')) === null);
}

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `mods: ${failed} FAILED` : 'mods: all passed');
process.exit(failed ? 1 : 0);
