// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A mod that's an app of its own (app/ghost-vr/src/data/apps.js) on a simulated console: MCVR gets its newest release from
// GitHub's list (recorded 2026-12-21, four of its releases), checks the zip, puts the title in /data/homebrew and has
// ShadowMount add it to Home. Then its start before and after Home has it, an update, a changed download, a zip with
// something else in it, a move that fails halfway, no ShadowMount, no room, a copy from another folder, and Remove. The
// worlds in /data/MCVR are there after each. The app's own modules, the real gv-tool built for the Mac, and stand-ins for
// PS5 React's services, ShadowMount's API and the console's folders.
//   The zip is MCVR's real one when MCVR_RELEASE_DIR holds it (matched by GitHub's digest), else a stand-in with its layout.
//   Then BotW VR (its releases recorded 2026-12-24): its zip's name has the version in it and changes each time, its test
// pre-release is left alone, and its own version says which release is here when the player put it there or it updated itself.
// Its real zips are used when BOTW_RELEASE_DIR holds them.
import {execFileSync, spawnSync} from 'node:child_process';
import {chmodSync, cpSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync, writeFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {tmpdir} from 'node:os';
import {dirname, join, relative} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {remove} from './realremove.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const repo = join(here, '../..'), src = join(repo, 'app/ghost-vr/src');
const temp = mkdtempSync(join(tmpdir(), 'gv-apps-'));
const root = join(temp, 'console'), out = join(temp, 'src');
const at = path => join(root, path);
const sha = bytes => createHash('sha256').update(bytes).digest('hex');
let failed = 0, passed = 0, botwReal = false;
const expect = (name, ok) => { if (ok) passed += 1; else failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const refused = async run => { try { await run(); return ''; } catch (error) { return error.message; } };
const put = (path, text) => { mkdirSync(dirname(path), {recursive: true}); writeFileSync(path, text); };

execFileSync(join(repo, 'engine/build_tool.sh'), ['mac'], {stdio: 'ignore'});
const TOOL = join(repo, 'engine/out/gv-tool');

// --- the releases -------------------------------------------------------------------------------------
const TITLE = 'PPSA73642', ZIP = `${TITLE}.zip`;
const served = new Map();
let serial = 0;
function zipOf(files, top = TITLE) {
  const dir = join(temp, `zip-${serial += 1}`), zip = join(dir, 'out.zip');
  for (const [name, text] of Object.entries(files)) put(join(dir, top, name), text);
  execFileSync('/usr/bin/zip', ['-qr', zip, top], {cwd: dir});
  return readFileSync(zip);
}
const layout = (tag, more = {}) => ({'eboot.bin': `${tag} program`, 'sce_sys/param.json': JSON.stringify({titleId: TITLE, contentVersion: '00.008.079'}),
  'sce_sys/icon0.png': 'icon', 'assets/java25/lib/modules': `${tag} modules`, ...more});
const releases = JSON.parse(readFileSync(join(here, 'samples/mcvr-releases-2026-12-21.json'), 'utf8'));
const serve = (release, bytes) => {
  const asset = release.assets.find(one => one.name === ZIP);
  asset.size = bytes.length;
  asset.digest = `sha256:${sha(bytes)}`;
  served.set(asset.browser_download_url, bytes);
};
const zelda = JSON.parse(readFileSync(join(here, 'samples/botwvr-releases-2026-12-24.json'), 'utf8'));
const v09 = releases.find(release => release.tag_name === 'v0.9');
const real = process.env.MCVR_RELEASE_DIR && join(process.env.MCVR_RELEASE_DIR, ZIP);
const wanted = v09.assets.find(one => one.name === ZIP).digest.slice(7);
const usesReal = Boolean(real && existsSync(real) && sha(readFileSync(real)) === wanted);
serve(v09, usesReal ? readFileSync(real) : zipOf(layout('v0.9', {'assets/java25/ports/old.jar': 'only in v0.9', 'licenses/old.txt': 'a folder only in v0.9'})));

// --- the console --------------------------------------------------------------------------------------
const console_ = {free: 50e9, shadowmount: true, asked: [], tools: [], notes: [], rows: [], brokenRename: null};
const real_ = path => (path.startsWith('/') && !path.startsWith(root) ? at(path) : path);
globalThis.__core = {
  Platform: {OS: 'ps5'}, BackHandler: {exitApp: () => { console_.closed = true; }}, Power: {keepAwake() {}}, Sound: {}, TextInput: {},
  FileSystem: {
    dataDir: '/data', exists: path => existsSync(real_(path)), readFile: path => readFileSync(real_(path), 'utf8'),
    writeFile: (path, text) => writeFileSync(real_(path), text), mkdir: path => mkdirSync(real_(path), {recursive: true}),
    remove: path => remove(real_(path)), removeTree: path => rmSync(real_(path), {recursive: true}),
    rename: (from, to) => { if (console_.brokenRename?.(from, to)) throw new Error('No space left on device'); renameSync(real_(from), real_(to)); },
    chmod: (path, mode) => chmodSync(real_(path), mode), stat: path => { try { return {size: statSync(real_(path)).size}; } catch { return null; } },
    readDir: path => readdirSync(real_(path), {withFileTypes: true}).map(entry => ({name: entry.name, isDirectory: entry.isDirectory()})),
    diskUsage: () => ({free: console_.free, total: 800e9}),
  },
  // whole or not at all, checked against its size and SHA-256, as PS5 React's worker does
  Downloads: {enqueue: job => ({cancel() {}, subscribe: () => () => {}, done: (async () => {
    console_.asked.push(job.url);
    const bytes = served.get(job.url);
    if (!bytes) throw new Error('HTTP 404');
    if (bytes.length !== job.expectedBytes) throw new Error('size does not match the expected size');
    if (sha(bytes) !== job.sha256) throw new Error('SHA-256 does not match');
    writeFileSync(real_(job.destination), bytes);
  })()})},
  Archives: {extract: ({sources, destination}) => ({cancel() {}, subscribe: () => () => {}, done: (async () => {
    mkdirSync(real_(destination), {recursive: true});
    execFileSync('/usr/bin/unzip', ['-qo', real_(sources[0]), '-d', real_(destination)]);
  })()})},
  Http: {request: async (url, options = {}) => {
    const answer = value => ({ok: true, status: 200, json: async () => structuredClone(value), text: async () => JSON.stringify(value)});
    if (url.startsWith('https://api.github.com/repos/Shadow1363/MCVR/releases?')) return answer(releases);
    if (url.startsWith('https://api.github.com/repos/Papyszoo/botw-bettervr-ps5/releases?')) return answer(zelda);
    if (!url.startsWith('http://127.0.0.1:10101')) throw new Error(`Http.request: ${url}`);
    if (!console_.shadowmount) throw new Error('Http.request: Could not connect to server');
    const body = JSON.parse(options.body || '{}'), route = url.slice('http://127.0.0.1:10101'.length);
    if (route === '/api/v1/manual/add') console_.rows.push({title_id: body.path.split('/').pop(), path: body.path, source_type: 'folder', managed: true, installed: false, source_available: true});
    if (route === '/api/v1/manual/remove') console_.rows = console_.rows.filter(row => row.path !== body.path);
    return answer({status: 0, games: console_.rows});
  }},
};
/** ShadowMount's scan once no app runs: every title it knows is on Home. */
function goHome() {
  for (const row of console_.rows) { row.installed = true; mkdirSync(at(`/user/app/${row.title_id}`), {recursive: true}); }
}
// the line to gv-tool: the real one, on the simulated console's folders
const answers = new Map();
globalThis.__ghostvr = {
  start: text => {
    console_.tools.push(text.split('\n').slice(1).filter(Boolean).join(' '));
    const id = answers.size + 1;
    const run = spawnSync(TOOL, {input: text.replace(/=(\/(data|user)\/)/g, (_, path) => `=${root}${path}`), encoding: 'utf8'});
    answers.set(id, run.stdout.trim().split('\n'));
    if (text.startsWith('GVT1\nremove\n')) rmSync(at(`/user/app/${/title=(\w+)/.exec(text)[1]}`), {recursive: true, force: true});
    return id;
  },
  poll: id => { const lines = answers.get(id) || []; answers.set(id, []); return JSON.stringify({done: true, lines}); },
};

// --- the app's modules, with PS5 React's services replaced --------------------------------------------
// every service the app's modules name in an import from PS5 React
const names = [...new Set(['', 'data', 'catalog', 'app'].flatMap(dir => readdirSync(join(src, dir)).filter(name => name.endsWith('.js')).flatMap(name =>
  [...readFileSync(join(src, dir, name), 'utf8').matchAll(/import \{([^}]+)\} from '@ps5-react\/core'/g)].flatMap(found => found[1].split(',').map(one => one.trim())))))].filter(Boolean);
put(join(out, 'package.json'), '{"type": "module"}');
put(join(out, 'core.js'), names.map(name => `export const ${name} = globalThis.__core.${name} || {};`).join('\n'));
cpSync(join(repo, 'app/ghost-vr/app.json'), join(temp, 'app.json'));
for (const dir of ['', 'data', 'catalog', 'app']) {
  for (const name of readdirSync(join(src, dir))) {
    const from = join(src, dir, name), to = join(out, dir, name);
    if (name.endsWith('.json')) { mkdirSync(dirname(to), {recursive: true}); cpSync(from, to); }
    if (!name.endsWith('.js')) continue;
    const core = relative(dirname(to), join(out, 'core.js'));
    put(to, readFileSync(from, 'utf8').replace(/'@ps5-react\/core'/g, `'${core.startsWith('.') ? core : `./${core}`}'`)
      .replace(/(import \w+ from '[^']+\.json')/g, "$1 with {type: 'json'}"));
  }
}
for (const dir of ['/data/homebrew', '/data/ghostvr', '/user/app']) mkdirSync(at(dir), {recursive: true});
put(at('/data/MCVR/instances/mine/saves/World/level.dat'), 'my world');
const world = () => readFileSync(at('/data/MCVR/instances/mine/saves/World/level.dat'), 'utf8') === 'my world';
const load = path => import(pathToFileURL(join(out, path)).href);
const catalog = await load('catalog/index.js');
const {coverOf, wideOf} = await load('art.js');
const c = await load('data/community.js');
const consoles = await load('data/console.js');
const apps = await load('data/apps.js');
const {launch} = await load('data/launch.js');
const {lookNewest, newerThan} = await load('data/payloadmods.js');

// --- the list -----------------------------------------------------------------------------------------
const game = catalog.gameByKey(`ps5:${TITLE}`), minecraft = catalog.gameByKey('ps4:CUSA00744'), mod = c.modById('mcvr');
const recipe = apps.appFor(game);
const day = text => new Date(`${text}T12:00:00Z`);
expect('Minecraft: Java Edition is a PS VR2 game now, once', game?.n === 'Minecraft: Java Edition' && game.t === 'ps5vr' && catalog.VERSIONS.filter(g => g.n === game.n).length === 1);
expect('with the Minecraft art that was there already', coverOf(game).uri === coverOf(minecraft).uri && wideOf(game) === wideOf(minecraft) && !mod.banner && !mod.shots.length);
expect('in the PS VR2 list and the VR mods list', catalog.gamesOfType('ps5vr').includes(game) && catalog.gamesOfList('uevr').includes(game));
expect('MCVR is Shadow1363’s, by their GitHub name, from their page', mod.by === 'Shadow1363' && mod.maker === 'shadow1363' && mod.links.source === 'https://github.com/Shadow1363/MCVR' && c.creditOf(mod) === 'PS5 app by Shadow1363');
expect('it’s the new one, and first in New and updated', c.newcomer(day('2026-12-21')) === mod && c.modRows(day('2026-12-21')).find(row => row.key === 'new').mods[0] === mod
  && c.modRows(day('2026-12-21')).find(row => row.key === 'new').mods.filter(one => one === mod).length === 1);
const botw = c.modById('botw-vr');
expect('from the day it joined until the next one does', c.newcomer(day('2026-12-20')) === null && c.newcomer(day('2026-12-23')) === mod && c.newcomer(day('2026-12-24')) === botw && c.newcomer(day('2026-12-30')) === botw);
const re7 = c.modById('re7-vr-mode');   // the newest of the app's own: SazanOFF's VR mode for Resident Evil 7
expect('which is new for 45 days', re7.added === '2026-12-31' && c.newcomer(day('2027-02-14')) === re7 && c.newcomer(day('2027-02-15')) === null);
expect('VIVR still leads Popular', c.modRows(day('2026-12-21')).find(row => row.key === 'popular').mods[0].id === 'vivr');

// --- install ------------------------------------------------------------------------------------------
const folder = `/data/homebrew/${TITLE}`;
const tree = path => (existsSync(at(path)) ? readdirSync(at(path), {recursive: true, withFileTypes: true}).filter(entry => entry.isFile()).length : 0);
const job = (detail = {}) => ({detail: {mod: 'mcvr', ...detail}});
const steps = [];
const report = step => { if (steps.at(-1) !== step) steps.push(step); };
globalThis.setTimeout = (fn => (run, ms, ...rest) => fn(run, Math.min(ms, 1), ...rest))(globalThis.setTimeout);
const clock = Date.now;
let ahead = 0;
Date.now = () => clock() + (ahead += 500);   // the wait for ShadowMount's scan goes by at once
consoles.refreshInstalled();
expect('nothing is here before', !consoles.installInfo(game) && c.stateOf(mod).state === 'none' && !apps.appStatus(recipe).installed);

console_.shadowmount = false;
expect('without ShadowMount it says so before any download', /ShadowMount\+ isn’t running/.test(await refused(() => apps.installApp(job(), game, report))) && !console_.asked.length);
console_.shadowmount = true;
console_.free = 1e6;
if (usesReal) expect('without room it says so before any download', /Not enough free space for MCVR/.test(await refused(() => apps.installApp(job(), game, report))) && !console_.asked.length);
console_.free = 0;
expect('nor on a full drive', /Not enough free space for MCVR/.test(await refused(() => apps.installApp(job(), game, report))) && !console_.asked.length && !existsSync(at(folder)));
console_.free = 50e9;

steps.length = 0;
const first = job();
const record = await apps.installApp(first, game, report);
consoles.refreshInstalled();
expect('it takes the newest release and no other', console_.asked.length === 1 && console_.asked[0].endsWith('/v0.9/PPSA73642.zip') && record.tag === 'v0.9' && record.version === '00.008.079');
expect('step by step', steps.join() === 'download,unpack,files,tile');
expect(`the title is in /data/homebrew (${tree(folder)} files)`, existsSync(at(`${folder}/eboot.bin`)) && tree(folder) === (usesReal ? 998 : 6) && (statSync(at(`${folder}/eboot.bin`)).mode & 0o777) === 0o777);
expect('ShadowMount knows it, and the player reads when it’s on Home', console_.rows.length === 1 && first.detail.done === 'MCVR v0.9 is in. It’s on Home once Ghost VR closes.');
expect('nothing is left over', readdirSync(at('/data/ghostvr/apps')).join() === `${TITLE}.json`);
expect('it counts as here already', consoles.installInfo(game)?.fresh === true && c.stateOf(mod).state === 'on' && c.modRows()[0].key === 'yours' && c.modRows()[0].mods[0] === mod);
expect('and is what the game is played with', c.inPlay(game)[0] === mod);
expect('its page offers no update', newerThan(apps.appStatus(recipe), await lookNewest(recipe)) === null);
await launch(game);
expect('its first start waits for Home to have it', console_.tools.at(-1) === 'launch title=PPSA73642 wait=PPSA99480 fresh=1' && console_.closed);
goHome();
consoles.refreshInstalled();
await launch(game);
expect('later ones don’t', !consoles.installInfo(game).fresh && console_.tools.at(-1) === 'launch title=PPSA73642 wait=PPSA99480');

// --- updates ------------------------------------------------------------------------------------------
const next = structuredClone(v09);
Object.assign(next, {tag_name: 'v0.10', published_at: '2026-12-28T10:00:00Z'});
for (const asset of next.assets) asset.browser_download_url = asset.browser_download_url.replace('/v0.9/', '/v0.10/');
releases.unshift(next);
const mounted = statSync(at(folder)).ino, before = readFileSync(at(`${folder}/eboot.bin`));
const same = () => before.equals(readFileSync(at(`${folder}/eboot.bin`))) && apps.appStatus(recipe).tag === 'v0.9';
serve(next, zipOf(layout('v0.10')));
const good = served.get(next.assets.find(one => one.name === ZIP).browser_download_url);
expect('a newer release is offered', newerThan(apps.appStatus(recipe), await lookNewest(recipe, true))?.tag === 'v0.10');
served.set(next.assets.find(one => one.name === ZIP).browser_download_url, Buffer.concat([good.subarray(0, -1), Buffer.from('x')]));
expect('a changed download changes nothing', /SHA-256/.test(await refused(() => apps.installApp(job(), game, report))) && same());
serve(next, zipOf(layout('v0.10'), 'PPSA00001'));
expect('nor does a zip with something else in it', /doesn’t hold PPSA73642/.test(await refused(() => apps.installApp(job(), game, report))) && same());
serve(next, zipOf({...layout('v0.10'), 'sce_sys/param.json': '{"titleId": "PPSA01316"}'}));
expect('or another game’s title', /doesn’t hold PPSA73642/.test(await refused(() => apps.installApp(job(), game, report))) && same());
serve(next, good);
let moves = 0;
const files = tree(folder);
console_.brokenRename = (from, to) => to.startsWith(`${folder}/`) && from.includes('/new/') && (moves += 1) === 2;
expect('a move that fails halfway goes back', /No space left/.test(await refused(() => apps.installApp(job(), game, report))) && same() && tree(folder) === files);
console_.brokenRename = null;
put(at(`${folder}/mine.txt`), 'the player’s');
const second = job();
await apps.installApp(second, game, report);
expect('the update is in, and the old version’s files are out', readFileSync(at(`${folder}/eboot.bin`), 'utf8') === 'v0.10 program' && tree(folder) === 4 + 1 && apps.appStatus(recipe).tag === 'v0.10');
expect('but not a file someone else put there', existsSync(at(`${folder}/mine.txt`)));
expect('in the folder that’s mounted', statSync(at(folder)).ino === mounted && console_.rows.length === 1 && second.detail.done === 'MCVR v0.10 is on your Home screen.');
expect('the worlds are untouched', world());

// --- remove -------------------------------------------------------------------------------------------
await apps.removeApp(job(), game, report);
consoles.refreshInstalled();
expect('Remove takes it off the console', !existsSync(at(folder)) && !console_.rows.length && !consoles.installInfo(game) && console_.tools.includes('remove title=PPSA73642')
  && !readdirSync(at('/data/ghostvr/apps')).length && !readdirSync(at('/data/ghostvr/trash')).length);
expect('and leaves the worlds', world());
expect('removed twice, it says it isn’t Ghost VR’s', /didn’t put MCVR here/.test(await refused(() => apps.removeApp(job(), game, report))));

// a copy the player put in another folder
console_.rows = [{title_id: TITLE, path: `/mnt/usb0/homebrew/${TITLE}`, source_type: 'folder', installed: true, source_available: true}];
goHome();
consoles.refreshInstalled();
console_.asked.length = 0;
expect('a copy from another folder can be played', consoles.installInfo(game)?.id === TITLE && !consoles.installInfo(game).fresh && !apps.appStatus(recipe).installed);
expect('and stays as it is', /from another folder/.test(await refused(() => apps.installApp(job(), game, report))) && !console_.asked.length
  && /didn’t put MCVR here/.test(await refused(() => apps.removeApp(job(), game, report))) && existsSync(at(`/user/app/${TITLE}`)));

// --- BotW VR ------------------------------------------------------------------------------------------
{
  const ID = 'PPSA98720', where = `/data/homebrew/${ID}`;
  const link = catalog.gameByKey(`ps5:${ID}`), it = apps.appFor(link);
  const zipIn = release => release.assets.find(one => /^BotW-VR-.*\.zip$/.test(one.name));
  const body = (tag, version) => ({'eboot.bin': `${tag} program`, 'sce_sys/param.json': JSON.stringify({titleId: ID, contentVersion: version}), 'assets/ui/font.ttf': tag});
  const [v1, testing, v09z] = ['v1.0.0', 'testing', 'v0.9.0'].map(tag => zelda.find(release => release.tag_name === tag));
  const dir = process.env.BOTW_RELEASE_DIR;
  let real = Boolean(dir);
  const give = (release, version) => {
    const asset = zipIn(release), path = dir && join(dir, asset.name);
    const bytes = path && existsSync(path) && sha(readFileSync(path)) === asset.digest.slice(7) ? readFileSync(path) : null;
    if (!bytes) real = false;
    const zip = bytes || zipOf(body(release.tag_name, version), ID);
    Object.assign(asset, {size: zip.length, digest: `sha256:${sha(zip)}`});
    served.set(asset.browser_download_url, zip);
  };
  give(v1, '01.000.000');
  give(v09z, '00.009.000');
  console_.rows = []; console_.asked.length = 0; console_.tools.length = 0;
  put(at('/data/botwvr/cemu/mlc01/usr/save/00050000/101c9500/user/80000001/0/game_data.sav'), 'my Hyrule');
  const save = () => readFileSync(at('/data/botwvr/cemu/mlc01/usr/save/00050000/101c9500/user/80000001/0/game_data.sav'), 'utf8') === 'my Hyrule';
  consoles.refreshInstalled();

  expect('Breath of the Wild is a PS VR2 game now, once', link?.n === 'The Legend of Zelda: Breath of the Wild' && link.t === 'ps5vr' && catalog.VERSIONS.filter(g => g.n === link.n).length === 1);
  expect('with the picture it had, on its card and in the banner', coverOf(link).uri.startsWith(it.art.split('|')[0]) && /bettervr\/the-legend-of-zelda-breath-of-the-wild\.png/.test(coverOf(link).uri) && wideOf(link)?.startsWith(it.art.split('|')[0]) && !botw.banner);
  expect('BotW VR is Papyszoo’s, from their page, with those it’s built on', c.creditOf(botw) === 'PS5 app by Papyszoo' && botw.links.source === it.page && botw.credits.map(one => one.name).join() === 'Crementif,premohq,Cemu');
  expect('it’s the new one, MCVR stays in the row after it', (row => row[0] === botw && row.includes(mod))(c.modRows(day('2026-12-24')).find(row => row.key === 'new').mods));
  expect('VIVR still leads Popular', c.modRows(day('2026-12-24')).find(row => row.key === 'popular').mods[0].id === 'vivr');

  zelda.sort((a, b) => Number(b === testing) - Number(a === testing));
  testing.published_at = '2026-12-23T00:00:00Z';   // newer than v1.0.0, and still a test build
  const in1 = await apps.installApp(job(), link, report);
  consoles.refreshInstalled();
  expect('its newest release goes in, not the test build', console_.asked.join() === 'https://github.com/Papyszoo/botw-bettervr-ps5/releases/download/v1.0.0/BotW-VR-v1.0.0.zip' && in1.tag === 'v1.0.0' && in1.version === '01.000.000');
  expect(`whole, in /data/homebrew (${tree(where)} files)`, existsSync(at(`${where}/eboot.bin`)) && tree(where) > 2 && readdirSync(at('/data/ghostvr/apps')).join() === `${ID}.json`);
  expect('MCVR isn’t touched by it, nor counted as here', !apps.appStatus(recipe).installed && consoles.installInfo(link)?.id === ID && c.inPlay(link)[0] === botw);
  goHome();

  const offered = async () => newerThan(apps.appStatus(it), await lookNewest(it, true))?.tag || null;
  expect('nothing newer is offered', await offered() === null && apps.appStatus(it).tag === 'v1.0.0');
  const v11 = structuredClone(v1);
  Object.assign(v11, {tag_name: 'v1.1.0', published_at: '2026-12-30T10:00:00Z'});
  for (const asset of v11.assets) for (const key of ['name', 'browser_download_url']) asset[key] = asset[key].replaceAll('v1.0.0', 'v1.1.0');
  served.set(zipIn(v11).browser_download_url, zipOf(body('v1.1.0', '01.001.000'), ID));
  Object.assign(zipIn(v11), {size: served.get(zipIn(v11).browser_download_url).length, digest: `sha256:${sha(served.get(zipIn(v11).browser_download_url))}`});
  zelda.unshift(v11);
  expect('the next one is, under its own file name', await offered() === 'v1.1.0' && zipIn(v11).name === 'BotW-VR-v1.1.0.zip');

  const param = at(`${where}/sce_sys/param.json`), was = readFileSync(param, 'utf8');
  writeFileSync(param, JSON.stringify({titleId: ID, contentVersion: '01.001.000'}));
  expect('unless BotW VR has updated itself to it', await offered() === null && apps.appStatus(it).tag === 'v1.1.0' && apps.appStatus(it).ours);
  writeFileSync(param, was);
  await apps.installApp(job(), link, report);
  expect('Update puts it in', readFileSync(at(`${where}/eboot.bin`), 'utf8') === 'v1.1.0 program' && apps.appStatus(it).tag === 'v1.1.0' && await offered() === null && console_.rows.length === 1);
  expect('the saves are untouched', save());
  await apps.removeApp(job(), link, report);
  consoles.refreshInstalled();
  expect('Remove takes it off, and leaves the saves', !existsSync(at(where)) && !existsSync(at(`/user/app/${ID}`)) && !consoles.installInfo(link) && !console_.rows.length && save());

  // many have it already, put there by hand or by another store
  put(param, JSON.stringify({titleId: ID, contentVersion: '01.001.000'}));
  put(at(`${where}/eboot.bin`), 'by hand');
  consoles.refreshInstalled();
  expect('one the player put there says which it is, and isn’t offered again', apps.appStatus(it).tag === 'v1.1.0' && !apps.appStatus(it).ours && await offered() === null);
  writeFileSync(param, JSON.stringify({titleId: ID, contentVersion: '00.009.000'}));
  expect('an older one is offered the update', apps.appStatus(it).tag === 'v0.9.0' && await offered() === 'v1.1.0');
  expect('and Ghost VR doesn’t remove what it didn’t put there', /didn’t put BotW VR here/.test(await refused(() => apps.removeApp(job(), link, report))) && existsSync(at(where)));
  botwReal = real;
}

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `${failed} FAILED` : `apps: ${passed} ok${usesReal ? ', with MCVR’s real zip' : ''}${botwReal ? ', with BotW VR’s real zips' : ''}`);
process.exit(failed ? 1 : 0);
