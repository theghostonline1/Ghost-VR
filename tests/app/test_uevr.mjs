// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The UEVR install step on node's file system: which build and profile it fetches for a game, and what
// ends up beside the game. Downloads and unpacking are stand-ins that make each zip's known contents.
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync,
  writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {basename, dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-uevr-'));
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
const BUILD = {'UEVRBackend.dll': 'x', 'UEVRBackend.pdb': 'x', 'openvr_api.dll': 'x', 'openxr_loader.dll': 'loader', 'LuaVR.dll': 'x'};
const ZIPS = {
  'uevr.zip': BUILD,
  'Racer-Win64-Shipping.zip': {'config.txt': 'racer', 'scripts/cockpit.lua': 'lua'},
  'Nested-Win64-Shipping.zip': {'Nested-Win64-Shipping/cameras.txt': 'nested'},
  'NotAProfile.zip': {'readme.md': 'hello'},
  'uevr-loader.zip': {'version.dll': 'loader'},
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
const PACKS = {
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
writeFileSync(join(stubs, 'tiles.mjs'), "export const OPENVR_0911 = /(^|\\/)OpenVRv0\\.9\\.11(\\/|$)/i; export const is32Bit = async path => { try { return (await globalThis.__gvTool('api', {path})).machine === 0x14c; } catch { return false; } }; export const writeUevrScripts = () => 0, uevrDpadOnce = () => false, unityVrArg = () => '', hmdArgFor = (method, args) => args, publishTile = async () => 'FAKE79009', removeTile = async () => {};");
writeFileSync(join(stubs, 'launchfile.mjs'), "export const cleanArgs = text => String(text ?? '').replace(/[\\u0000-\\u001f\\u007f]+/g, ' ').replace(/ {2,}/g, ' ').trim().slice(0, 500);");
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = async (...a) => (globalThis.__gvBootTool ? globalThis.__gvBootTool(...a) : ({}));');
writeFileSync(join(stubs, 'entry.mjs'), 'export const gameData = () => ({});');
writeFileSync(join(stubs, 'steam.mjs'), 'export const downloadApp = async () => {}, steamState = () => ({signedIn: false}), ownsApp = () => true, verifiedOwned = async () => globalThis.__gvOwned ?? null;');
writeFileSync(join(stubs, 'mods.mjs'), text(join(source, 'mods.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;').replace("import RECIPES from './modrecipes.json';", 'const RECIPES = {};'));
// The real uevr.js, with its JSON as the test's (the app's bundler resolves the bare import).
writeFileSync(join(stubs, 'uevr.mjs'), text(join(source, 'uevr.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;')
  .replace("import PACKS from './uevrpacks.json';", `const PACKS = ${JSON.stringify(PACKS)};`));
writeFileSync(join(stubs, 'install.mjs'), text(join(source, 'install.js'))
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./tiles.js'", `'${url('tiles.mjs')}'`)
  .replace("'./launchfile.js'", `'${url('launchfile.mjs')}'`)
  .replace("'./engine.js'", `'${url('engine.mjs')}'`)
  .replace("'./entry.js'", `'${url('entry.mjs')}'`)
  .replace("'./steam.js'", `'${url('steam.mjs')}'`)
  .replace("'./uevr.js'", `'${url('uevr.mjs')}'`)
  .replace("'./mods.js'", `'${url('mods.mjs')}'`)
  .replace("'./detect.js'", `'${pathToFileURL(join(source, 'detect.js')).href}'`)
  .replace("'./realvr.js'", `'${pathToFileURL(join(source, 'realvr.js')).href}'`));
const {runInstall, restoreFolder, shippingUnder, catalogLaunch} = await import(url('install.mjs'));

const BIN = 'Racer/Binaries/Win64';
const install = async (id, source_ = 'folder') => {
  const path = join(temp, 'games', String(id));
  if (!existsSync(path)) put(path, {[`${BIN}/Racer-Win64-Shipping.exe`]: 'exe', 'Engine/x': 'x'});
  asked.length = 0;
  const job = {source: source_, state: 'running', detail: {path}};
  const record = await runInstall(job, {k: `steam:${id}`, n: 'Racer', t: 'uevr', i: {}}, () => {});
  return {path, record, home: join(path, BIN)};
};

// A pack with its own build, both pinned to a release.
let {path, record, home} = await install(1);
expect('the program is the Shipping one', record.exe === `${BIN}/Racer-Win64-Shipping.exe` && record.method === 'uevr');
expect('profile asked for at its tag', asked.some(u => u.endsWith('/repos/someone/racer/releases/tags/v2')));
expect('build asked for at its tag', asked.some(u => u.endsWith('/repos/fork/UEVR/releases/tags/racerfix')));
expect('no nightly for a pack with a build', !asked.some(u => u.includes('UEVR-nightly')));
expect('version is the build', record.version === 'racerfix');
expect('profile beside the program', text(join(home, 'uevr-profile/config.txt')) === 'racer' && existsSync(join(home, 'uevr-profile/scripts/cockpit.lua')));
expect('build in uevr/, no OpenVR, no symbols', existsSync(join(home, 'uevr/UEVRBackend.dll')) && !existsSync(join(home, 'uevr/openvr_api.dll')) && !existsSync(join(home, 'uevr/UEVRBackend.pdb')));
expect('loader and OpenXR beside the program', existsSync(join(home, 'version.dll')) && existsSync(join(home, 'openxr_loader.dll')));
expect('no stage left', !existsSync(join(path, '.ghostvr-stage')));
writeFileSync(join(home, 'uevr-profile/config.txt'), 'edited');
({record} = await install(1));
expect('a second install fetches nothing', asked.length === 0);
expect('and leaves the profile', text(join(home, 'uevr-profile/config.txt')) === 'edited');
expect('the second record still lists it', record.files.some(file => file.path === `${BIN}/uevr-profile`));
await install(1, 'vr');
expect('Reinstall VR fetches the profile again', text(join(home, 'uevr-profile/config.txt')) === 'racer');
restoreFolder(path);
expect('removal takes profile and parts', !existsSync(join(home, 'uevr-profile')) && !existsSync(join(home, 'uevr')) && !existsSync(join(home, 'version.dll')));
expect('removal keeps the game', existsSync(join(home, 'Racer-Win64-Shipping.exe')));

// A profile from uevr-profiles.com, a zip of one folder, on the nightly.
({home} = await install(2));
expect('archive from the profile site', asked.some(u => u === 'https://firebasestorage.googleapis.com/v0/b/uevrprofiles.appspot.com/o/profiles%2FNested-Win64-Shipping.zip?alt=media'));
expect('its one folder is opened', text(join(home, 'uevr-profile/cameras.txt')) === 'nested');
expect('no pack build means the nightly', asked.some(u => u.endsWith('/repos/praydog/UEVR-nightly/releases/latest')));

// Report 130: the player picked Unreal's small launcher; a tile can't start a second program, so its
// Shipping program goes instead.
{
  const path = join(temp, 'games', 'stub');
  put(path, {'Subside/game/Subside.exe': 'stub', 'Subside/game/Subside/Binaries/Win64/Subside-Win64-Shipping.exe': 'exe',
    'Subside/game/Engine/x': 'x'});
  const job = {source: 'folder', state: 'running', detail: {path, exe: 'Subside/game/Subside.exe'}};
  const rec = await runInstall(job, {k: 'steam:7', n: 'Subside', t: 'uevr', i: {}}, () => {});
  expect('a picked Unreal launcher becomes its Shipping program', rec.exe === 'Subside/game/Subside/Binaries/Win64/Subside-Win64-Shipping.exe' &&
    rec.picked_exe === rec.exe);
  expect('a picked Shipping program stays', shippingUnder('a/B-Win64-Shipping.exe', ['a/B-Win64-Shipping.exe']) === null);
  expect('a picked program with no Shipping under it stays', shippingUnder('Tool/tool.exe', ['Game/Binaries/Win64/G-Win64-Shipping.exe']) === null);
  // Chorus 482/517: the root bootstrap carries the Shipping name of the program it starts
  const chorus = ['Chorus-Win64-Shipping.exe', 'SpacePrototype/Binaries/Win64/Chorus-Win64-Shipping.exe'];
  expect('a Shipping-named bootstrap: the same-named program in Binaries', shippingUnder('Chorus-Win64-Shipping.exe', chorus) === chorus[1]);
  expect('the program in Binaries stays', shippingUnder(chorus[1], chorus) === null);
  // Ziggy's Cosmic Adventures 546: ZiggyGame.exe starts Ziggy/Binaries/Win64/ZiggyGame.exe, not the Shipping program beside it
  const ziggy = ['Ziggy/Binaries/Win64/ZiggyGame-Win64-Shipping.exe', 'Ziggy/Binaries/Win64/ZiggyGame.exe'];
  expect('546: a bootstrap starts the program of its own name', shippingUnder('ZiggyGame.exe', ziggy) === ziggy[1]);
  expect('130: no program of its name: the Shipping one', shippingUnder('Subside.exe', ['Subside/Binaries/Win64/Subside-Win64-Shipping.exe']) === 'Subside/Binaries/Win64/Subside-Win64-Shipping.exe');
  // Ziggy 553/559: the bootstrap's own RCDATA says ZiggyGame-Win64-Shipping.exe and its arguments: that one, with them
  const zpath = join(temp, 'games', 'ziggy');
  put(zpath, {'ZiggyGame.exe': 'boot', 'Ziggy/Binaries/Win64/ZiggyGame.exe': 'dev', 'Ziggy/Binaries/Win64/ZiggyGame-Win64-Shipping.exe': 'exe',
    'Engine/Binaries/ThirdParty/OpenVR/OpenVRv1_5_17/Win64/openvr_api.dll': 'dll', 'Ziggy/Content/Paks/Ziggy-Windows.pak': 'pak'});
  globalThis.__gvBootTool = async (verb, {path}) => (path.endsWith('/ZiggyGame.exe') && !path.includes('/Binaries/')
    ? {boot_exe: 'Ziggy/Binaries/Win64/ZiggyGame-Win64-Shipping.exe', boot_args: 'Ziggy'} : {});
  const zrec = await runInstall({source: 'folder', state: 'running', detail: {path: zpath}}, {k: 'steam:8', n: "Ziggy's Cosmic Adventures", t: 'uevr', i: {}}, () => {});
  expect('553: the program Unreal\'s bootstrap names, with its arguments first', zrec.exe === 'Ziggy/Binaries/Win64/ZiggyGame-Win64-Shipping.exe' &&
    zrec.args.startsWith('Ziggy') && /ZiggyGame-Win64-Shipping/.test(zrec.boot || ''));
  globalThis.__gvBootTool = async () => ({});
  const zplain = await runInstall({source: 'folder', state: 'running', detail: {path: zpath}}, {k: 'steam:8', n: "Ziggy's Cosmic Adventures", t: 'uevr', i: {}}, () => {});
  expect('a bootstrap with no resource: the rule by name as before', zplain.exe === 'Ziggy/Binaries/Win64/ZiggyGame.exe' && !zplain.boot);
  globalThis.__gvBootTool = null;
  expect('a Shipping program with another under it stays', shippingUnder('X-Win64-Shipping.exe', ['X-Win64-Shipping.exe', 'Y/Binaries/Win64/Y-Win64-Shipping.exe']) === null);
}

// Roboquest VR 41: a native OpenXR game whose record already says openxr still listed UEVR's loader, uevr/ and
// openxr_loader.dll from an earlier install; UEVR started over the game's own VR. A reinstall takes them back.
{
  const path = join(temp, 'games', 'roboquest');
  const bin = 'game/RoboquestVR/Binaries/Win64';
  put(path, {[`${bin}/RoboQuest-Win64-Shipping.exe`]: 'exe', 'game/Engine/Binaries/ThirdParty/OpenXR/win64/openxr_loader.dll': 'native',
    [`${bin}/version.dll`]: 'uevr loader', [`${bin}/openxr_loader.dll`]: 'uevr openxr', [`${bin}/uevr/UEVRBackend.dll`]: 'x'});
  writeFileSync(join(path, 'ghostvr.json'), JSON.stringify({key: 'steam:2', method: 'openxr', exe: `${bin}/RoboQuest-Win64-Shipping.exe`,
    version: 'nightly-01143', files: [{path: `${bin}/uevr`, original: false}, {path: `${bin}/version.dll`, original: false},
      {path: `${bin}/openxr_loader.dll`, original: false}]}));
  const job = {source: 'folder', state: 'running', detail: {path}};
  const rec = await runInstall(job, {k: 'steam:1286680', n: 'Roboquest VR', t: 'openxr', i: {}}, () => {});
  expect('Roboquest: native OpenXR', rec.method === 'openxr');
  expect('Roboquest: UEVR\'s leftovers taken back', !existsSync(join(path, bin, 'version.dll')) && !existsSync(join(path, bin, 'uevr'))
    && !existsSync(join(path, bin, 'openxr_loader.dll')) && existsSync(join(path, 'game/Engine/Binaries/ThirdParty/OpenXR/win64/openxr_loader.dll')));
  expect('Roboquest: the record lists none of them, no UEVR version', !rec.files.some(file => /version\.dll|uevr|openxr_loader/.test(file.path)) && !rec.version);
  expect('Roboquest: the game stays', existsSync(join(path, bin, 'RoboQuest-Win64-Shipping.exe')));
  // Discord suggestion 1572174627155873842: a picked shortcut's arguments are the record's, kept through a reinstall
  const picked = await runInstall({source: 'folder', state: 'running', detail: {path, exe: `${bin}/RoboQuest-Win64-Shipping.exe`, args: ' -dx11 \n -windowed '}},
    {k: 'steam:1286680', n: 'Roboquest VR', t: 'openxr', i: {}}, () => {});
  expect('a shortcut\'s arguments: the record\'s own, apart from Ghost VR\'s', picked.custom_args === '-dx11 -windowed' && !/-dx11/.test(picked.args || ''));
  const again = await runInstall({source: 'folder', state: 'running', detail: {path}}, {k: 'steam:1286680', n: 'Roboquest VR', t: 'openxr', i: {}}, () => {});
  expect('a reinstall keeps them, as it keeps the pick', again.custom_args === '-dx11 -windowed' && again.picked_exe === `${bin}/RoboQuest-Win64-Shipping.exe`);
}

// POOLS 565: Steam's VR entry "POOLS.exe VR_enabled" is the flat build, which starts POOLSVR/POOLS.exe as a second program
// and quits ("NativeExeLauncher.LaunchExe failed for path: ...\POOLSVR\POOLS.exe"): the VR build goes, Steam's VR arguments kept.
{
  const path = join(temp, 'games', 'pools');
  const unity = dir => ({[`${dir}POOLS.exe`]: 'exe', [`${dir}UnityPlayer.dll`]: 'u', [`${dir}POOLS_Data/Plugins/x86_64/openxr_loader.dll`]: 'xr',
    [`${dir}POOLS_Data/Plugins/x86_64/steam_api64.dll`]: 's', [`${dir}POOLS_Data/UnitySubsystems/UnityOpenXR/UnitySubsystemsManifest.json`]: '{}'});
  put(path, {...unity(''), ...unity('POOLSVR/'), 'RunMe.bat': 'x'});
  const game = {k: 'steam:2663530', n: 'POOLS', t: 'openxr', i: {}, l: ['POOLS.exe', 'VR_enabled']};
  const rec = await runInstall({source: 'folder', state: 'running', detail: {path}}, game, () => {});
  expect('565: the VR build in POOLSVR/, not the flat one that starts it', rec.exe === 'POOLSVR/POOLS.exe' && rec.method === 'openxr');
  expect('565: Steam\'s VR arguments kept, Steam emulator beside the VR build', /(^|\s)VR_enabled(\s|$)/.test(rec.args || '')
    && rec.steam_dir === 'POOLSVR/POOLS_Data/Plugins/x86_64');
  const picked = await runInstall({source: 'folder', state: 'running', detail: {path, exe: 'POOLS.exe'}}, game, () => {});
  expect('565: the player\'s own pick of the flat program stays', picked.exe === 'POOLS.exe');
  const plain = join(temp, 'games', 'pools-copy');
  put(plain, {...unity(''), ...unity('Backup/')});
  const kept = await runInstall({source: 'folder', state: 'running', detail: {path: plain}}, {...game, k: 'steam:9'}, () => {});
  expect('a second copy in a folder not marked VR: the top one stays', kept.exe === 'POOLS.exe');
}

// No pack at all.
({home} = await install(3));
const onlyOurs = folder => existsSync(folder) && readdirSync(folder).join() === 'user_script.txt';
expect('no community profile for a game with none (only our settings)', onlyOurs(join(home, 'uevr-profile')) && existsSync(join(home, 'uevr/UEVRBackend.dll')));

// A zip that isn't a profile, and a download that fails: the game still installs.
({home} = await install(4));
expect('a zip with no profile in it is left out (only our settings)', onlyOurs(join(home, 'uevr-profile')) && existsSync(join(home, 'uevr/UEVRBackend.dll')));
expect('and noted', globalThis.__gvNotes.some(note => note.includes('steam:4')));
expect('no stage left by it', !existsSync(join(temp, 'games/4/.ghostvr-stage')));
({home} = await install(5));
expect('a failed profile download costs only the profile', existsSync(join(home, 'uevr/UEVRBackend.dll')) && globalThis.__gvNotes.some(note => note.includes('steam:5')));

// Highest settings for every Unreal game: our block first in user_script.txt, the profile's own after.
expect('user_script.txt made where no profile has one', text(join(home, 'uevr-profile/user_script.txt')).startsWith('# Ghost VR: highest settings\nsg.ViewDistanceQuality 3'));
const {withTopSettings, withoutTopSettings, UEVR_TOP_SETTINGS} = await import(url('uevr.mjs'));
const theirs = 'r.SomeProfileFix 1\n';
const merged = withTopSettings(theirs);
expect('profile lines kept after ours', merged.endsWith(theirs) && merged.startsWith(UEVR_TOP_SETTINGS[0]));
expect('our block not repeated', withTopSettings(merged) === merged);
// 487: the game's own graphics (the game page's switch): our block out, the profile's own lines kept, and back again
const own = withoutTopSettings(merged);
expect('487: the game\'s own graphics: no block of ours, theirs kept', !own.includes(UEVR_TOP_SETTINGS[1]) && own === withoutTopSettings(theirs) && own.trim() === theirs.trim());
expect('487: back to highest gives the same script as before', withTopSettings(own) === merged);

rmSync(temp, {recursive: true, force: true});
{
  const beast = join(temp, 'games', 'beast');
  put(beast, {'PaperBeast.exe': 'exe', 'PaperBeast_Data/x': 'x'});
  const game = {k: 'steam:1232570', l: ['PaperBeast.exe', '-store steam']};
  const got = catalogLaunch(game, beast, []);
  expect('catalog launch: Steam\'s VR entry for a folder of the player\'s own (Paper Beast, report 80)', got?.exe === 'PaperBeast.exe' && got.args === '-store steam');
  const deeper = catalogLaunch({l: ['Game/bin/Payday2.exe', '-vr']}, beast, [{path: 'copy/Game/bin/PAYDAY2.exe'}]);
  expect('catalog launch: the one program of that name when the folder sits higher', deeper?.exe === 'copy/Game/bin/PAYDAY2.exe' && deeper.args === '-vr');
  expect('catalog launch: none when two programs share the name', catalogLaunch({l: ['a.exe', '-vr']}, beast, [{path: 'x/a.exe'}, {path: 'y/a.exe'}]) === null);
  expect('catalog launch: none without catalog data', catalogLaunch({}, beast, []) === null);
}
console.log(failed ? `uevr: ${failed} FAILED` : 'uevr: all passed');
process.exit(failed ? 1 : 0);
