// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// R.E.A.L. VR: its installer read as data (realvr.js), detection with a build on the console, and the
// app's install step run for real on copies of the sample folders. samples/realvr-mod is a made-up
// installer in the shape of the mod's, not the mod. MOD=<an unpacked build> runs the same install
// against that build's own installer instead.
import {cpSync, existsSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync, writeFileSync,
  chmodSync, mkdirSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {realVrRules, realVrSection, matchRealVr} from '../../app/ghost-vr/src/data/realvr.js';
import {detectGame} from '../../app/ghost-vr/src/data/detect.js';
import {remove} from './realremove.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const samples = join(here, 'samples');
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-realvr-'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const list = path => readdirSync(path).map(name => {
  const info = statSync(join(path, name));
  return {name, isDirectory: info.isDirectory(), size: info.size};
});
const text = path => readFileSync(path, 'utf8');

// --- the installer as data -------------------------------------------------------------------
const script = text(join(samples, 'realvr-mod/RealConfig.bat'));
const rules = realVrRules(script);
expect('four game rules, none from other GOTOs', rules.map(rule => rule.key).join() === 'FLAT,TOY,SHADE,VK');
expect('a wildcard program', matchRealVr(rules, ['Toy-WinGDK-Shipping.exe'])?.exe === 'Toy-WinGDK-Shipping.exe');
expect('a two-file rule needs both', !matchRealVr(rules, ['Shade.exe']) && matchRealVr(rules, ['shade.exe', 'Shade.dll'])?.key === 'SHADE');
const flat = realVrSection(script, 'FLAT');
expect('own-name DLL becomes dxgi.dll; launcher, script and profile copies left out',
  JSON.stringify(flat.copies.map(copy => [copy.from, copy.to, copy.ifMissing])) ===
  JSON.stringify([['RealVR64.dll', 'dxgi.dll', null], ['FLAT/RealVR.ini', 'RealVR.ini', 'RealVR.ini']]));
expect('the folder the clean-up keeps', flat.folder === 'FLAT' && realVrSection(script, 'TOY').folder === 'TOY');
const shade = realVrSection(script, 'SHADE');
expect('XCOPY into the game folder', shade.copies.some(copy => copy.tree && copy.from === 'SHADE/reshade' && copy.to === ''));
expect('a game whose files go outside its folder is not set up', realVrSection(script, 'VK') === null);

// --- detection -------------------------------------------------------------------------------
const found = async (folder, hint, withRules = true) => detectGame(join(samples, folder), list, hint, null, withRules ? rules : null);
let result = await found('realvr-game', 'realvr');
expect('console build: the catalog type finds the game', result.method === 'realvr' && result.exe === 'Game/FlatGame.exe');
result = await found('realvr-game', null);
expect('console build: no catalog type, still found', result.method === 'realvr' && result.exe === 'Game/FlatGame.exe');
result = await found('realvr-game', 'realvr', false);
expect('no build, no mod files: not R.E.A.L. VR', result.method === null);
result = await found('realvr-toy', 'uevr');
expect('the catalog type still wins (UEVR)', result.method === 'uevr');
result = await found('realvr-toy', 'realvr');
expect('Unreal: the program the rule names', result.method === 'realvr' && result.exe === 'Toy/Binaries/Win64/Toy-Win64-Shipping.exe');

// --- the install step, on node's file system -------------------------------------------------
const task = work => ({done: Promise.resolve().then(work), cancel() {}, subscribe: () => () => {}});
const stubs = join(temp, 'stubs');
mkdirSync(stubs);
globalThis.__gvData = join(temp, 'data');
globalThis.__gvFs = {
  readDir: list,
  exists: existsSync,
  rename: renameSync,
  chmod: chmodSync,
  mkdir: (path, options) => mkdirSync(path, options),
  remove,
  removeTree: path => rmSync(path, {recursive: true, force: true}),
  readFile: text,
  writeFile: (path, body) => writeFileSync(path, body),
};
// OpenComposite's zip unpacks to a stand-in; gv-tool's copy is a recursive copy.
globalThis.__gvArchives = {extract: ({destination}) => task(() => {
  mkdirSync(destination, {recursive: true});
  writeFileSync(join(destination, 'openvr_api.dll'), 'opencomposite\n');
})};
globalThis.__gvTool = async (verb, args) => {
  if (verb !== 'copy') throw new Error(`no ${verb} here`);
  cpSync(args.from, args.to, {recursive: true});
  return {};
};
writeFileSync(join(stubs, 'core.mjs'), `export const FileSystem = globalThis.__gvFs, Archives = globalThis.__gvArchives,
  Downloads = {}, Http = {}, Platform = {OS: 'test'};`);
