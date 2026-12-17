// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A PS5 game file mod through the app (app/ghost-vr/src/data/ps5files.js): the list's entry, Install, an update, another mod
// in its place, Remove and a game in an image, with a pack from tools/gvmod.py, the console's own tool (engine/gv_tool.c built
// for this computer) and a made-up console. Only the download and the screen are stand-ins.
import {execFileSync, spawn} from 'node:child_process';
import {createHash} from 'node:crypto';
import {copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, realpathSync, renameSync, rmSync, statSync, writeFileSync} from 'node:fs';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {dirname, join, relative} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url)), repo = join(here, '../..'), src = join(repo, 'app/ghost-vr/src');
const temp = realpathSync(mkdtempSync(join(tmpdir(), 'gv-ps5files-')));
const out = join(temp, 'src'), DATA = join(temp, 'ghostvr'), ROOT = join(temp, 'console');
let failed = 0;
const expect = (name, ok, more = '') => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`, ok ? '' : more); };
const T = 'PPSA99001', KEY = `ps5:${T}`;

const FAKE = {
  '@ps5-react/core': `export const {FileSystem, Http, Downloads, Archives, BackHandler} = globalThis.__core, Platform = {OS: 'ps5'};`,
  'data/state.js': `export const DATA_DIR = ${JSON.stringify(DATA)}, note = t => globalThis.__notes.push(t), prefs = {}, customGames = () => [];
    export const setPref = (k, v) => { prefs[k] = v; };`,
  'data/engine.js': 'export const tool = globalThis.__tool;',
  'data/works.js': 'export const playersSayWorks = () => false, worksVersion = () => 0;',
  'data/sharefix.js': 'export const fixIsOn = () => false;',
  'data/console.js': 'export const installInfo = g => globalThis.__here.get(g?.k) || null; export const installedGames = () => [];',
};
const write = (rel, text) => { const to = join(out, rel); mkdirSync(dirname(to), {recursive: true}); writeFileSync(to, text); };
write('package.json', '{"type": "module"}');
for (const [name, text] of Object.entries(FAKE)) write(name.startsWith('@') ? 'core.js' : name, text);
for (const rel of ['theme.js', 'catalog/index.js', ...readdirSync(join(src, 'data')).filter(n => /^(fixes|modfeed|community|payloadmods|titlemods|ps5files|mods|uevr)\.js$/.test(n)).map(n => `data/${n}`)]) {
  const up = relative(dirname(join(out, rel)), join(out, 'core.js'));
  write(rel, readFileSync(join(src, rel), 'utf8').replace(/'@ps5-react\/core'/g, `'${up.startsWith('.') ? up : `./${up}`}'`)
    .replace(/(import \w+ from '[^']+\.json')/g, "$1 with {type: 'json'}"));
}
for (const name of readdirSync(join(src, 'data')).filter(n => n.endsWith('.json'))) write(`data/${name}`, readFileSync(join(src, 'data', name)));
write('catalog/catalog.json', readFileSync(join(src, 'catalog/catalog.json')));

// --- the console ---------------------------------------------------------------------------------------
const sha = path => createHash('sha256').update(readFileSync(path)).digest('hex');
const list = (root, at = '') => (existsSync(join(root, at)) ? readdirSync(join(root, at), {withFileTypes: true}) : [])
  .flatMap(e => (e.isDirectory() ? list(root, join(at, e.name)) : [`${join(at, e.name)} ${sha(join(root, at, e.name))}`])).sort();
const put = (root, files) => { for (const [path, data] of Object.entries(files)) { const to = join(root, path); mkdirSync(dirname(to), {recursive: true}); writeFileSync(to, data); } };
const packs = new Map();   // address -> the pack
globalThis.__notes = [];
globalThis.__here = new Map([[KEY, {kind: 'ps5', id: T}]]);
let exits = 0, served = null, download = async () => {}, calls = [];
globalThis.__core = {
  FileSystem: {readFile: p => readFileSync(p, 'utf8'), writeFile: (p, t) => writeFileSync(p, t), mkdir: p => mkdirSync(p, {recursive: true}), rename: renameSync, exists: existsSync,
    remove: p => rmSync(p, {recursive: true, force: true}), stat: p => { try { return statSync(p); } catch { return null; } },
    readDir: p => readdirSync(p, {withFileTypes: true}).map(e => ({name: e.name, isDirectory: e.isDirectory()}))},
  Http: {request: async () => ({ok: true, json: async () => structuredClone(served)})},
  Downloads: {enqueue: ({url, destination, sha256, expectedBytes}) => ({subscribe: () => () => {}, cancel() {}, done: download().then(() => {
    copyFileSync(packs.get(url), destination);
    if (sha(destination) !== sha256 || statSync(destination).size !== expectedBytes) throw new Error('the download isn’t the one that was checked');
  })})},
  Archives: {extract: ({sources, destination}) => ({done: (async () => { mkdirSync(destination, {recursive: true}); execFileSync('unzip', ['-q', sources[0], '-d', destination]); })()})},
  BackHandler: {exitApp: () => { exits += 1; }},
};
execFileSync(join(repo, 'engine/build_tool.sh'), ['mac'], {stdio: 'ignore', env: {...process.env, GV_TOOL_OUT: join(temp, 'gv-tool')}});
globalThis.__tool = (verb, args, {onProgress, onReady} = {}) => new Promise((resolve, reject) => {
  calls.push(verb);
  const run = spawn(join(temp, 'gv-tool'));
  let rest = '';
  run.stdout.on('data', data => {
    const lines = (rest + data).split('\n');
    rest = lines.pop();
    for (const line of lines) {
      if (line.startsWith('ok')) resolve(JSON.parse(line.slice(2).trim() || '{}'));
      else if (line.startsWith('fail')) reject(new Error(line.slice(4).trim()));
      else if (line === 'ready') onReady?.();
      else if (line.startsWith('p ')) onProgress?.(...line.slice(2).split(' ').map(Number));
    }
  });
  run.on('close', () => { globalThis.__closed?.(); reject(new Error('Ghost VR’s tool stopped answering')); });
  run.stdin.end(['GVT1', verb, ...Object.entries(args).map(([k, v]) => `${k}=${v}`), '', ''].join('\n'));
});

const load = rel => import(pathToFileURL(join(out, rel)).href);
const catalog = await load('catalog/index.js'), feed = await load('data/modfeed.js'), c = await load('data/community.js'), p = await load('data/ps5files.js');
p.setFileModEnv({root: ROOT});

// --- a game, and two mods of it ---------------------------------------------------------------------------
let seed = 1;
const noise = n => { const b = Buffer.alloc(n); for (let i = 0; i < n; i++) { seed = (seed * 1103515245 + 12345) & 0x7fffffff; b[i] = seed >> 16; } return b; };
const param = version => JSON.stringify({titleId: T, contentVersion: version});
const game = join(temp, 'game'), pak = noise(1 << 20);
const GAME = {'sce_sys/param.json': param('01.000.000'), 'eboot.bin': noise(200000), 'data/a.pak': pak, 'data/b.pak': noise(90000)};
put(game, GAME);
const pack = (name, files) => {
  put(join(temp, name), files);
  execFileSync('python3', [join(repo, 'tools/gvmod.py'), 'make', game, join(temp, name), join(temp, `${name}.zip`)]);
  const url = `https://github.com/maker/vr/releases/download/${name}/Mod.zip`;
  packs.set(url, join(temp, `${name}.zip`));
  const size = Object.values(files).reduce((sum, data) => sum + data.length, 0);
  return {titles: [T], versions: ['01.000.000'], url, bytes: statSync(join(temp, `${name}.zip`)).size, sha256: sha(join(temp, `${name}.zip`)), size, changes: 'data/a.pak' in files};
};
const edited = Buffer.concat([pak.subarray(0, 300000), Buffer.from('headset'), pak.subarray(300000)]);
const one = pack('v1', {'data/a.pak': edited, 'vr/plugin.prx': Buffer.from('\x7fELFvr')}), two = pack('v2', {'data/a.pak': Buffer.concat([edited, Buffer.from('2')])});
const rival = pack('rival', {'other/hud.bin': noise(5000)});
const entry = (name, install, more) => ({name, by: 'maker', kind: 'ps5files', games: [KEY], install, repo: 'maker/vr', tag: 'v1', updated: '2026-12-17', ...more});
served = {schema: 1, version: '1', games: [{k: KEY, n: 'Horror Game', ids: [T]}], mods: {
  'horror-vr': entry('Horror VR', one), 'horror-hud': entry('Horror HUD', rival, {by: 'rival', repo: 'rival/hud'}),
  'no-size': entry('Bad', {...one, size: undefined}), 'bad-title': entry('Bad', {...one, titles: ['CUSA12392']}), 'bad-host': entry('Bad', {...one, url: 'https://evil.example/Mod.zip'}),
  'bad-version': entry('Bad', {...one, versions: ['1.0']}), 'not-said': entry('Bad', {...one, changes: 'no'}),
}};
delete served.mods['no-size'].install.size;
await feed.refreshFeed();
const g = catalog.gameByKey(KEY), vr = () => c.modById('horror-vr'), hud = () => c.modById('horror-hud');
expect('both are listed for the game, the five bad ones aren’t', c.modsFor(g).map(m => m.id).sort().join() === 'horror-hud,horror-vr' && globalThis.__notes.some(n => n.includes('5 dropped')), globalThis.__notes);
expect('neither is in yet', c.stateOf(vr()).state === 'none' && !c.hasUpdate(vr()) && p.fileModIn(T) === null);

