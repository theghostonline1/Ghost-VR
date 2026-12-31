// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The UEVR install step on node's file system: which build and profile it fetches for a game, and what
// ends up beside the game. Downloads and unpacking are stand-ins that make each zip's known contents.
import {cpSync, chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync,
  writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {basename, dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {remove} from './realremove.mjs';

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
  // a maker's own profile and its next version, with a file from someone else's release
  'Maker-1.zip': {'config.txt': 'VR_A=1', 'scripts/one.lua': '1'}, 'Maker-2.zip': {'config.txt': 'VR_A=2', 'scripts/two.lua': '2'}, 'Extra.zip': {'pack/scripts/extra.lua': 'x', 'pack/readme.md': 'r', 'other.txt': 'o'},
  'uevr-loader.zip': {'version.dll': 'loader'},
  // Ace Combat 7 (12-16): the files of keton's profile, strayer's fixes and Kosnag's mod as their releases hold them
  'Ace7Game.zip': {'config.txt': 'VR_2DScreenMode=false\nVR_LoadBlueprintCode=false\n', 'cameras.txt': 'c', 'ace_combat_plugin.ini': 'i', 'imgui.ini': 'i', 'plugins/ace_combat_plugin.dll': 'keton'},
  'ac7-uevr-fixes-0.1.0-rc.1.zip': {'ac7-uevr-fixes-LICENSE.txt': 'MIT', 'ac7-uevr-fixes-THIRD_PARTY.md': 't', 'plugins/AC7_DesktopView.dll': 'd',
    'plugins/AC7_OpaqueMenus.dll': 'o', 'scripts/DesktopViewPanel.lua': 'l', 'scripts/GunSight.lua': 'gun', 'scripts/IntroBanner.lua': 'l',
    'scripts/OpaqueMenusPanel.lua': 'l', 'scripts/RadioSubtitles.lua': 'l', 'scripts/TgtpIndicator.lua': 'l', 'scripts/ThirdPerson.lua': 'third'},
  'uevr-scripts.zip': {'502500/GhostVR_AC7.lua': 'ours'},
  // Hogwarts Legacy (714): the maker's profile and the UEVR build that was beside it up to v2.0.9
  'HogwartsLegacy.zip': {'config.txt': 'hogwarts', 'scripts/wand.lua': 'w'}, 'UEVR.zip': BUILD,
  // from v2.1.0 the build is only in the maker's one-step launcher (its files as v2.1.1 holds them)
  'HogwartsLegacy_OneStepLauncher.zip': {'Launch Hogwarts Legacy VR.exe': 'x', 'README.txt': 'r', 'profile/config.txt': 'launcher',
    'uevr/LICENSE': 'l', 'uevr/LuaVR.dll': 'x', 'uevr/openvr_api.dll': 'x', 'uevr/openxr_loader.dll': 'loader', 'uevr/revision.txt': '4ee5c6b6',
    'uevr/UEVRBackend.dll': 'launcher build', 'uevr/UEVRPluginNullifier.dll': 'x'},
  // SN2_UEVR v1.0.3: the build in a folder of its own; a zip with no build in it
  'UEVR_SN2.zip': {'UEVR_SN2/UEVRBackend.dll': 'sn2 build', 'UEVR_SN2/UEVRBackend.pdb': 'x', 'UEVR_SN2/openvr_api.dll': 'x', 'UEVR_SN2/openxr_loader.dll': 'loader'},
  'NoBuild.zip': {'readme.md': 'x', 'docs/a.txt': 'x'},
};
// The real release-1.2c was read 12-16: its tweak file is the mod's own (not console variables) and optional, and its maker's
// UE4SS, UEVR and crash logs are in it.
const KOSNAG = {'Config/UEVR config.txt': '[/Game/Mods/UEVR_Compatibility_Mod_P/ModActor.ModActor_C]\r\nbUseVrSfxFilter=True #use\r\n', 'Config/open Engine.ini.bat': 'b',
  'Optional modules/~EnlargedUnguidedWeaponsCollission_P.pak': 'big', 'Optional modules/~SmallTargetContainer_P.pak': 'small',
  'Profiles/Standard/Ace7Game.zip': 'STANDARD', "Profiles/Keton's patch/Ace7Game.zip": 'KETON', 'UE4SS/dwmapi.dll': 'proxy',
  'UE4SS/ue4ss/UE4SS.dll': 'ue4ss', 'UE4SS/ue4ss/UE4SS-settings.ini': '[Debug]\r\nConsoleEnabled = 1\r\nGuiConsoleEnabled = 1\r\nGuiConsoleVisible = 1\r\n',
  'UE4SS/ue4ss/UE4SS.log': 'Loading mod: PM_KINDLE', 'UE4SS/._dwmapi.dll': 'mac',
  'UE4SS/ue4ss/Mods/BPModLoaderMod/Scripts/main.lua': 'bp', 'UE4SS/ue4ss/Mods/mods.txt': 'BPModLoaderMod : 1', 'UEVR_Compatibility_Mod_P.pak': 'pak', 'readme_en.html': 'r'};
const STANDARD = {'config.txt': 'Frontend_RequestedRuntime=openvr_api.dll\r\nVR_HorizontalProjectionOverride=0\r\nVR_LoadBlueprintCode=true\r\nVR_VerticalProjectionOverride=0\r\n',
  'scripts/kosnag.lua': 'k', 'user_script.txt': 'r.Profile 1\n', 'log.txt': 'his', 'crash.dmp': 'his'};
const COCKPIT_CONFIG = 'Frontend_RequestedRuntime=openvr_api.dll\r\nVR_HorizontalProjectionOverride=1\r\nVR_LoadBlueprintCode=true\r\nVR_VerticalProjectionOverride=1\r\n';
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
  const body = existsSync(sources[0]) ? readFileSync(sources[0], 'utf8') : '';
  put(destination, body === 'STANDARD' ? STANDARD : body === 'KOSNAG' ? KOSNAG : ZIPS[basename(sources[0])] || {});
})};
globalThis.__gvDownloads = {enqueue: ({url, destination}) => task(() => {
  asked.push(url);
  if (url.includes('Missing')) throw new Error('HTTP 404');
  mkdirSync(dirname(destination), {recursive: true});
  writeFileSync(destination, 'zip');
})};
// A repo with releases of its own, newest first, as GitHub lists them: [tag, files, 'pre' | 'draft']
const LISTED = {};
const listed = (repo, [tag, names, kind]) => ({tag_name: tag, draft: kind === 'draft', prerelease: kind === 'pre',
  assets: names.map(name => ({name, size: 3, browser_download_url: `https://github.com/${repo}/releases/download/${tag}/${name}`}))});
