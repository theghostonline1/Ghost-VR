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
import {remove} from './realremove.mjs';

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
  remove,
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
writeFileSync(join(stubs, 'tiles.mjs'), "export const OPENVR_0911 = /(^|\\/)OpenVRv0\\.9\\.11(\\/|$)/i; export const dotnetProgram = async () => null; export const is32Bit = async path => { try { return (await globalThis.__gvTool('api', {path})).machine === 0x14c; } catch { return false; } }; export const writeUevrScripts = () => 0, uevrDpadOnce = () => false, uevrFrameLagOnce = () => false, syncUevrProfile = async (...a) => globalThis.__gvSync?.(...a), unityVrArg = () => '', hmdArgFor = (method, args) => args, publishTile = async () => 'FAKE79010', removeTile = async () => {}, refreshQuestTile = title => (globalThis.__gvQuestTiles ||= []).push(title);");
writeFileSync(join(stubs, 'launchfile.mjs'), "export const cleanArgs = text => String(text ?? '').replace(/[\\u0000-\\u001f\\u007f]+/g, ' ').replace(/ {2,}/g, ' ').trim().slice(0, 500);");
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = (verb, args) => globalThis.__gvTool(verb, args);');
writeFileSync(join(stubs, 'steam.mjs'), 'export const downloadApp = async () => {}, steamState = () => ({signedIn: false}), ownsApp = () => true, verifiedOwned = async () => globalThis.__gvOwned ?? null;');
const data = text(join(source, 'gamedata.json'));
writeFileSync(join(stubs, 'entry.mjs'), text(join(source, 'entry.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;').replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';")
  .replace("import GAME_DATA from './gamedata.json';", `const GAME_DATA = ${data};`)
  .replace("import RELEASE from './runtimes.json';", "const RELEASE = {current: 'kit020'};"));
writeFileSync(join(stubs, 'mods.mjs'), text(join(source, 'mods.js')).replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;').replace("import {DATA_DIR} from './state.js';", "const DATA_DIR = '/data/ghostvr';").replace("import RECIPES from './modrecipes.json';", 'const RECIPES = {};'));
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
const sizeOf = name => statSync(join(folder, name)).size;
expect('plan.json: the APK and its OBB, with their sizes', JSON.stringify(plan.files) === JSON.stringify([
  {kind: 'apk', name: 'base.apk', size: sizeOf('base.apk')},
  {kind: 'obb', name: 'main.1065.org.khronos.openxr.hello_xr.vulkan.obb', size: sizeOf('main.1065.org.khronos.openxr.hello_xr.vulkan.obb')}]));
expect('the record lists plan.json as ours', record.files.some(file => file.path === 'plan.json' && !file.original));
// 757: links laid only at the app's next start, so the first starts copied every expansion file behind a black screen
expect('757: the new tile\'s links are laid at once, after its record', globalThis.__gvQuestTiles?.join() === 'FAKE79010' &&
  existsSync(join(folder, 'ghostvr.json')));
// 12-28: Ghost VR closed as Home showed the tile (the game was started from there), before the folder's own record: the
// tile's says what it is, so the game isn't added a second time and Remove still knows what was put beside it
{
  const own = join(folder, 'ghostvr.json'), kept = text(own), home = join(globalThis.__gvData, 'games/FAKE79010');
  mkdirSync(home, {recursive: true});
  writeFileSync(join(home, 'game.json'), JSON.stringify({...record, tile: 'FAKE79010'}));
  rmSync(own);
  const again = await runInstall({source: 'folder', state: 'running', detail: {path: folder}}, GAME, () => {});
  expect('closed before the folder\'s record: adding again keeps the tile and its files', again.tile === 'FAKE79010'
    && again.files.some(file => file.path === 'plan.json' && !file.original) && existsSync(own));
  rmSync(own);
  restoreFolder(folder);
  expect('and Remove takes back what was put there', !existsSync(join(folder, 'plan.json')) && existsSync(join(folder, 'base.apk')));
  rmSync(home, {recursive: true});
  cpSync(join(here, 'samples/quest-apk'), folder, {recursive: true});
  writeFileSync(join(folder, 'plan.json'), JSON.stringify(plan));
  writeFileSync(own, kept);
}
expect('the version recorded', record.version === '1.1.65');
const entry = makeEntry(GAME, {...record, tile: 'FAKE79010'}, '/data/ghostvr/runtime');
expect('the tile starts Venture with the game folder', entry.dir === '/data/ghostvr/runtime/venture-0341' &&
  entry.exe === 'venture-runtime.exe' && entry.args.includes(`--game "Z:${folder.replace(/\//g, '\\')}"`));
expect('entry.ini says quest', entryIni(entry).includes('method = quest'));
writeFileSync(join(folder, 'plan.json'), '{"source":"meta","package":"org.khronos.openxr.hello_xr.vulkan","files":[{"kind":"apk","name":"base.apk"}]}\n');
record = await runInstall({source: 'vr', state: 'running', detail: {path: folder}}, GAME, () => {});
expect("a plan Venture wrote itself stays", JSON.parse(text(join(folder, 'plan.json'))).source === 'meta');
restoreFolder(folder);
expect('Remove keeps the APK', existsSync(join(folder, 'base.apk')));

// A release that keeps the data the way a Quest does (Batman: Arkham Shadow's: the APK beside a
// <package> folder with its OBBs and asset files): the APK moves in beside them, every file there is in
// the plan by its bare name (Venture refuses paths), and Remove moves the APK back.
const PKG = 'org.khronos.openxr.hello_xr.vulkan';
const OBB = `main.1065.${PKG}.obb`;
const release = join(temp, 'games', 'release');
mkdirSync(join(release, PKG), {recursive: true});
cpSync(join(here, 'samples/quest-apk/base.apk'), join(release, `${PKG}.apk`));
cpSync(join(here, 'samples/quest-apk', OBB), join(release, PKG, OBB));
for (const name of ['scenes_all.bundle', 'Audio_en-US.obb', 'DRM1.mp4', 'venture.log']) writeFileSync(join(release, PKG, name), 'x');
mkdirSync(join(release, PKG, '.obb', 'local'), {recursive: true});
record = await runInstall({source: 'folder', state: 'running', detail: {path: release}}, GAME, () => {});
const inside = `${PKG}/${PKG}.apk`;
const releasePlan = () => JSON.parse(text(join(release, PKG, 'plan.json')));
expect('release: the APK moved in beside its data', record.exe === inside && existsSync(join(release, inside)) &&
  !existsSync(join(release, `${PKG}.apk`)));
const kinds = Object.fromEntries(releasePlan().files.map(file => [file.name, file.kind]));
const sorted = object => JSON.stringify(Object.entries(object).sort(([x], [y]) => (x < y ? -1 : 1)));
expect('release: plan.json names the APK, the expansion file and the asset files', sorted(kinds) === sorted({
  [`${PKG}.apk`]: 'apk', [OBB]: 'obb', 'Audio_en-US.obb': 'asset', 'DRM1.mp4': 'asset', 'scenes_all.bundle': 'asset'}));
expect('release: no paths, no log, no plan in the plan', releasePlan().files.every(file => !file.name.includes('/') &&
  file.name !== 'venture.log' && file.name !== 'plan.json'));
expect('release: every file has its size', releasePlan().files.every(file => file.size === statSync(join(release, PKG, file.name)).size) &&
  releasePlan().files.filter(file => file.kind === 'asset').every(file => file.size > 0));
expect('release: the move is recorded as the game\'s own file', record.files.some(file => file.path === inside &&
  file.original && file.moved === `${PKG}.apk`));
const releaseEntry = makeEntry(GAME, {...record, tile: 'FAKE79011'}, '/data/ghostvr/runtime');
expect('release: Venture gets the data folder', releaseEntry.args.includes(`--game "Z:${join(release, PKG).replace(/\//g, '\\')}"`));
writeFileSync(join(release, PKG, 'extra_assets_all.bundle'), 'x');
record = await runInstall({source: 'vr', state: 'running', detail: {path: release}}, GAME, () => {});
expect('release: a reinstall keeps the APK where it is and rewrites our plan', record.exe === inside &&
  releasePlan().files.some(file => file.name === 'extra_assets_all.bundle'));
expect('release: a reinstall still knows the move', record.files.some(file => file.path === inside && file.moved));
restoreFolder(release);
expect('release: Remove moves the APK back and takes the plan', existsSync(join(release, `${PKG}.apk`)) &&
  !existsSync(join(release, inside)) && !existsSync(join(release, PKG, 'plan.json')) && existsSync(join(release, PKG, OBB)));

// The Android/obb/<package> layout a Quest pull leaves: found there too.
const pulled = join(temp, 'games', 'pulled');
mkdirSync(join(pulled, 'Android', 'obb', PKG), {recursive: true});
cpSync(join(here, 'samples/quest-apk/base.apk'), join(pulled, 'base.apk'));
cpSync(join(here, 'samples/quest-apk', OBB), join(pulled, 'Android', 'obb', PKG, OBB));
record = await runInstall({source: 'folder', state: 'running', detail: {path: pulled}}, GAME, () => {});
expect('Android/obb: the APK joins its OBB', record.exe === `Android/obb/${PKG}/base.apk` &&
  JSON.parse(text(join(pulled, 'Android', 'obb', PKG, 'plan.json'))).files.map(file => file.kind).join() === 'apk,obb');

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