const folder = join(ROOT, 'mnt/ext1/homebrew/Horror'), app = join(ROOT, 'user/app', T), over = join(ROOT, 'data/homebrew/backports', T);
put(folder, GAME);
mkdirSync(join(ROOT, 'data/homebrew'), {recursive: true});
put(app, {'mount.lnk': '/mnt/ext1/homebrew/Horror'});
const untouched = list(folder);
let files = await p.gameFiles(T);
expect('the page sees what the game is here', files.kind === 'folder' && files.version === '01.000.000' && files.readable && files.shadowmount === false, files);

// --- in, updated, replaced, out ------------------------------------------------------------------------------
let serial = 0;
const steps = [];
const run = async (id, more = {}) => {
  const job = {id: ++serial, key: KEY, state: 'running', detail: {id: T, mod: id, name: c.modById(id).name, ...more}};
  feed.pickMod('ps5files', KEY, id);
  steps.length = 0;
  globalThis.__job = job;
  return p.installFileMod(job, g, (step, at) => steps.push([step, at]));
};
const left = () => readdirSync(join(DATA, 'ps5mods')).join();
await run('horror-vr');
expect('Install puts it in', c.stateOf(vr()).state === 'on' && list(over).length === 2 && readFileSync(join(over, 'data/a.pak')).equals(edited));
expect('through its steps in order', [...new Set(steps.map(s => s[0]))].join() === 'download,unpack,files', steps);
expect('and leaves only its record', left() === `${T}.txt`, left());
expect('its state is on the list', c.inPlay(g).map(m => m.id).join() === 'horror-vr' && c.marksOf(vr()).includes('here'));
served.mods['horror-vr'] = entry('Horror VR', two, {tag: 'v2'}); served.version = '2';
await feed.refreshFeed();
expect('a newer one is seen', c.hasUpdate(vr()) && c.marksOf(vr()).includes('update'));
await run('horror-vr');
expect('and goes in its place', !c.hasUpdate(vr()) && list(over).length === 1 && !existsSync(join(over, 'vr')));
expect('another mod would take its place', c.inItsPlace(hud())?.id === 'horror-vr');
await run('horror-hud');
expect('and does when it’s picked', c.stateOf(hud()).state === 'on' && c.stateOf(vr()).state === 'none' && list(over).length === 1 && existsSync(join(over, 'other/hud.bin')));
await p.removeFileMod({detail: {id: T, mod: 'horror-hud'}}, g, () => {});
expect('Remove takes it out', c.stateOf(hud()).state === 'none' && !existsSync(over) && left() === '');
expect('the game was never touched', list(folder).join() === untouched.join());