globalThis.__gvHttp = {request: async url => {
  asked.push(url);
  const repo = /repos\/(.+?)\/releases/.exec(url)[1];
  const tag = /tags\/(.+)$/.exec(url)?.[1] || `${repo.split('/')[1]}-latest`;
  if (globalThis.__gvNoRelease?.includes(repo)) return {ok: false, status: 503};
  if (LISTED[repo]) {
    const all = LISTED[repo].map(item => listed(repo, item));
    if (/\?per_page=\d+$/.test(url)) return {ok: true, json: async () => all};
    const one = url.endsWith('/latest') ? all.find(item => !item.draft && !item.prerelease) : all.find(item => item.tag_name === tag);
    return one ? {ok: true, json: async () => one} : {ok: false, status: 404};
  }
  const names = [...Object.keys(ZIPS), 'Missing.zip'];
  return {ok: true, json: async () => ({tag_name: tag,
    assets: names.map(name => ({name, size: 3, browser_download_url: `https://github.com/${repo}/${tag}/${name}`}))})};
}};
const PACKS = {
  'steam:1': {profile: {repo: 'someone/racer', tag: 'v2', asset: 'Racer-Win64-Shipping.zip'}, backend: {repo: 'fork/UEVR', tag: 'racerfix', asset: 'uevr.zip'}},
  'steam:2': {archive: 'Nested-Win64-Shipping.zip'},
  'steam:4': {profile: {repo: 'someone/bad', asset: 'NotAProfile.zip'}},
  'steam:5': {profile: {repo: 'someone/gone', asset: 'Missing.zip'}},
  // the app's own entry: what a player of Hogwarts Legacy gets (714)
  'steam:990080': JSON.parse(text(join(source, 'uevrpacks.json')))['steam:990080'],
  // 714's entry in 1.4.10: the build from UEVR.zip
  'steam:93': {profile: {repo: 'jbusfield/HL_UEVR', asset: 'HogwartsLegacy.zip'}, backend: {repo: 'jbusfield/HL_UEVR', asset: 'UEVR.zip'}},
  'steam:94': {profile: {repo: 'someone/racer', tag: 'v2', asset: 'Racer-Win64-Shipping.zip'}, backend: {repo: 'old/sn2', tag: 'v1.0.3', asset: 'UEVR_SN2.zip'}},
  'steam:95': {profile: {repo: 'someone/racer', tag: 'v2', asset: 'Racer-Win64-Shipping.zip'}, backend: {repo: 'some/nobuild', tag: 'v1', asset: 'NoBuild.zip'}},
  'steam:91': {profile: {repo: 'someone/racer', tag: 'v2', asset: 'Racer-Win64-Shipping.zip'}, backend: {repo: 'maker/stopped', asset: 'UEVR.zip'}},
  'steam:92': {profile: {repo: 'someone/racer', tag: 'v2', asset: 'Racer-Win64-Shipping.zip'}, backend: {repo: 'maker/pinned', tag: 'v3', asset: 'UEVR.zip'}},
  // the app's own entry, so this is what a player gets
  'steam:502500': JSON.parse(text(join(source, 'uevrpacks.json')))['steam:502500'],
};

const stubs = join(temp, 'stubs');
mkdirSync(stubs);
const url = name => pathToFileURL(join(stubs, name)).href;
writeFileSync(join(stubs, 'core.mjs'), `export const FileSystem = globalThis.__gvFs, Archives = globalThis.__gvArchives,
  Downloads = globalThis.__gvDownloads, Http = globalThis.__gvHttp, Platform = {OS: 'test'};`);