writeFileSync(join(stubs, 'state.mjs'), 'export const DATA_DIR = globalThis.__gvData, note = () => {};');
writeFileSync(join(stubs, 'mods.mjs'), text(join(source, 'mods.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;').replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';").replace("import RECIPES from './modrecipes.json';", 'const RECIPES = {};'));
writeFileSync(join(stubs, 'uevr.mjs'), text(join(source, 'uevr.js')).replace("import {feedFix, liveFix} from './fixes.js';", 'const feedFix = () => undefined, liveFix = () => undefined;').replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';")
  .replace("import PACKS from './uevrpacks.json';", 'const PACKS = {};'));
writeFileSync(join(stubs, 'tiles.mjs'), "export const OPENVR_0911 = /(^|\\/)OpenVRv0\\.9\\.11(\\/|$)/i; export const dotnetProgram = async () => null; export const is32Bit = async path => { try { return (await globalThis.__gvTool('api', {path})).machine === 0x14c; } catch { return false; } }; export const writeUevrScripts = () => 0, uevrDpadOnce = () => false, uevrFrameLagOnce = () => false, syncUevrProfile = async (...a) => globalThis.__gvSync?.(...a), unityVrArg = () => '', hmdArgFor = (method, args) => args, publishTile = async () => 'FAKE79009', removeTile = async () => {}, refreshQuestTile = () => [];");
writeFileSync(join(stubs, 'launchfile.mjs'), "export const cleanArgs = text => String(text ?? '').replace(/[\\u0000-\\u001f\\u007f]+/g, ' ').replace(/ {2,}/g, ' ').trim().slice(0, 500);");
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = (...args) => globalThis.__gvTool(...args);');
writeFileSync(join(stubs, 'entry.mjs'), 'export const gameData = () => ({});');
writeFileSync(join(stubs, 'steam.mjs'), 'export const downloadApp = async () => {}, steamState = () => ({signedIn: false}), ownsApp = () => true, verifiedOwned = async () => globalThis.__gvOwned ?? null;');
const url = name => pathToFileURL(join(stubs, name)).href;
const code = text(join(source, 'install.js'))
  .replace("import {syncEyes} from './eyes.js';", 'const syncEyes = () => false;').replace("import {syncFirstPerson} from './firstperson.js';", 'const syncFirstPerson = () => false;').replace("import {syncGraphics} from './graphics.js';", 'const syncGraphics = () => false;')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./tiles.js'", `'${url('tiles.mjs')}'`)
  .replace("'./launchfile.js'", `'${url('launchfile.mjs')}'`)
  .replace("'./engine.js'", `'${url('engine.mjs')}'`)
  .replace("'./entry.js'", `'${url('entry.mjs')}'`)
  .replace("'./uevr.js'", `'${url('uevr.mjs')}'`)
  .replace("'./mods.js'", `'${url('mods.mjs')}'`)
  .replace("'./steam.js'", `'${url('steam.mjs')}'`)
  .replace("'./nexus.js'", `'data:text/javascript,${encodeURIComponent('export const dropFile = () => {}, recipeFile = async () => { throw new Error("no Nexus here"); }, fetchFile = recipeFile;')}'`).replace("'./nexuslayout.js'", `'${pathToFileURL(join(source, 'nexuslayout.js')).href}'`)
  .replace("'./publisher.js'", `'${url('publisher.mjs')}'`)
  .replace("'./detect.js'", `'${pathToFileURL(join(source, 'detect.js')).href}'`)
  .replace("'./realvr.js'", `'${pathToFileURL(join(source, 'realvr.js')).href}'`);
writeFileSync(join(stubs, 'publisher.mjs'), text(join(source, 'publisher.js')).replace("'@ps5-react/core'", `'${url('core.mjs')}'`));
writeFileSync(join(stubs, 'install.mjs'), code);
const {runInstall, restoreFolder, REAL_VR_HOME} = await import(url('install.mjs'));

const mod = process.env.MOD || join(samples, 'realvr-mod');
const install = (path, game, jobSource = 'folder') => runInstall({source: jobSource, detail: {path}}, game, () => {});
const sampleGame = (folder, name) => {
  const path = join(temp, 'games', name);
  cpSync(join(samples, folder), path, {recursive: true});
  return path;
};
const reads = (path, body) => existsSync(path) && text(path) === body;

if (process.env.MOD) {
  // One real build: each D3D game its installer knows gets set up in a folder holding only its program.
  cpSync(mod, REAL_VR_HOME, {recursive: true});
  const realScript = readFileSync(join(mod, 'RealConfig.bat'), 'latin1');
  for (const rule of realVrRules(realScript)) {
    const section = realVrSection(realScript, rule.key);
    const program = rule.need.map(test => test.source.slice(1, -1).replace(/\\\./g, '.').replace(/\.\*/g, '64'));
    const path = join(temp, 'games', `real-${rule.key}-${program[0]}`);
    mkdirSync(path, {recursive: true});
    for (const name of program) writeFileSync(join(path, name), 'x\n');
    try {
      const record = await install(path, {k: `test:${rule.key}`, n: rule.key, t: 'realvr'});
      const repo = readdirSync(join(path, 'RealRepo'), {withFileTypes: true}).filter(entry => entry.isDirectory()).map(entry => entry.name);
      expect(`${rule.key}: dxgi.dll is the mod, RealRepo keeps ${repo.join() || 'no folder'}, OpenComposite in`,
        section && readFileSync(join(path, 'dxgi.dll')).equals(readFileSync(join(mod, 'RealRepo/RealVR64.dll')))
        && reads(join(path, 'openvr_api.dll'), 'opencomposite\n') && existsSync(join(path, 'cudart64_12.dll'))
        && repo.length <= 1 && record.exe === program[0] && !existsSync(join(path, '.ghostvr-stage')));
    } catch (error) {
      expect(`${rule.key}: refused (${error.message})`, !section);
    }
  }
} else {
  cpSync(mod, REAL_VR_HOME, {recursive: true});
  // The build on the console, a game in a subfolder.
  const game = sampleGame('realvr-game', 'flat');
  const record = await install(game, {k: 'test:flat', n: 'Flat', t: 'realvr'});
  const home = join(game, 'Game');
  expect('record: R.E.A.L. VR, the program the rule names', record.method === 'realvr' && record.exe === 'Game/FlatGame.exe');
  expect('dxgi.dll is the mod', reads(join(home, 'dxgi.dll'), 'stand-in for the mod DLL\n'));
  expect('RealRepo: its root files and only this game\'s folder',
    readdirSync(join(home, 'RealRepo')).sort().join() === 'FLAT,Helper.exe,RealVR.ini,RealVR64.dll,dbghelp.dll');
  expect('the game\'s own RealVR.ini', reads(join(home, 'RealVR.ini'), '[RVR]\nForcedRes=1,1\n'));
  expect('cudart beside the game, OpenComposite as openvr_api.dll',
    existsSync(join(home, 'cudart64_12.dll')) && reads(join(home, 'openvr_api.dll'), 'opencomposite\n')
    && existsSync(join(home, 'opencomposite.ini')));
  expect('the game\'s launcher untouched, no stage left',
    reads(join(home, 'launcher.exe'), 'xx\n') && !existsSync(join(game, '.ghostvr-stage')));
  expect('the build on the console is still whole', existsSync(join(REAL_VR_HOME, 'RealRepo/TOY'))
    && existsSync(join(REAL_VR_HOME, 'RealRepo/RealVR64.dll')));

  // An update: our files are replaced, never kept as originals; the player's settings stay.
  writeFileSync(join(home, 'RealVR.ini'), '[RVR]\nplayer=1\n');
  writeFileSync(join(REAL_VR_HOME, 'RealRepo/RealVR64.dll'), 'newer build\n');
  await install(game, {k: 'test:flat', n: 'Flat', t: 'realvr'}, 'vr');
  expect('update: the new DLL, no .ghostvr-orig of our own files',
    reads(join(home, 'dxgi.dll'), 'newer build\n') && reads(join(home, 'RealRepo/RealVR64.dll'), 'newer build\n')
    && !readdirSync(home).some(name => name.endsWith('.ghostvr-orig')));
  expect('update: the player\'s RealVR.ini stays', reads(join(home, 'RealVR.ini'), '[RVR]\nplayer=1\n'));
  restoreFolder(game);
  expect('remove: only the game\'s own files are left', readdirSync(home).sort().join() === 'FlatGame.exe,data.pak,launcher.exe'
    && !existsSync(join(game, 'ghostvr.json')));

  // Unreal from Steam: Steam's program is the small launcher on top, the mod goes beside the Shipping one.
  const toy = sampleGame('realvr-toy', 'toy');
  writeFileSync(join(toy, '.ghostvr-launch.json'), JSON.stringify({exe: 'Toy.exe'}));
  const toyRecord = await install(toy, {k: 'test:toy', n: 'Toy', t: 'realvr'});
  expect('Steam launcher on top: set up beside the Shipping program, which starts',
    toyRecord.exe === 'Toy/Binaries/Win64/Toy-Win64-Shipping.exe'
    && reads(join(toy, 'Toy/Binaries/Win64/dxgi.dll'), text(join(REAL_VR_HOME, 'RealRepo/RealVR64.dll')))
    && !existsSync(join(toy, 'dxgi.dll')));

  // A game the build has no in-folder setup for.
  const vk = join(temp, 'games', 'vk');
  mkdirSync(vk, {recursive: true});
  writeFileSync(join(vk, 'Vk.exe'), 'x\n');
  let refusal = '';
  try { await install(vk, {k: 'test:vk', n: 'Vk', t: 'realvr'}); } catch (error) { refusal = error.message; }
  expect('outside-the-folder game refused, nothing placed', /outside its folder/.test(refusal) && !existsSync(join(vk, 'dxgi.dll')));

  // The player's own copy, unpacked beside the game, with no build on the console.
  rmSync(REAL_VR_HOME, {recursive: true});
  const shadeGame = sampleGame('realvr-shade', 'shade');
  for (const name of ['RealConfig.bat', 'RealRepo', 'openvr_api.dll']) cpSync(join(mod, name), join(shadeGame, name), {recursive: true});
  const shadeRecord = await install(shadeGame, {k: 'test:shade', n: 'Shade', t: 'realvr'});
  expect('own copy: found from its files, dxgi.dll placed', shadeRecord.method === 'realvr' && shadeRecord.exe === 'Shade.exe'
    && reads(join(shadeGame, 'dxgi.dll'), 'stand-in for the mod DLL\n'));
  expect('own copy: XCOPY files merged, the player\'s ReShade.ini kept',
    existsSync(join(shadeGame, 'shaders/a.fx')) && reads(join(shadeGame, 'ReShade.ini'), 'mine\n'));
  expect('own copy: its RealRepo untouched, its openvr_api.dll kept as the original',
    existsSync(join(shadeGame, 'RealRepo/TOY')) && reads(join(shadeGame, 'openvr_api.dll'), 'opencomposite\n')
    && reads(join(shadeGame, 'openvr_api.dll.ghostvr-orig'), 'stand-in\n'));
  restoreFolder(shadeGame);
  expect('own copy: remove brings its openvr_api.dll back', reads(join(shadeGame, 'openvr_api.dll'), 'stand-in\n')
    && !existsSync(join(shadeGame, 'dxgi.dll')) && existsSync(join(shadeGame, 'RealRepo/RealVR64.dll')));
}

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `${failed} failed` : 'all passed');
process.exit(failed ? 1 : 0);