// --- what stops it -----------------------------------------------------------------------------------------------
const says = async (name, go, words) => { let why = 'it went in'; try { await go(); } catch (error) { why = error.message; } expect(name, why.includes(words), why); };
download = async () => { writeFileSync(packs.get(one.url), 'changed since'); };
served.mods['horror-vr'] = entry('Horror VR', one); served.version = '3';
await feed.refreshFeed();
const kept = readFileSync(packs.get(one.url));
await says('a pack changed since it was checked', () => run('horror-vr'), 'isn’t the one that was checked');
writeFileSync(packs.get(one.url), kept);
download = async () => {};
writeFileSync(join(folder, 'sce_sys/param.json'), param('01.002.000'));
calls = [];
await says('another version of the game, before anything is downloaded', () => run('horror-vr'), 'is made for game version 01.000.000. This console has 01.002.000');
expect('only a look was taken', calls.join() === 'modinfo' && left() === '');
writeFileSync(join(folder, 'sce_sys/param.json'), param('01.000.000'));
writeFileSync(join(folder, 'data/a.pak'), noise(1 << 20));
await says('another dump of the game', () => run('horror-vr'), 'data/a.pak isn’t the one this mod was made from');
writeFileSync(join(folder, 'data/a.pak'), pak);
download = async () => { globalThis.__job.state = 'failed'; };
await says('Stop during the download', () => run('horror-vr'), 'Cancelled');
download = async () => {};
expect('none of them left anything', left() === '' && !existsSync(over));
globalThis.__here.set(KEY, {kind: 'ps5', id: 'PPSA99002'});
expect('another region is told apart', p.fileModBlocker('Horror VR', one, 'PPSA99002', null).includes('works with PPSA99001'));
globalThis.__here.set(KEY, {kind: 'ps5', id: T});
expect('a package is told apart', p.fileModBlocker('Horror VR', one, T, {kind: 'package', version: '01.000.000'}).includes('an installed package') && !p.fileModBlocker('Horror HUD', rival, T, {kind: 'package', version: '01.000.000'}));