writeFileSync(join(stubs, 'state.mjs'), 'export const DATA_DIR = globalThis.__gvData, note = text => globalThis.__gvNotes.push(text);');
writeFileSync(join(stubs, 'tiles.mjs'), "export const OPENVR_0911 = /(^|\\/)OpenVRv0\\.9\\.11(\\/|$)/i; export const dotnetProgram = async (dir, exe) => (globalThis.__gvDotnet ? Boolean(globalThis.__gvDotnet(exe)) : null); export const is32Bit = async path => { try { return (await globalThis.__gvTool('api', {path})).machine === 0x14c; } catch { return false; } }; export const writeUevrScripts = () => 0, uevrDpadOnce = () => false, uevrFrameLagOnce = () => false, syncUevrProfile = async (...a) => globalThis.__gvSync?.(...a), unityVrArg = () => '', hmdArgFor = (method, args) => args, publishTile = async () => 'FAKE79009', removeTile = async () => {}, refreshQuestTile = () => [];");
writeFileSync(join(stubs, 'launchfile.mjs'), "export const cleanArgs = text => String(text ?? '').replace(/[\\u0000-\\u001f\\u007f]+/g, ' ').replace(/ {2,}/g, ' ').trim().slice(0, 500);");
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = async (...a) => (globalThis.__gvBootTool ? globalThis.__gvBootTool(...a) : ({}));');
writeFileSync(join(stubs, 'entry.mjs'), 'export const gameData = () => ({});');
writeFileSync(join(stubs, 'steam.mjs'), 'export const downloadApp = async () => {}, steamState = () => ({signedIn: false}), ownsApp = () => true, verifiedOwned = async () => globalThis.__gvOwned ?? null;');
writeFileSync(join(stubs, 'mods.mjs'), text(join(source, 'mods.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;').replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';").replace("import RECIPES from './modrecipes.json';", 'const RECIPES = {};'));
// The real uevr.js, with its JSON as the test's (the app's bundler resolves the bare import).
writeFileSync(join(stubs, 'uevr.mjs'), text(join(source, 'uevr.js')).replace("import {feedFix, liveFix} from './fixes.js';", 'const feedFix = (name, key) => globalThis.__gvFeed?.[key], liveFix = () => undefined;').replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';")
  .replace("import PACKS from './uevrpacks.json';", `const PACKS = ${JSON.stringify(PACKS)};`));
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
const {runInstall, restoreFolder, shippingUnder, catalogLaunch} = await import(url('install.mjs'));
const {uevrSetupLines, uevrSetupBehind} = await import(url('uevr.mjs'));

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
  // Crisol: Theater of Idols 684: the player picked Unreal 5's prerequisites installer, and the tile started it ("fatal
  // error") instead of the game: a program that only comes with the game is never the pick, Ghost VR chooses, also on a
  // reinstall that would keep the old pick
  const cpath = join(temp, 'games', 'crisol');
  const prereq = 'Engine/Extras/Redist/en-us/UEPrereqSetup_x64.exe', ship = 'CRToiPrototype/Binaries/Win64/CRToiPrototype-Win64-Shipping.exe';
  put(cpath, {'CrisolTheaterOfIdols.exe': 'boot', [prereq]: 'setup', [ship]: 'exe', 'CRToiPrototype/Content/Paks/CRToiPrototype-Windows.pak': 'pak',
    'Engine/Binaries/ThirdParty/Steamworks/Steamv157/Win64/steam_api64.dll': 'dll'});
  const crisol = {k: 'steam:1790930', n: 'Crisol: Theater of Idols', t: 'uevr', i: {}};
  const crec = await runInstall({source: 'folder', state: 'running', detail: {path: cpath, exe: prereq}}, crisol, () => {});
  expect('684: a picked prerequisites installer is dropped, the game\'s Shipping program starts', crec.exe === ship && !crec.picked_exe);
  writeFileSync(join(cpath, 'ghostvr.json'), JSON.stringify({key: crisol.k, method: 'uevr', exe: prereq, picked_exe: prereq, files: []}));
  const cagain = await runInstall({source: 'folder', state: 'running', detail: {path: cpath}}, crisol, () => {});
  expect('684: and a reinstall of a tile made with it starts the game', cagain.exe === ship && !cagain.picked_exe);
}
// VRChat 705: Steam's entry launch.exe is a .NET program, which stopped at "Wine Mono is not installed"; the Unity
// player detection finds starts instead. Not over the player's own pick of it, and a native entry stays.
{
  const vpath = join(temp, 'games', 'vrchat');
  put(vpath, {'launch.exe': 'net', 'VRChat.exe': 'unity', 'start_protected_game.exe': 'eac', 'UnityCrashHandler64.exe': 'crash',
    'VRChat_Data/globalgamemanagers': 'g', 'VRChat_Data/Plugins/x86_64/steam_api64.dll': 'dll', 'VRChat_Data/Plugins/x86_64/openvr_api.dll': 'valve', 'EasyAntiCheat/Settings.json': '{}'});
  const vrchat = {k: 'steam:438100', n: 'VRChat', t: 'openvr', i: {}, l: ['launch.exe', '']};
  globalThis.__gvDotnet = exe => exe === 'launch.exe';
  // 705's app.log:277, "fs.rename .ghostvr-stage/openvr_api.dll -> VRChat_Data/Plugins/x86_64/openvr_api.dll: No such file or
  // directory": OpenComposite's zip gave no openvr_api.dll. The error now says so, and the game's DLL there stays.
  const lost = await runInstall({source: 'folder', state: 'running', detail: {path: vpath}}, vrchat, () => {}).then(() => '', error => String(error?.message || error));
  expect('705: a staged file that isn\'t there is named, with what was unpacked', lost.includes("openvr_api.dll isn't in what was unpacked for VRChat_Data/Plugins/x86_64/openvr_api.dll (nothing came out)"));
  expect('705: and the game\'s own DLL is still in its folder', text(join(vpath, 'VRChat_Data/Plugins/x86_64/openvr_api.dll')) === 'valve');
  rmSync(join(vpath, '.ghostvr-stage'), {recursive: true, force: true});
  ZIPS['opencomposite.zip'] = {'openvr_api.dll': 'oc'};
  const before = globalThis.__gvNotes.length;
  const vrec = await runInstall({source: 'folder', state: 'running', detail: {path: vpath}}, vrchat, () => {});
  expect('705: a .NET Steam entry gives way to the game\'s own program', vrec.exe === 'VRChat.exe' && !vrec.picked_exe);
  expect('705: and says so', globalThis.__gvNotes.slice(before).some(text => text.includes('launch.exe is a .NET program') && text.includes('VRChat.exe instead')));
  writeFileSync(join(vpath, 'ghostvr.json'), JSON.stringify({key: vrchat.k, method: 'openvr', exe: 'launch.exe', picked_exe: 'launch.exe', files: []}));
  const vpicked = await runInstall({source: 'folder', state: 'running', detail: {path: vpath}}, vrchat, () => {});
  expect('705: the player\'s own pick of it stays', vpicked.exe === 'launch.exe');
  rmSync(join(vpath, 'ghostvr.json'));
  globalThis.__gvDotnet = () => false;
  const vnative = await runInstall({source: 'folder', state: 'running', detail: {path: vpath}}, vrchat, () => {});
  expect('705: a native entry stays', vnative.exe === 'launch.exe');
  expect('705: OpenComposite in its plugin folder, the game\'s own kept', text(join(vpath, 'VRChat_Data/Plugins/x86_64/openvr_api.dll')) === 'oc'
    && text(join(vpath, 'VRChat_Data/Plugins/x86_64/openvr_api.dll.ghostvr-orig')) === 'valve');
  globalThis.__gvDotnet = null;
  delete ZIPS['opencomposite.zip'];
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

// Ace Combat 7 in first person (12-16): the profile, the fixes and our script go in by themselves; Kosnag's cockpit
// mod from the player's download, all of it.
{
  const game = {k: 'steam:502500', n: 'ACE COMBAT 7: SKIES UNKNOWN', t: 'uevr', i: {}};
  const path = join(temp, 'games', 'ac7');
  const profile = join(path, 'uevr-profile');
  // an Unreal game with its program at the top, its folders spelled as Steam has them
  put(path, {'Ace7Game.exe': 'exe', 'Game/Content/Paks/pakchunk0-WindowsNoEditor.pak': 'p', 'Game/Content/Paks/~mods/mine_P.pak': 'mine', 'Engine/x': 'x'});
  const synced = [];
  globalThis.__gvSync = async (tile, record) => { synced.push([tile, record.uevr?.own || null]); };
  const go = async source_ => {
    asked.length = 0;
    return runInstall({source: source_, state: 'running', detail: {path}}, game, () => {});
  };
  const paks = rel => join(path, 'Game/Content/Paks', rel);
  const has = rel => existsSync(join(profile, rel));
  let rec = await go('folder');
  expect('AC7: the program at the top, by UEVR', rec.exe === 'Ace7Game.exe' && rec.method === 'uevr');
  expect('AC7: keton\'s profile and plugin at their version', has('config.txt') && has('plugins/ace_combat_plugin.dll')
    && asked.some(u => u.endsWith('/repos/keton/ace-combat-uevr/releases/tags/v0.2.0')));
  expect('AC7: the UEVR build the fixes were tested on', rec.version === 'nightly-01143-4ee5c6b6162dee2291fc75f9dfc57667f6d45a2d');
  expect('AC7: our first-person script', text(join(profile, 'scripts/GhostVR_AC7.lua')) === 'ours');
  expect('AC7: gun sight, bunker buster, intro banner, readable menus, the licence', ['scripts/GunSight.lua', 'scripts/TgtpIndicator.lua',
    'scripts/IntroBanner.lua', 'scripts/OpaqueMenusPanel.lua', 'plugins/AC7_OpaqueMenus.dll', 'ac7-uevr-fixes-LICENSE.txt'].every(has));
  expect('AC7: not the parts for the cockpit mod, nor the desktop picture', !['scripts/ThirdPerson.lua', 'scripts/RadioSubtitles.lua',
    'plugins/AC7_DesktopView.dll', 'scripts/DesktopViewPanel.lua'].some(has));
  expect('AC7: the record: complete, no cockpit mod, no DLL override', rec.uevr.rev === 'first-person-1' && !rec.uevr.own && !rec.uevr.missing.length && !rec.overrides);
  expect('AC7: highest settings still first', text(join(profile, 'user_script.txt')).startsWith('# Ghost VR: highest settings'));
  expect('AC7: nothing of the cockpit mod', !existsSync(join(path, 'dwmapi.dll')) && !existsSync(paks('~LogicMods')));
  await go('folder');
  expect('AC7: a second install fetches nothing', asked.length === 0 && synced.length === 2);

  // an install of 1.0.24: keton's profile only, no rev in its record
  const recordFile = join(path, 'ghostvr.json');
  const older = JSON.parse(text(recordFile));
  delete older.uevr;
  writeFileSync(recordFile, JSON.stringify(older));
  rmSync(join(profile, 'scripts'), {recursive: true});
  rec = await go('folder');
  expect('AC7: an older install gets the new setup', rec.uevr?.rev === 'first-person-1' && has('scripts/GhostVR_AC7.lua') && has('scripts/GunSight.lua'));

  // strayer's release out of reach: the cockpit still comes, and the record says what is missing
  globalThis.__gvNoRelease = ['strayer/ac7-uevr-fixes'];
  rec = await go('vr');
  expect('AC7: one download missing: the rest is in, and said', rec.uevr.missing.join() === 'strayer/ac7-uevr-fixes' && has('scripts/GhostVR_AC7.lua')
    && has('plugins/ace_combat_plugin.dll') && !has('scripts/GunSight.lua'));
  globalThis.__gvNoRelease = null;

  // Kosnag's download, as Nexus names it, in mods/; an older one beside it
  const mods = join(globalThis.__gvData, 'mods');
  const download = 'UEVR Compatibility Mod 2387 release-1.2c 2026-07-07T15-44Z QejIcGIPc.zip';
  put(mods, {'UEVR Compatibility Mod-2387-indev-7-3-1714836084.zip': 'OLD', [download]: 'KOSNAG', 'Other mod.zip': 'x'});
  rec = await go('vr');
  expect('AC7 cockpits: UE4SS beside the program, the pak and the small boxes where its readme says', text(join(path, 'dwmapi.dll')) === 'proxy'
    && text(join(path, 'ue4ss/UE4SS.dll')) === 'ue4ss' && existsSync(join(path, 'ue4ss/Mods/BPModLoaderMod/Scripts/main.lua'))
    && text(paks('~LogicMods/UEVR_Compatibility_Mod_P.pak')) === 'pak' && text(paks('~mods/~SmallTargetContainer_P.pak')) === 'small' && existsSync(paks('LogicMods')));
  expect('AC7 cockpits: not the larger hit boxes', !existsSync(paks('~mods/~EnlargedUnguidedWeaponsCollission_P.pak')));
  expect('AC7 cockpits: its own profile, without keton\'s plugin', text(join(profile, 'config.txt')) === COCKPIT_CONFIG && has('scripts/kosnag.lua') && !has('plugins/ace_combat_plugin.dll'));
  expect('AC7 cockpits: none of its maker\'s logs, which a report would carry as the player\'s', !has('log.txt') && !has('crash.dmp') && text(join(path, 'ue4ss/UE4SS.log')) === '');
  expect('AC7 cockpits: not a Mac\'s ._ files from a USB drive', !existsSync(join(path, '._dwmapi.dll')));
  expect('AC7 cockpits: the views and radio subtitles made for it, and the rest', ['scripts/ThirdPerson.lua', 'scripts/RadioSubtitles.lua', 'scripts/GunSight.lua',
    'scripts/GhostVR_AC7.lua', 'plugins/AC7_OpaqueMenus.dll'].every(has));
  const script = text(join(profile, 'user_script.txt'));
  expect('AC7 cockpits: the profile\'s own commands stay, its optional tweak file isn\'t taken for commands', /r\.Profile 1\n$/.test(script)
    && script.startsWith('# Ghost VR: highest settings') && !/bUseVrSfxFilter/.test(script));
  expect('AC7 cockpits: no UE4SS window', /ConsoleEnabled = 0\r\nGuiConsoleEnabled = 0\r\nGuiConsoleVisible = 0\r\n/.test(text(join(path, 'ue4ss/UE4SS-settings.ini'))));
  expect('AC7 cockpits: the record and the override that loads UE4SS', rec.uevr.own === 'UEVR Compatibility Mod' && rec.overrides === 'dwmapi=n,b' && !rec.uevr.own_error);
  expect('AC7 cockpits: the profile says whose it is', text(join(profile, '.ghostvr-profile')) === 'UEVR Compatibility Mod\n');
  expect('AC7 cockpits: no stage left, the download kept', !existsSync(join(path, '.ghostvr-own')) && !existsSync(join(path, '.ghostvr-stage'))
    && existsSync(join(mods, download)));

  // what the game page says
  const pack = PACKS['steam:502500'];
  const lines = info => uevrSetupLines(pack, info).map(([line]) => line).join(' | ');
  expect('AC7 page: an older install is offered the new setup', uevrSetupBehind(pack, {method: 'uevr'}) && /^New for this game: You fly from the cockpit.*Press Update VR/.test(lines({method: 'uevr'})));
  expect('AC7 page: the cockpit mod in', !uevrSetupBehind(pack, rec) && /UEVR Compatibility Mod by Kosnag is in: PS VR cockpits/.test(lines(rec)));
  expect('AC7 page: how to add it, and a download that failed', /get UEVR Compatibility Mod by Kosnag from Nexus Mods, put it in \/data\/ghostvr\/mods or on a USB drive/
    .test(lines({method: 'uevr', uevr: {rev: pack.rev, missing: ['strayer/ac7-uevr-fixes']}})) && /Not all of it downloaded \(strayer/.test(lines({method: 'uevr', uevr: {rev: pack.rev, missing: ['strayer/ac7-uevr-fixes']}})));
  expect('AC7 page: nothing for a game without such a setup', !uevrSetupLines(PACKS['steam:2'], {method: 'uevr'}).length && !uevrSetupBehind(PACKS['steam:2'], {method: 'uevr'}));

  // the download gone (a USB drive unplugged): a reinstall keeps the mod and its profile
  rmSync(mods, {recursive: true});
  rec = await go('vr');
  expect('AC7 cockpits: a reinstall without the download keeps them', rec.uevr.own === 'UEVR Compatibility Mod' && rec.overrides === 'dwmapi=n,b'
    && text(join(profile, 'config.txt')) === COCKPIT_CONFIG && !has('plugins/ace_combat_plugin.dll') && has('scripts/ThirdPerson.lua')
    && rec.files.some(file => file.path === 'Game/Content/Paks/~LogicMods/UEVR_Compatibility_Mod_P.pak'));

  // removal: everything out, the player's own mod and the game stay
  restoreFolder(path);
  expect('AC7: removal takes all of it', !existsSync(join(path, 'dwmapi.dll')) && !existsSync(join(path, 'ue4ss')) && !existsSync(paks('~LogicMods/UEVR_Compatibility_Mod_P.pak'))
    && !existsSync(profile) && !existsSync(paks('~mods/~SmallTargetContainer_P.pak')));
  expect('AC7: removal keeps the game and the player\'s own pak', existsSync(join(path, 'Ace7Game.exe')) && text(paks('~mods/mine_P.pak')) === 'mine');

  // a download that isn't the mod: said, and the game still gets its first person
  rmSync(recordFile, {force: true});
  put(mods, {'UEVR_Compatibility_Mod_broken.zip': 'x'});
  rec = await go('folder');
  expect('AC7: a wrong download is named, the cockpit comes all the same', /UEVR_Compatibility_Mod_broken\.zip has no UEVR_Compatibility_Mod_P\.pak/.test(rec.uevr.own_error || '')
    && !rec.uevr.own && has('scripts/GhostVR_AC7.lua') && has('plugins/ace_combat_plugin.dll') && !existsSync(join(path, 'dwmapi.dll')));
  rmSync(mods, {recursive: true});

  // the mod put in by hand, as its readme says: its DLL is let in, keton's plugin left out
  put(path, {'dwmapi.dll': 'by hand', 'Game/Content/Paks/~LogicMods/UEVR_Compatibility_Mod_P.pak': 'by hand'});
  rec = await go('vr');
  expect('AC7: the mod put in by hand is seen', rec.uevr.own === 'UEVR Compatibility Mod' && rec.overrides === 'dwmapi=n,b'
    && !has('plugins/ace_combat_plugin.dll') && has('scripts/ThirdPerson.lua') && !rec.files.some(file => /dwmapi|LogicMods/.test(file.path)));
  expect('AC7: and the HUD can follow the head', /^VR_LoadBlueprintCode=true$/m.test(text(join(profile, 'config.txt'))));

  // Safari unpacks a download by itself: the folder, as it was
  restoreFolder(path);
  rmSync(recordFile, {force: true});
  rmSync(paks('~LogicMods'), {recursive: true, force: true});
  rmSync(join(path, 'dwmapi.dll'), {force: true});
  put(join(mods, download.replace(/\.zip$/, '')), KOSNAG);
  const bootTool = globalThis.__gvBootTool;
  globalThis.__gvBootTool = async (op, {from, to}) => (op === 'copy' ? cpSync(from, to, {recursive: true}) : {});
  rec = await go('folder');
  globalThis.__gvBootTool = bootTool;
  expect('AC7 cockpits: from the unpacked folder too, which stays', rec.uevr.own === 'UEVR Compatibility Mod' && !rec.uevr.own_error && text(join(profile, 'config.txt')) === COCKPIT_CONFIG
    && text(paks('~LogicMods/UEVR_Compatibility_Mod_P.pak')) === 'pak' && text(join(mods, download.replace(/\.zip$/, ''), 'UE4SS/ue4ss/UE4SS.log')) === 'Loading mod: PM_KINDLE');
  rmSync(mods, {recursive: true});
  globalThis.__gvSync = null;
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

// Hogwarts Legacy 714 (1.4.10): 'job folder steam:990080: jbusfield/HL_UEVR v2.1.1 has no UEVR.zip'. The maker's releases as
// GitHub lists them (read 12-24): from v2.1.0 the build is inside HogwartsLegacy_OneStepLauncher.zip, v2.0.9 down still have UEVR.zip.
LISTED['jbusfield/HL_UEVR'] = [['v2.1.1', ['HogwartsLegacy.zip', 'HogwartsLegacy_OneStepLauncher.zip']],
  ['v2.1.0', ['HogwartsLegacy.zip', 'HogwartsLegacy_OneStepLauncher.zip']], ['v2.0.9', ['HogwartsLegacy.zip', 'UEVR.zip']],
  ['v2.0.8', ['HogwartsLegacy.zip', 'UEVR.zip']]];
for (const [id, from, what] of [[93, 'v2.0.9/UEVR.zip', "1.4.10's entry: the build from v2.0.9, the newest release with UEVR.zip"],
  [990080, 'v2.1.1/HogwartsLegacy_OneStepLauncher.zip', "the app's entry: the build from the launcher's uevr/ in v2.1.1, as the maker ships it"]]) {
  const before = globalThis.__gvNotes.length;
  let got, error;
  try { got = await install(id); } catch (caught) { error = caught; }
  const said = globalThis.__gvNotes.slice(before);
  expect(`714 (${id}): Hogwarts Legacy installs (${error?.message || 'ok'})`, !error && got?.record?.method === 'uevr');
  expect(`714 (${id}): its profile from the newest release, v2.1.1`, !error && text(join(got.home, 'uevr-profile/config.txt')) === 'hogwarts'
    && asked.some(u => u.endsWith('/jbusfield/HL_UEVR/releases/download/v2.1.1/HogwartsLegacy.zip')));
  expect(`714 (${id}): ${what}`, !error && asked.some(u => u.endsWith(`/jbusfield/HL_UEVR/releases/download/${from}`)) && got.record.version === from.split('/')[0]
    && existsSync(join(got.home, 'uevr/UEVRBackend.dll')) && existsSync(join(got.home, 'uevr/LuaVR.dll')) && !existsSync(join(got.home, 'uevr/openvr_api.dll'))
    && existsSync(join(got.home, 'openxr_loader.dll')) && existsSync(join(got.home, 'version.dll')));
  if (id === 93) {
    expect('714: its releases looked through once', asked.filter(u => u.endsWith('/repos/jbusfield/HL_UEVR/releases?per_page=30')).length === 1);
    expect('714: and the log says which', said.includes("release jbusfield/HL_UEVR: v2.1.1 has no UEVR.zip, so v2.0.9's, the newest release with it"));
  } else {
    expect('714: the launcher\'s build alone in uevr/, none of its profile or program', !error && text(join(got.home, 'uevr/UEVRBackend.dll')) === 'launcher build'
      && !existsSync(join(got.home, 'uevr/uevr')) && !existsSync(join(got.home, 'uevr/profile')) && !existsSync(join(got.home, 'uevr/Launch Hogwarts Legacy VR.exe'))
      && text(join(got.home, 'uevr-profile/config.txt')) === 'hogwarts' && !existsSync(join(got.path, '.ghostvr-uevr')) && !existsSync(join(got.path, '.ghostvr-stage')));
    expect('714: no other release asked for', !asked.some(u => u.includes('/releases?per_page=')));
    if (got) restoreFolder(got.path);
    expect('714: Remove takes the build and the loaders', got && !existsSync(join(got.home, 'uevr')) && !existsSync(join(got.home, 'openxr_loader.dll')));
  }
}
{
  let got, failure;
  try { got = await install(94); } catch (caught) { failure = caught; }
  expect(`a build in a folder of its zip (UEVR_SN2/) is laid at uevr/ (${failure?.message || 'ok'})`, !failure && text(join(got.home, 'uevr/UEVRBackend.dll')) === 'sn2 build'
    && !existsSync(join(got.home, 'uevr/UEVR_SN2')) && !existsSync(join(got.home, 'uevr/UEVRBackend.pdb')) && existsSync(join(got.home, 'openxr_loader.dll')));
  let error;
  try { await install(95); } catch (caught) { error = caught; }
  expect('a zip with no build: says so, leaves no uevr/', error?.message === 'NoBuild.zip (v1) has no UEVRBackend.dll, the UEVR build' && !existsSync(join(temp, 'games/95', BIN, 'uevr')));
}
// A pre-release or a draft with the file is passed over; none left with it, or a pinned tag without it, stops as before.
LISTED['maker/stopped'] = [['v4', ['Other.zip']], ['v4-rc', ['UEVR.zip'], 'pre'], ['v3-draft', ['UEVR.zip'], 'draft'], ['v3', ['UEVR.zip']]];
LISTED['maker/pinned'] = [['v4', ['UEVR.zip']], ['v3', ['Other.zip']]];
{
  let got;
  try { got = await install(91); } catch {}
  expect('a pre-release and a draft with the file are passed over', asked.some(u => u.endsWith('/maker/stopped/releases/download/v3/UEVR.zip')) && got?.record.version === 'v3');
  LISTED['maker/stopped'] = [['v4', ['Other.zip']], ['v4-rc', ['UEVR.zip'], 'pre']];
  rmSync(join(temp, 'games', '91'), {recursive: true, force: true});
  let error;
  try { await install(91); } catch (caught) { error = caught; }
  expect('no release left with it: says so', error?.message === 'maker/stopped v4 has no UEVR.zip, nor has any of its last 30 releases');
  error = null;
  try { await install(92); } catch (caught) { error = caught; }
  expect('a pinned tag without it: no other release', error?.message === 'maker/pinned v3 has no UEVR.zip' && !asked.some(u => u.includes('maker/pinned/releases?')));
}

// Highest settings for every Unreal game: our block first in user_script.txt, the profile's own after.
expect('user_script.txt made where no profile has one', text(join(home, 'uevr-profile/user_script.txt')).startsWith('# Ghost VR: highest settings\nsg.ViewDistanceQuality 3'));
const {withTopSettings, withoutTopSettings, UEVR_TOP_SETTINGS} = await import(url('uevr.mjs'));
// live fixes against the app's own data: a copy from before a setup doesn't hide it, a newer one is taken
{
  writeFileSync(join(stubs, 'uevr-live.mjs'), text(join(source, 'uevr.js')).replace("import {feedFix, liveFix} from './fixes.js';", 'const feedFix = () => undefined, liveFix = (name, key) => globalThis.__gvLive[key];')
    .replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';").replace("import PACKS from './uevrpacks.json';", `const PACKS = ${JSON.stringify(PACKS)};`));
  const {uevrPack} = await import(url('uevr-live.mjs'));
  const ac7 = PACKS['steam:502500'];
  globalThis.__gvLive = {'steam:502500': {profile: ac7.profile}, 'steam:2': {archive: 'Newer.zip'}, 'steam:99': {archive: 'Added.zip'}};
  expect('live fixes from before the AC7 setup: the app\'s own', uevrPack({k: 'steam:502500'}).rev === ac7.rev);
  expect('live fixes: still over the app\'s data, and for new games', uevrPack({k: 'steam:2'}).archive === 'Newer.zip' && uevrPack({k: 'steam:99'}).archive === 'Added.zip');
  const newer = {...ac7, rev: 'first-person-2'};
  globalThis.__gvLive = {'steam:502500': newer};
  expect('live fixes: a later setup reaches players without an app update', uevrPack({k: 'steam:502500'}) === newer);
  globalThis.__gvLive = {};
  expect('no live fixes: the app\'s data', uevrPack({k: 'steam:502500'}).rev === ac7.rev && uevrPack({k: 'steam:98'}) === null);
}
// A maker's own profile from the community list (1.1): a version, extra files, its next release, and the app's own again
{
  const synced = [];
  globalThis.__gvSync = async (tile, record, last) => { synced.push({rev: record.uevr?.rev, last}); };
  const pack = (n, extra) => ({profile: {repo: 'maker/racer', tag: `v${n}`, asset: `Maker-${n}.zip`, sha256: String(n).repeat(64)}, parts: [{repo: 'other/extra', tag: 'v1', asset: '^Extra\\.zip$', sha256: 'e'.repeat(64), ...extra}]});
  const go = async source_ => { const job = await install('feed', source_); return {rec: job.record, dir: join(job.home, 'uevr-profile')}; };
  globalThis.__gvFeed = {'steam:feed': pack(1, {from: 'pack', files: ['scripts']})};
  let {rec, dir} = await go('folder');
  expect('a maker’s profile and its extra file from a folder of a zip', text(join(dir, 'scripts/one.lua')) === '1' && text(join(dir, 'scripts/extra.lua')) === 'x' && !existsSync(join(dir, 'pack')) && !existsSync(join(dir, 'readme.md')));
  expect('the record has its version and files, the folder says whose it is', rec.uevr.rev && rec.uevr.files.includes('scripts/one.lua') && rec.uevr.files.includes('config.txt') && text(join(dir, '.ghostvr-profile')) === 'maker/racer\n');
  const first = rec.uevr.rev;
  globalThis.__gvFeed = {'steam:feed': pack(2, {from: 'pack', files: ['scripts']})};
  ({rec, dir} = await go('vr'));
  expect('its next release goes in, with what the last one said kept for the player’s copy', rec.uevr.rev !== first && text(join(dir, 'config.txt')) === 'VR_A=2' && !existsSync(join(dir, 'scripts/one.lua'))
    && synced.at(-1).last.config === 'VR_A=1' && synced.at(-1).last.files.includes('scripts/one.lua'));
  const second = rec.uevr.rev;
  globalThis.__gvNoRelease = ['maker/racer'];
  globalThis.__gvFeed = {'steam:feed': {...pack(1), parts: []}};
  ({rec, dir} = await go('vr'));
  expect('one that doesn’t download leaves the last one in, and it’s offered again', rec.uevr.rev === second && rec.uevr.missing.join() === 'maker/racer' && text(join(dir, 'config.txt')) === 'VR_A=2');
  globalThis.__gvNoRelease = null;
  globalThis.__gvFeed = null;
  PACKS['steam:feed'] = null;
  ({rec, dir} = await go('vr'));
  expect('back to the app’s own way: no version, and nothing of the maker’s left', !rec.uevr && rec.mod === undefined && !existsSync(join(dir, '.ghostvr-profile')) && !existsSync(join(dir, 'scripts')));
  globalThis.__gvSync = null;
}
{
  const {nextConfig} = await import(url('uevr.mjs'));
  const mine = 'Frontend_RequestedRuntime=openxr_loader.dll\nVR_AimMethod=2\nVR_WorldScale=1.000000\nVR_SnapTurn=true\nVR_DecoupledPitch=false\nVR_CameraUpOffset=5.000000\n';
  const next = nextConfig(mine, 'VR_AimMethod=1\nVR_WorldScale=1.0\nVR_CameraUpOffset=5\n', 'VR_AimMethod=3\nVR_WorldScale=1.2\nVR_DecoupledPitch=true\nVR_SnapTurn=false\n');
  expect('an update: the player’s aim and snap turn stay, what they never set follows, an option the maker dropped goes to UEVR’s own',
    next === 'Frontend_RequestedRuntime=openxr_loader.dll\nVR_AimMethod=2\nVR_WorldScale=1.2\nVR_SnapTurn=true\nVR_DecoupledPitch=true\nVR_CameraUpOffset=0\n');
  expect('nothing new, nothing written; what’s kept is left alone', nextConfig(mine, 'VR_WorldScale=1', 'VR_WorldScale=1') === mine && nextConfig(mine, 'VR_WorldScale=1', 'VR_WorldScale=2', ['VR_WorldScale']) === mine);
}
const theirs = 'r.SomeProfileFix 1\n';
const merged = withTopSettings(theirs);
expect('profile lines kept after ours', merged.endsWith(theirs) && merged.startsWith(UEVR_TOP_SETTINGS[0]));
expect('our block not repeated', withTopSettings(merged) === merged);
// 487: the game's own graphics (the game page's switch): our block out, the profile's own lines kept, and back again
const own = withoutTopSettings(merged);
expect('487: the game\'s own graphics: no block of ours, theirs kept', !own.includes(UEVR_TOP_SETTINGS[1]) && own === withoutTopSettings(theirs) && own.trim() === theirs.trim());
expect('487: back to highest gives the same script as before', withTopSettings(own) === merged);
// AI upscaling in the game (upscaling.js): its own DLSS, FSR or XeSS goes on, and leaves no trace when it's out again
const dlss = withTopSettings(merged, 'DLSS');
expect('AI upscaling: two thirds of each side and the game’s upscaler on, the rest as before', /^r\.ScreenPercentage 67$/m.test(dlss) && /^r\.NGX\.DLSS\.Enable 1$/m.test(dlss) && !/ScreenPercentage 100/.test(dlss)
  && UEVR_TOP_SETTINGS.filter(line => line !== 'r.ScreenPercentage 100').every(line => dlss.includes(line)) && dlss.startsWith(UEVR_TOP_SETTINGS[0]) && dlss.endsWith(withoutTopSettings(theirs)));
expect('out again: the same script as before', withTopSettings(dlss) === merged && withoutTopSettings(dlss) === own);
expect('another upscaler after it', /FidelityFX\.FSR3/.test(withTopSettings(dlss, 'FSR')) && !/NGX/.test(withTopSettings(dlss, 'FSR')) && /XeSS/.test(withTopSettings(dlss, 'XeSS')) && withTopSettings(theirs, 'nothing known') === merged);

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
