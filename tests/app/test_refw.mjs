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
import {remove} from './realremove.mjs';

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
  'refw-settings.zip': {'ps5vr_settings.lua': 'settings', 'gvr_window.dll': 'plugin'},
  'mfreadwrite.zip': {'MFReadWrite.dll': 'mf'},
  'REFramework.zip': {'dinput8.dll': 'refw', 'reframework_revision.txt': 'rev'},
  'VR.zip': {'openxr_loader.dll': 'loader', 'reframework/autorun/re2_vr.lua': 'lua'},
  // REFramework v1.5.9.1's build for RE7 before its ray-tracing update: one zip, VR in it (report 341)
  'RE7_TDB49.zip': {'dinput8.dll': 'refw49', 'reframework_revision.txt': 'rev49', 'openxr_loader.dll': 'loader49',
    'openvr_api.dll': 'valve', 'reframework/autorun/utility/RE7.lua': 'lua49'},
};
const asked = [];
globalThis.__gvData = join(temp, 'data');
globalThis.__gvNotes = [];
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
writeFileSync(join(stubs, 'tiles.mjs'), "export const OPENVR_0911 = /(^|\\/)OpenVRv0\\.9\\.11(\\/|$)/i; export const dotnetProgram = async () => null; export const is32Bit = async path => { try { return (await globalThis.__gvTool('api', {path})).machine === 0x14c; } catch { return false; } }; export const writeUevrScripts = () => 0, uevrDpadOnce = () => false, uevrFrameLagOnce = () => false, syncUevrProfile = async (...a) => globalThis.__gvSync?.(...a), unityVrArg = () => '', hmdArgFor = (method, args) => args, publishTile = async () => 'FAKE79009', removeTile = async () => {}, refreshQuestTile = () => [];");
writeFileSync(join(stubs, 'launchfile.mjs'), "export const cleanArgs = text => String(text ?? '').replace(/[\\u0000-\\u001f\\u007f]+/g, ' ').replace(/ {2,}/g, ' ').trim().slice(0, 500);");
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = async (verb, args) => (globalThis.__gvTool ? globalThis.__gvTool(verb, args) : {});');
writeFileSync(join(stubs, 'entry.mjs'), 'export const gameData = () => ({});');
writeFileSync(join(stubs, 'steam.mjs'), 'export const downloadApp = async () => {}, steamState = () => ({signedIn: Boolean(globalThis.__gvSignedIn)}), ownsApp = () => true, verifiedOwned = async () => globalThis.__gvOwned ?? null;');
writeFileSync(join(stubs, 'mods.mjs'), text(join(source, 'mods.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;').replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';").replace("import RECIPES from './modrecipes.json';", 'const RECIPES = {};'));
// The real uevr.js, with its JSON as the test's (the app's bundler resolves the bare import).
writeFileSync(join(stubs, 'uevr.mjs'), text(join(source, 'uevr.js')).replace("import {feedFix, liveFix} from './fixes.js';", 'const feedFix = () => undefined, liveFix = () => undefined;').replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';")
  .replace("import PACKS from './uevrpacks.json';", 'const PACKS = {};'));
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
const {runInstall, restoreFolder, recheckSteamStubs, recheckReframeworkBuilds, STUB_CHECK} = await import(url('install.mjs'));


const install = async (dir, exe, source_ = 'folder', ids = {}) => {
  const path = join(temp, 'games', dir);
  if (!existsSync(path)) put(path, {[exe]: 'exe', [`${dirname(exe)}/re_chunk_000.pak`.replace(/^\.\//, '')]: 'pak'});
  asked.length = 0;
  const job = {source: source_, state: 'running', detail: {path, exe, ...(source_ === 'steam' ? {appid: ids.steam} : {})}};
  const record = await runInstall(job, {k: 'steam:883710', n: 'Resident Evil 2', t: 'refw', i: ids}, () => {});
  return {path, record};
};

// A folder whose program is a level down: everything beside re2.exe, nothing at the folder's top.
let {path, record} = await install('re2', 'RESIDENT EVIL 2 DX12/re2.exe');
const home = join(path, 'RESIDENT EVIL 2 DX12');
expect('the method is REFramework', record.method === 'refw' && record.exe === 'RESIDENT EVIL 2 DX12/re2.exe');
expect('MFReadWrite.dll beside the program', existsSync(join(home, 'MFReadWrite.dll')));
expect('REFramework beside the program', existsSync(join(home, 'dinput8.dll')) && existsSync(join(home, 'reframework/autorun/re2_vr.lua')));
expect('the settings script in its autorun', existsSync(join(home, 'reframework/autorun/ps5vr_settings.lua')));
expect('w27: our plugin in its plugins, REFramework\'s menu in the headset', existsSync(join(home, 'reframework/plugins/gvr_window.dll'))
  && record.files.some(file => file.path === 'RESIDENT EVIL 2 DX12/reframework/plugins/gvr_window.dll'));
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

// Report 569: a PC setup from 2022 in the folder, an old REFramework (no revision file, stops while it reads today's
// RE3), its openvr_api.dll and VR Performance Toolkit as dxgi.dll. It counted as "REFramework is there", because the
// check came after the app had made the reframework folder itself.
{
  const dir = join(temp, 'games', 're3-pc');
  put(dir, {'re3.exe': 'exe', 're_chunk_000.pak': 'pak', 'dinput8.dll': 'refw2022', 'openvr_api.dll': 'valve', 'dxgi.dll': 'perfkit', 'vrperfkit.yml': 'upscaling:\n'});
  const {record: first} = await install('re3-pc', 're3.exe');
  expect('an old REFramework without a revision file is replaced', text(join(dir, 'dinput8.dll')) === 'refw' && existsSync(join(dir, 'openxr_loader.dll')) && first.version);
  expect('VR Performance Toolkit is set aside', !existsSync(join(dir, 'dxgi.dll')) && first.files.some(file => file.path === 'dxgi.dll' && file.original));
  const {record: second} = await install('re3-pc', 're3.exe');
  expect('a second install keeps ours and still knows the toolkit', !asked.some(u => u.includes('REFramework-nightly')) && text(join(dir, 'dinput8.dll')) === 'refw'
    && !existsSync(join(dir, 'dxgi.dll')) && second.files.some(file => file.path === 'dxgi.dll' && file.original) && second.files.some(file => file.path === 'dinput8.dll' && file.original));
  restoreFolder(dir);
  expect('removal puts the player\'s files back', text(join(dir, 'dinput8.dll')) === 'refw2022' && text(join(dir, 'dxgi.dll')) === 'perfkit' && text(join(dir, 'openvr_api.dll')) === 'valve');
  const own = join(temp, 'games', 're3-own');
  put(own, {'re3.exe': 'exe', 're_chunk_000.pak': 'pak', 'dinput8.dll': 'nightly', 'reframework_revision.txt': 'abc', 'openxr_loader.dll': 'theirs', 'openvr_api.dll': 'valve', 'dxgi.dll': 'reshade'});
  const {record: kept} = await install('re3-own', 're3.exe');
  expect('the player\'s own nightly with OpenXR stays, without openvr_api.dll', text(join(own, 'dinput8.dll')) === 'nightly' && !asked.some(u => u.includes('REFramework-nightly'))
    && !existsSync(join(own, 'openvr_api.dll')));
  expect('a dxgi.dll that isn\'t the toolkit stays', text(join(own, 'dxgi.dll')) === 'reshade' && !kept.files.some(file => file.path === 'dxgi.dll'));
}

// SteamStub: only an active stub (gv-tool api steamstub) on a copy downloaded with the player's own Steam
// account, whose stub names that same app, is unwrapped. RE2 as Steam ships it keeps .bind but starts at
// its own entry point (bind_section, runs without Steam): never touched.
const calls = [];
const stubbed = api => { calls.length = 0; globalThis.__gvTool = async (verb, args) => { calls.push(verb); return verb === 'api' ? api : verb === 'unbind' ? {stripped: true, appid: api.stub_appid, decrypted: true} : {}; }; };
const active = {steamstub: true, bind: true, stub: 'entry', stub_appid: 883710};
stubbed(active);
({record} = await install('re2-steam', 're2.exe', 'steam', {steam: 883710}));
expect('a Steam download whose stub names it is unwrapped', calls.includes('unbind') && record.unwrapped === true
  && record.files.some(file => file.path === 're2.exe' && file.original));
stubbed(active);
({record} = await install('re2-steam', 're2.exe', 'vr', {steam: 883710}));
expect('a reinstall of that download still counts as the download', calls.includes('unbind'));
stubbed(active);
({record} = await install('re2-folder', 're2.exe', 'folder', {steam: 883710}));
expect('a folder copy, not signed in to Steam, stays wrapped and is looked at again later', !calls.includes('unbind') && !record.unwrapped
  && record.steamstub === true && record.steamstub_app === 883710 && /not signed in/.test(record.wrapped_why) && record.stub_check === undefined);
globalThis.__gvSignedIn = true;
globalThis.__gvOwned = new Set([620980]);
stubbed(active);
({record} = await install('re2-folder2', 're2.exe', 'folder', {steam: 883710}));
expect('a folder copy of a game the account doesn\'t own stays wrapped', !calls.includes('unbind') && !record.unwrapped && /isn.t in the signed-in/.test(record.wrapped_why));
globalThis.__gvOwned = new Set([620980, 883710]);
stubbed(active);
({record} = await install('re2-folder3', 're2.exe', 'folder', {steam: 883710}));
expect('a folder copy of a game the account owns (Steam\'s own list) is unwrapped', calls.includes('unbind') && record.unwrapped === true);
globalThis.__gvOwned = null;
stubbed(active);
({record} = await install('re2-folder4', 're2.exe', 'folder', {steam: 883710}));
expect('Steam\'s list unreadable: stays wrapped, looked at again later', !calls.includes('unbind') && /couldn.t be read/.test(record.wrapped_why) && record.stub_check === undefined);
globalThis.__gvSignedIn = false;
stubbed({...active, stub_appid: 952060});
({record} = await install('re2-other', 're2.exe', 'steam', {steam: 883710}));
expect('a stub naming another app stays wrapped', !calls.includes('unbind') && !record.unwrapped);
stubbed({...active, stub: 'tls'});
({record} = await install('re2-tls', 're2.exe', 'steam', {steam: 883710}));
expect('the TLS form goes to unbind, which declines it', calls.includes('unbind'));
stubbed({steamstub: false, bind: true, stub: 'none', stub_appid: 0});
({record} = await install('re2-shipped', 're2.exe', 'steam', {steam: 883710}));
expect('.bind with its own entry point: not steamstub, not unwrapped, recorded apart', !calls.includes('unbind')
  && !record.steamstub && record.bind_section === true);
globalThis.__gvTool = null;

// The start-up check (recheckSteamStubs): records from before 1.0.1 are put right and wrapped copies that
// are the player's own are unwrapped, with no Reinstall VR press; a checked record isn't read again.
const games = join(globalThis.__gvData, 'games');
const tileRecord = (tile, rec) => { mkdirSync(join(games, tile), {recursive: true}); writeFileSync(join(games, tile, 'game.json'), JSON.stringify({...rec, tile})); };
const gameDir = name => { const dir = join(temp, 'rc', name); put(dir, {'game.exe': 'exe'}); writeFileSync(join(dir, 'ghostvr.json'), '{}'); return dir; };
const readTile = tile => JSON.parse(readFileSync(join(games, tile, 'game.json'), 'utf8'));
const apiFor = {};
const asked2 = [];
globalThis.__gvTool = async (verb, args) => { asked2.push(`${verb} ${args.path.split('/').slice(-2, -1)[0]}`);
  return verb === 'api' ? apiFor[args.path.split('/').slice(-2, -1)[0]] : verb === 'unbind' ? {stripped: true, appid: 418370, decrypted: true} : {}; };
const leftover = gameDir('leftover'), re7 = gameDir('re7dl'), folder = gameDir('bw'), done1 = gameDir('done');
apiFor.leftover = {steamstub: false, bind: true, stub: 'none', stub_appid: 0};
apiFor.re7dl = {steamstub: true, bind: true, stub: 'entry', stub_appid: 418370};
apiFor.bw = {steamstub: true, bind: true, stub: 'entry', stub_appid: 823500};
apiFor.done = {steamstub: false, bind: false};
tileRecord('FAKE79100', {key: 'steam:883710', dir: leftover, exe: 'game.exe', method: 'refw', source: 'steam', steamstub: true, files: []});
tileRecord('FAKE79101', {key: 'steam:418370', dir: re7, exe: 'game.exe', method: 'refw', source: 'steam', steamstub: true, files: [{path: 'dinput8.dll'}]});
tileRecord('FAKE79102', {key: 'steam:823500', dir: folder, exe: 'game.exe', method: 'openvr', source: 'folder', steamstub: true, files: []});
tileRecord('FAKE79103', {key: 'steam:1', dir: done1, exe: 'game.exe', method: 'openvr', source: 'folder', stub_check: STUB_CHECK, files: []});
let changedTiles = await recheckSteamStubs();
let t0 = readTile('FAKE79100'), t1 = readTile('FAKE79101'), t2 = readTile('FAKE79102');
expect('start-up check: a .bind leftover is no longer called wrapped', !t0.steamstub && t0.bind_section === true && t0.stub_check === STUB_CHECK && t0.tile === 'FAKE79100');
expect('start-up check: a Steam download that is wrapped is unwrapped, its original kept for Remove', t1.unwrapped === true && !t1.steamstub
  && t1.files.some(file => file.path === 'game.exe' && file.original) && t1.files.some(file => file.path === 'dinput8.dll'));
expect('start-up check: the game folder\'s own record follows', JSON.parse(readFileSync(join(re7, 'ghostvr.json'), 'utf8')).unwrapped === true);
expect('start-up check: a folder copy, signed out, stays wrapped and keeps no level', t2.steamstub === true && t2.stub_check === undefined && /not signed in/.test(t2.wrapped_why));
expect('start-up check: a game checked at this level is not read again', !asked2.some(line => line.endsWith(' done')) && !changedTiles.includes('FAKE79103'));
globalThis.__gvSignedIn = true;
globalThis.__gvOwned = new Set([823500]);
asked2.length = 0;
changedTiles = await recheckSteamStubs();
t2 = readTile('FAKE79102');
expect('start-up check after a sign-in: the owned folder copy is unwrapped; settled ones are not read again',
  t2.unwrapped === true && !t2.steamstub && changedTiles.join() === 'FAKE79102' && !asked2.some(line => / (leftover|re7dl|done)$/.test(line)));
// Roboquest VR 41 at start: a native OpenXR record still listing UEVR's files gets them taken back, a checked level or not
const rq = gameDir('rq');
put(rq, {'Bin/version.dll': 'uevr loader', 'Bin/uevr/UEVRBackend.dll': 'x', 'Bin/openvr_api.dll': 'oc'});
apiFor.rq = {steamstub: false, bind: false};
tileRecord('FAKE79104', {key: 'steam:1286680', dir: rq, exe: 'game.exe', method: 'openxr', source: 'folder', stub_check: STUB_CHECK, version: 'nightly-01143',
  files: [{path: 'Bin/version.dll', original: false}, {path: 'Bin/uevr', original: false}]});
tileRecord('FAKE79105', {key: 'steam:2', dir: rq, exe: 'game.exe', method: 'openvr', source: 'folder', stub_check: STUB_CHECK,
  files: [{path: 'Bin/openvr_api.dll', original: false}]});
changedTiles = await recheckSteamStubs();
const t4 = readTile('FAKE79104');
expect('start-up: UEVR leftovers beside a native OpenXR game taken back', changedTiles.includes('FAKE79104') && !existsSync(join(rq, 'Bin/version.dll'))
  && !existsSync(join(rq, 'Bin/uevr')) && !t4.files.length && !t4.version);
expect('start-up: OpenComposite\'s own file beside an OpenVR game stays', existsSync(join(rq, 'Bin/openvr_api.dll')) && !changedTiles.includes('FAKE79105'));
globalThis.__gvSignedIn = false;
globalThis.__gvOwned = null;
globalThis.__gvTool = null;

// Report 341: RE7 before its ray-tracing update. REFramework's log says "TDB Version: 49" and the nightly's
// universal build crashes; the stable release's RE7_TDB49.zip goes in instead, at install and at start.
const tdbLog = (version, failed = true) => `[2026-11-17 22:45:51.409] [REFramework] [info] [VM::update_pointers] TDB Version: ${version}\n${
  failed ? '[2026-11-17 22:45:51.573] [REFramework] [info] [VM::update_pointers] Unable to find invoke table.\n' : ''}`;
let old;
({path: old} = await install('re7-old', 're7.exe'));
expect('a first install with no REFramework log yet: the nightly', text(join(old, 'dinput8.dll')) === 'refw');
writeFileSync(join(old, 're2_framework_log.txt'), tdbLog(49));
({record} = await install('re7-old', 're7.exe', 'vr'));
expect('Reinstall VR after a run that logged TDB 49: the stable RE7_TDB49 build', text(join(old, 'dinput8.dll')) === 'refw49'
  && text(join(old, 'openxr_loader.dll')) === 'loader49' && existsSync(join(old, 'reframework/autorun/utility/RE7.lua'))
  && /^REFramework-latest RE7_TDB49\.zip$/.test(record.version) && !asked.some(u => u.includes('REFramework-nightly')));
expect('its Valve openvr_api.dll stays out (REFramework would try OpenVR)', !existsSync(join(old, 'openvr_api.dll')));
// At start, with no Reinstall VR press: a nightly record whose log says 49 is moved over; one on 70 stays;
// a TDB49 record whose game was updated (log says 70) goes back to the nightly.
const rf = name => { const dir = join(temp, 'rf', name); put(dir, {'re7.exe': 'exe', 'dinput8.dll': 'refw', 'reframework_revision.txt': 'rev'}); return dir; };
const rf49 = rf('rf49'), rf70 = rf('rf70'), rfBack = rf('rfback');
writeFileSync(join(rf49, 're2_framework_log.txt'), tdbLog(49));
writeFileSync(join(rf70, 're2_framework_log.txt'), tdbLog(70, false));
writeFileSync(join(rfBack, 're2_framework_log.txt'), tdbLog(70, false));
// An older copy the nightly runs fine: left alone, and GitHub isn't asked
const rfFine = rf('rffine');
writeFileSync(join(rfFine, 're2_framework_log.txt'), tdbLog(49, false));
const refwFiles = [{path: 'dinput8.dll', original: false}, {path: 'reframework_revision.txt', original: false}];
tileRecord('FAKE79113', {key: 'steam:418370', dir: rfFine, exe: 're7.exe', method: 'refw', source: 'folder', version: 'nightly-01441-49c21b2', files: refwFiles});
tileRecord('FAKE79110', {key: 'steam:418370', dir: rf49, exe: 're7.exe', method: 'refw', source: 'folder', version: 'nightly-01441-49c21b2', files: refwFiles});
tileRecord('FAKE79111', {key: 'steam:418370', dir: rf70, exe: 're7.exe', method: 'refw', source: 'folder', version: 'nightly-01441-49c21b2', files: refwFiles});
tileRecord('FAKE79112', {key: 'steam:418370', dir: rfBack, exe: 're7.exe', method: 'refw', source: 'folder', version: 'v1.5.9.1 RE7_TDB49.zip', files: refwFiles});
asked.length = 0;
changedTiles = await recheckReframeworkBuilds();
const r49 = readTile('FAKE79110');
expect('start-up: an older copy the nightly runs is left alone', text(join(rfFine, 'dinput8.dll')) === 'refw' && !changedTiles.includes('FAKE79113'));
expect('start-up: a nightly record whose log says TDB 49 gets RE7_TDB49', text(join(rf49, 'dinput8.dll')) === 'refw49' && /RE7_TDB49\.zip$/.test(r49.version)
  && changedTiles.includes('FAKE79110') && r49.tile === 'FAKE79110');
expect('start-up: its file list has each file once', new Set(r49.files.map(file => file.path)).size === r49.files.length
  && r49.files.some(file => file.path === 'openxr_loader.dll'));
expect('start-up: a game on the current database keeps the nightly', text(join(rf70, 'dinput8.dll')) === 'refw' && !changedTiles.includes('FAKE79111'));
expect('start-up: a TDB49 record whose game now says 70 goes back to the nightly', text(join(rfBack, 'dinput8.dll')) === 'refw'
  && /^REFramework-nightly-latest$/.test(readTile('FAKE79112').version) && changedTiles.includes('FAKE79112'));
writeFileSync(join(rf49, 're2_framework_log.txt'), tdbLog(49, false)); // the TDB49 build runs: no failure line now
asked.length = 0;
changedTiles = await recheckReframeworkBuilds();
expect('start-up: nothing changes the second time, and games that work ask GitHub nothing', !changedTiles.length && !asked.length);
({record} = await install('re7-old', 're7.exe', 'vr'));
expect('Reinstall VR of a copy on the TDB49 build keeps that build', text(join(old, 'dinput8.dll')) === 'refw49' && /RE7_TDB49\.zip$/.test(record.version));

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `test_refw: ${failed} FAILED` : 'test_refw: all ok');
process.exit(failed ? 1 : 0);