// cut off on its way in
await run('horror-vr');
const record = join(DATA, 'ps5mods', `${T}.txt`);
writeFileSync(record, readFileSync(record, 'utf8').replace('state on', 'state placing'));
rmSync(join(over, 'vr'), {recursive: true});
expect('one that didn’t finish says so', c.stateOf(vr()).state === 'off' && !c.marksOf(vr()).includes('here'));
await run('horror-vr');
expect('and Install again puts it right', c.stateOf(vr()).state === 'on' && list(over).length === 2);
rmSync(over, {recursive: true});
expect('a folder the player deleted is a mod that’s gone', c.stateOf(vr()).state === 'none');
rmSync(record);

// --- a game in an image -------------------------------------------------------------------------------------------
const image = join(ROOT, 'image'), mounted = join(ROOT, 'mnt/shadowmnt/Horror_1');
renameSync(folder, image);
put(app, {'mount.lnk': '/mnt/shadowmnt/Horror_1'});
put(join(ROOT, 'user/appmeta', T), {'param.json': param('01.000.000')});
const asked = [];
const smp = createServer((req, res) => {
  asked.push(req.url.split('/').pop());
  if (req.url.endsWith('/mount')) { mkdirSync(dirname(mounted), {recursive: true}); renameSync(image, mounted); }
  if (req.url.endsWith('/unmount')) renameSync(mounted, image);
  req.resume().on('end', () => res.end('{"status":0}'));
});
await new Promise(done => { smp.listen(0, '127.0.0.1', done); });
process.env.GV_SMP_PORT = String(smp.address().port);
files = await p.gameFiles(T);
expect('a game in an image needs Ghost VR to close', files.kind === 'image' && files.shadowmount === true && p.closesFor(one, files) && !p.closesFor(rival, files), files);
await says('which never happens unasked', () => run('horror-vr'), 'Install it from the mod’s own page');
expect('so it’s still open', exits === 0 && existsSync(image));
// The app is gone from here on: the tool's end is all that's waited for.
const closed = new Promise(done => { globalThis.__closed = done; });
globalThis.__closed = null;
const before = calls.length;
const going = run('horror-vr', {closes: true}).catch(() => {});
await new Promise(done => { const look = setInterval(() => { if (calls.length >= before + 2) { clearInterval(look); done(); } }, 5); });
await Promise.race([going, closed]);
expect('it closes, and the tool does the rest', exits === 1 && asked.join().endsWith('mount,unmount') && existsSync(image) && existsSync(join(over, 'vr/plugin.prx')), asked);
const result = join(DATA, 'ps5mods', `${T}.result.txt`);
expect('and leaves word of it', existsSync(result) || globalThis.__notes.length);
writeFileSync(result, 'ok horror-vr\n');
mkdirSync(join(DATA, 'ps5mods', `${T}.pack`), {recursive: true});
expect('which the next start reads once', JSON.stringify(p.finishFileMods()) === JSON.stringify([{id: T, state: 'ok', text: 'horror-vr'}]) && !p.finishFileMods().length && left() === `${T}.txt`, left());
writeFileSync(result, 'fail ShadowMount isn’t running\n');
expect('a failure with its reason', p.finishFileMods()[0].text === 'ShadowMount isn’t running');
writeFileSync(result, `busy ${Math.floor(Date.now() / 1000) - 5} 40 horror-vr\n`);
mkdirSync(join(DATA, 'ps5mods', `${T}.pack`), {recursive: true});
expect('one still going in is left alone', p.finishFileMods()[0].state === 'busy' && existsSync(join(DATA, 'ps5mods', `${T}.pack`)) && existsSync(result));
await says('and nothing else goes in beside it', () => run('horror-vr', {closes: true}), 'still going into Horror Game');
writeFileSync(result, `busy ${Math.floor(Date.now() / 1000) - 900} 40 horror-vr\n`);
expect('one that died with the console is cleaned up', p.finishFileMods()[0].state === 'fail' && left() === `${T}.txt`);

smp.close();
rmSync(temp, {recursive: true, force: true});
console.log(failed ? `ps5files: ${failed} FAILED` : 'ps5files: all passed');
process.exit(failed ? 1 : 0);
