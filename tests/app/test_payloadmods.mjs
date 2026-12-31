// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// PS5 payload mods (app/ghost-vr/src/data/payloadmods.js) on a simulated console (tests/app/vivr/sim_pm.mjs): GTA VI's
// Install VR gets VIVR's newest release from GitHub's list (recorded 2026-12-10, five releases), checks each file
// against GitHub's SHA-256, puts both payloads in Payload Manager's folder and its autoload, runs VIVR's real
// vr-enable (built for the Mac) against a stand-in app database through the simulated Payload Manager, and starts the
// resident launcher. Then: a reinstall, an update to a newer release, a tampered download, a game missing from the
// database, Payload Manager down, Remove VR, the live fixes' checks and the catalog's entry.
//   Release files: VIVR's real bytes when VIVR_RELEASE_DIR holds them (matched by GitHub's digest), else stand-ins
// (an ELF header and filler) with the recorded list's sizes and digests made to match them.
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync, writeFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {request as httpRequest} from 'node:http';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {attribute3, buildVrEnable, makeAppinfo, startSimPm} from './vivr/sim_pm.mjs';
import {remove} from './realremove.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const app = join(here, '../../app/ghost-vr/src');
const temp = mkdtempSync(join(tmpdir(), 'gv-payloadmods-'));
const root = join(temp, 'console');
const stubs = join(temp, 'stubs');
mkdirSync(stubs, {recursive: true});
const at = path => join(root, path);
const sha = bytes => createHash('sha256').update(bytes).digest('hex');
const later = ms => new Promise(resolve => { setTimeout(resolve, ms); });

// --- GitHub and the release files ----------------------------------------------------------------
const recorded = JSON.parse(readFileSync(join(here, 'samples/vivr-releases-2026-12-10.json'), 'utf8'));
const served = new Map();   // download URL -> bytes
const realDir = process.env.VIVR_RELEASE_DIR || '';
const realFiles = realDir && existsSync(realDir) ? readdirSync(realDir).map(name => readFileSync(join(realDir, name))) : [];
let real = 0;
const standIn = (tag, name) => Buffer.concat([Buffer.from([0x7f, 0x45, 0x4c, 0x46, 2, 1, 1, 9]),
  Buffer.from(`${tag} ${name} stand-in\n`.repeat(200))]);
function serve(release) {
  for (const asset of release.assets) {
    const want = asset.digest?.replace(/^sha256:/, '');
    let bytes = realFiles.find(file => sha(file) === want);
    if (bytes) real += 1;
    else {
      bytes = standIn(release.tag_name, asset.name);
      asset.size = bytes.length;
      asset.digest = `sha256:${sha(bytes)}`;
    }
    served.set(asset.browser_download_url, bytes);
  }
  return release;
}
let releases = recorded.map(release => serve(structuredClone(release)));
let githubStatus = 200;
const v024 = releases.find(release => release.tag_name === 'vr-v0.2.4');
const fileOf = (release, name) => served.get(release.assets.find(asset => asset.name === name).browser_download_url);

// --- PS5 React's services, as the app's code sees them -------------------------------------------
globalThis.__gvNotes = [];
globalThis.__gvDownloads = [];
globalThis.__gvRequests = [];
globalThis.__gvLive = {};
globalThis.__gvFs = {
  exists: path => existsSync(path),
  readFile: path => readFileSync(path, 'utf8'),
  writeFile: (path, text) => writeFileSync(path, text),
  mkdir: path => mkdirSync(path, {recursive: true}),
  remove,
  removeTree: path => rmSync(path, {recursive: true, force: true}),
  rename: (from, to) => renameSync(from, to),
  chmod: (path, mode) => chmodSync(path, mode),
  stat: path => { try { return {size: statSync(path).size}; } catch { return null; } },
};
const response = (status, body, url) => ({status, ok: status >= 200 && status < 300, url, headers: {},
  text: async () => body, json: async () => JSON.parse(body)});
globalThis.__gvHttp = {
  request: (url, options = {}) => {
    globalThis.__gvRequests.push({url, method: options.method || 'GET', headers: options.headers || {}});
    if (url.startsWith('https://api.github.com/')) {
      const list = url.startsWith('https://api.github.com/repos/thenayr/vivr/releases?') ? releases : null;
      return Promise.resolve(githubStatus !== 200 ? response(githubStatus, '{"message":"API rate limit exceeded"}', url)
        : list ? response(200, JSON.stringify(list), url) : response(404, '{}', url));
    }
    // localhost: a real HTTP request, as PS5 React's transport makes it (the transport owns Host)
    return new Promise((resolve, reject) => {
      const target = new URL(url);
      const req = httpRequest({host: target.hostname, port: target.port, path: target.pathname + target.search,
        method: options.method || 'GET', headers: options.headers || {}}, res => {
        let body = '';
        res.on('data', chunk => { body += chunk; });
        res.on('end', () => resolve(response(res.statusCode, body, url)));
      });
      req.on('error', error => reject(new Error(`Http.request: ${error.code === 'ECONNREFUSED' ? 'Could not connect to server' : error.message}`)));
      req.end(options.body);
    });
  },
};
// Downloads: the file comes whole or not at all, checked against its size and SHA-256 as PS5 React's worker does.
globalThis.__gvDownloadsApi = {
  enqueue: job => {
    globalThis.__gvDownloads.push(job);
    const listeners = new Set();
    const done = (async () => {
      await null;
      const bytes = served.get(job.url);
      if (!bytes) throw new Error('HTTP 404');
      if (job.expectedBytes && bytes.length !== job.expectedBytes) throw new Error('size does not match the expected size');
      if (job.sha256 && sha(bytes) !== job.sha256) throw new Error('SHA-256 does not match');
      writeFileSync(job.destination, bytes);
      for (const listener of listeners) listener({written: bytes.length, total: bytes.length});
    })();
    return {done, subscribe: listener => { listeners.add(listener); return () => listeners.delete(listener); }, cancel: () => {}};
  },
};
const files = {
  'core.mjs': "export const FileSystem = globalThis.__gvFs, Http = globalThis.__gvHttp, Downloads = globalThis.__gvDownloadsApi, Platform = {OS: 'macos'};",
  'state.mjs': "export const DATA_DIR = '/data/ghostvr', note = text => globalThis.__gvNotes.push(text), customGames = () => [];",
  'fixes.mjs': 'export const liveFix = (name, key) => globalThis.__gvLive[name]?.[key];',
  'works.mjs': 'export const playersSayWorks = () => false, worksVersion = () => 0;',
};
for (const [name, text] of Object.entries(files)) writeFileSync(join(stubs, name), text);
writeFileSync(join(stubs, 'theme.mjs'), readFileSync(join(app, 'theme.js'), 'utf8'));
const url = name => pathToFileURL(join(stubs, name)).href;
const appUrl = path => pathToFileURL(join(app, path)).href;
writeFileSync(join(stubs, 'payloadmods.mjs'), readFileSync(join(app, 'data/payloadmods.js'), 'utf8')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./fixes.js'", `'${url('fixes.mjs')}'`)
  .replace("import RECIPES from './payloadmods.json';", `import RECIPES from '${appUrl('data/payloadmods.json')}' with {type: 'json'};`));
writeFileSync(join(stubs, 'fixes-real.mjs'), readFileSync(join(app, 'data/fixes.js'), 'utf8')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`));
writeFileSync(join(stubs, 'catalog.mjs'), readFileSync(join(app, 'catalog/index.js'), 'utf8')
  .replace("import data from './catalog.json';", `import data from '${appUrl('catalog/catalog.json')}' with {type: 'json'};`)
  .replace("'./order.js'", `'${appUrl('catalog/order.js')}'`)
  .replace("'../theme.js'", `'${url('theme.mjs')}'`)
  .replace("'../data/works.js'", `'${url('works.mjs')}'`)
  .replace("'../data/state.js'", `'${url('state.mjs')}'`));
const m = await import(url('payloadmods.mjs'));
const {checkFixes} = await import(url('fixes-real.mjs'));
const catalog = await import(url('catalog.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const KEY = 'ps5:PPSA38500';
const recipe = m.PAYLOAD_MODS[KEY];
const game = {k: KEY, n: 'Grand Theft Auto VI', t: 'ps5vr'};
const elf = asset => at(`${m.folderOf(asset)}/${asset}`);
const read = path => { try { return readFileSync(at(path), 'utf8'); } catch { return ''; } };
async function run(fn, id = 'PPSA38500') {
  const steps = [];
  const job = {detail: {id}, stop: null};
  try {
    const out = await fn(job, game, (step, progress) => steps.push([step, progress]));
    return {out, steps, error: null};
  } catch (error) {
    return {out: null, steps, error};
  }
}
const order = steps => steps.map(([step]) => step).filter((step, i, all) => step !== all[i - 1]).join(' ');

// --- the recipe, the live fixes' checks and the catalog ------------------------------------------
expect('its report takes VIVR\'s loader reports and VR logs, and lifts the VR lines into context.txt (726)',
  JSON.stringify(recipe.report.map(one => one.log)) === JSON.stringify(['/data/vivr/ps5-fg-loader-prev.txt', '/data/vivr/ps5-fg-loader.txt', '/data/vivr/ps5-vr.txt', '/data/vivr/ps5-vr-prev.txt'])
  && ['launch: ', 'VR: the game', 'headset: '].every(start => recipe.context.includes(start)));
expect('the recipe: VIVR for PPSA38500, every PS5 ID of the game listed, the mod\'s IDs among them',
  recipe.mod === 'VIVR' && recipe.repo === 'thenayr/vivr' && recipe.titles.every(id => recipe.ids.includes(id)) && recipe.ids.includes('PPSA01547'));
const bundled = checkFixes({version: 't', payloadmods: {[KEY]: recipe}});
expect('the live fixes keep the bundled recipe as it is', JSON.stringify(bundled.fixes.payloadmods[KEY]) === JSON.stringify(recipe) && bundled.dropped === 0);
const bad = [
  ['a log in Payload Manager\'s folder', {...recipe, resident: {...recipe.resident, log: '/data/pldmgr/autoload.txt'}}],
  ['a path out of its folder', {...recipe, once: {...recipe.once, undo: '/data/vivr/../ghostvr/x'}}],
  ['files in two folders', {...recipe, resident: {...recipe.resident, lock: '/data/other/ps5-fg-auto.pid'}}],
  ['a payload that isn\'t <name>.elf', {...recipe, once: {...recipe.once, asset: '../vr-enable.elf'}}],
  ['a repo that isn\'t owner/name', {...recipe, repo: 'https://evil.example/x'}],
  ['a title that isn\'t a PS5 ID', {...recipe, titles: ['CUSA12392']}],
  ['an unknown field', {...recipe, run: 'rm -rf /'}],
  ['a one-time step nobody could undo', {...recipe, once: {asset: 'vr-enable.elf', log: recipe.once.log, done: ['x'], ok: ['x']}}],
  ['a report log out of its folder', {...recipe, report: [{log: '/data/ghostvr/app.log', as: 'mod-app.log'}]}],
  ['a report log with no path', {...recipe, report: [{as: 'mod-x.log'}]}],
  ['a report log under the one-time step\'s name', {...recipe, report: [{log: '/data/vivr/x.txt', as: 'mod-setup.log'}]}],
  ['a report log under a name the site wouldn\'t pass on', {...recipe, report: [{log: '/data/vivr/x.txt', as: 'loader.txt'}]}],
  ['two report logs under one name', {...recipe, report: [{log: '/data/vivr/x.txt', as: 'mod-x.log'}, {log: '/data/vivr/y.txt', as: 'mod-x.log'}]}],
];
for (const [what, entry] of bad) {
  expect(`the live fixes drop a payload mod with ${what}`, checkFixes({version: 't', payloadmods: {[KEY]: entry}}).dropped === 1);
}
expect('the live fixes drop a payload mod under a key that isn\'t a PS5 game', checkFixes({version: 't', payloadmods: {'ps4:CUSA12392': recipe}}).dropped === 1);
const entry = catalog.gameByKey(KEY);
expect('the catalog has GTA VI as a PS VR2 game with VIVR as its way in, credited, with the store\'s art',
  entry && entry.n === 'Grand Theft Auto VI' && entry.t === 'ps5vr' && entry.m?.includes('mod')
  && entry.i.ps5.join() === recipe.ids.join() && entry.x?.[0]?.join() === 'VIVR,thenayr,https://github.com/thenayr/vivr'
  && entry.a === recipe.art.join('|'));
expect('every PS5 ID of the game finds it', recipe.ids.every(id => catalog.gameByPs5(id) === entry));
expect('it is in the PS VR2 list and the VR mods list', catalog.gamesOfType('ps5vr').includes(entry) && catalog.gamesOfType('mod').includes(entry));
expect('the VR mods list still has every PC mod game, the PS5 games a mod brings, and nothing else new',
  catalog.gamesOfType('mod').filter(item => item.t !== 'ps5vr').every(item => item.t === 'mod') && catalog.gamesOfType('mod').length === 10
  && catalog.gamesOfType('mod').filter(item => item.t === 'ps5vr').map(item => item.k).sort().join() === 'ps5:PPSA04405,ps5:PPSA38500,ps5:PPSA73642,ps5:PPSA98720');
// Home's shelf and the Library's list "UEVR and VR mods" (Discord suggestion 12-12): every UEVR game and every VR mod,
// once each, in library order; the other lists are their type's own.
{
  const shared = catalog.gamesOfList('uevr'), keys = new Set(shared.map(item => item.k));
  const wanted = new Set([...catalog.gamesOfType('uevr'), ...catalog.gamesOfType('mod')].map(item => item.k));
  expect('the UEVR list holds every UEVR game and every VR mod, GTA VI with them, each once',
    keys.size === shared.length && keys.size === wanted.size && [...wanted].every(key => keys.has(key)) && keys.has(KEY));
  expect('the UEVR list is in library order', shared.every((item, i) => !i || catalog.byStanding(shared[i - 1], item) <= 0));
  expect('a list of one type is that type\'s', catalog.gamesOfList('openvr') === catalog.gamesOfType('openvr'));
  const match = catalog.nameMatcher('grand  AUTO');
  expect('the Library search matches every word, any case and spacing, and knows what starts with the first',
    match(entry) && match.starts(entry) && !catalog.nameMatcher('vice city')(entry) && catalog.nameMatcher('  ') === null);
}

// --- small pieces --------------------------------------------------------------------------------
expect('firmware numbers: 13.60 from "13.600.001" and "13.60", 9.60 from "09.600.000"',
  m.firmwareOf('13.600.001') === '13.60' && m.firmwareOf('13.60') === '13.60' && m.firmwareOf('09.600.000') === '9.60' && m.firmwareOf('x') === null);
expect('firmware: 14.40 is named, 13.60 and an unknown one are not', m.firmwareMismatch(recipe, '14.400.000') === '14.40'
  && m.firmwareMismatch(recipe, '13.600.001') === null && m.firmwareMismatch(recipe, null) === null);
expect('Payload Manager\'s places: local/<name>/<name>.elf, autoload line local/<name>',
  m.folderOf('ps5-vi-vr-auto.elf') === '/data/pldmgr/payloads/local/ps5-vi-vr-auto' && m.entryOf('vr-enable.elf') === 'local/vr-enable');

// --- the console ---------------------------------------------------------------------------------
mkdirSync(at('/data/pldmgr/payloads/local/tgovr'), {recursive: true});
writeFileSync(at('/data/pldmgr/payloads/local/tgovr/tgovr.elf'), standIn('tgovr', 'tgovr.elf'));
mkdirSync(at('/data/pldmgr/payloads/local/vivr-old'), {recursive: true});
writeFileSync(at('/data/pldmgr/payloads/local/vivr-old/ps5-vi-vr-auto.elf'), standIn('old', 'ps5-vi-vr-auto.elf'));
writeFileSync(at('/data/pldmgr/autoload.txt'), 'local/kstuff\n!3000\nlocal/tgovr\nlocal/vivr-old\n');
const APPINFO = [['PPSA38500', 'TITLE', 'Grand Theft Auto VI'], ['PPSA38500', 'ATTRIBUTE3', '8192'], ['PPSA09555', 'ATTRIBUTE3', '1024']];
makeAppinfo(root, APPINFO);
const vrEnable = buildVrEnable(root, join(temp, 'vr-enable-build'));
let pm = await startSimPm({root, vrEnable});
m.setPayloadEnv({root, pm: `http://127.0.0.1:${pm.port}`});

// --- releases ------------------------------------------------------------------------------------
const newest = await m.newestRelease(recipe);
expect('the newest release is vr-v0.2.4, both files with GitHub\'s SHA-256', newest.tag === 'vr-v0.2.4'
  && newest.files['vr-enable.elf'].sha256 === sha(fileOf(v024, 'vr-enable.elf'))
  && newest.files['ps5-vi-vr-auto.elf'].sha256 === sha(fileOf(v024, 'ps5-vi-vr-auto.elf')));
const later1 = (tag, extra) => ({...structuredClone(v024), tag_name: tag, published_at: '2026-12-12T00:00:00Z', ...extra});
releases = [later1('vr-v9-draft', {draft: true}), later1('vr-v9-pre', {prerelease: true}),
  later1('vr-v9-notes', {assets: [v024.assets[0]]}), ...releases];
expect('a draft, a pre-release and a release without both files are passed over', (await m.newestRelease(recipe)).tag === 'vr-v0.2.4');
releases = releases.slice(3);
githubStatus = 403;
let error = null;
try { await m.newestRelease(recipe); } catch (caught) { error = caught; }
expect('GitHub\'s hourly limit gets its own message', /hourly limit/.test(error?.message || ''));
expect('a page that can\'t ask GitHub gets null, not an error', await m.lookNewest(recipe, true) === null);
githubStatus = 200;

// --- install -------------------------------------------------------------------------------------
let result = await run(m.installPayloadMod, 'PPSA01547');
expect('another copy of the game (PPSA01547): refused before anything downloads', /works with PPSA38500 only/.test(result.error?.message || '')
  && globalThis.__gvDownloads.length === 0);
m.setPayloadEnv({root: join(temp, 'bare')});
result = await run(m.installPayloadMod);
expect('no Payload Manager on the console: says so, nothing downloads', result.error?.message === m.PM_MISSING && globalThis.__gvDownloads.length === 0);
m.setPayloadEnv({root});

expect('before: not installed', !m.modStatus(recipe).installed && !m.pmState(recipe).autoload);
result = await run(m.installPayloadMod);
expect('Install VR: no error', !result.error || console.log(result.error));
expect('the job walks download, verify, Install VR, start', order(result.steps) === 'download verify vr start');
expect('both files are in Payload Manager\'s folder, byte for byte the release\'s',
  sha(readFileSync(elf('vr-enable.elf'))) === sha(fileOf(v024, 'vr-enable.elf'))
  && sha(readFileSync(elf('ps5-vi-vr-auto.elf'))) === sha(fileOf(v024, 'ps5-vi-vr-auto.elf')));
expect('each has the meta.json Payload Manager lists it by', ['vr-enable.elf', 'ps5-vi-vr-auto.elf'].every(asset =>
  JSON.parse(read(`${m.folderOf(asset)}/meta.json`)).filename === asset));
expect('autoload: the launcher last, the hand-uploaded copy\'s line gone, the rest kept',
  read('/data/pldmgr/autoload.txt') === 'local/kstuff\n!3000\nlocal/tgovr\nlocal/ps5-vi-vr-auto\n');
expect('vr-enable ran (VIVR\'s own code): GTA VI is a PS VR2 app, its other bits kept, other games untouched',
  attribute3(root, 'PPSA38500').join() === String(8192 | 0x400) && attribute3(root, 'PPSA09555').join() === '1024');
expect('vr-enable backed the database up first and said so', readdirSync(at('/data/vivr/ps5-vi-vr')).some(name => /^appinfo-\d{8}-\d{6}\.db$/.test(name))
  && read('/data/vivr/ps5-vi-vr/vr-enable.txt').includes('quick_check: ok')
  && read('/notifications.txt').includes('VR enable: done - the game is a PS VR2 app'));
expect('Payload Manager started vr-enable first, then the launcher', pm.loads.join() ===
  '/data/pldmgr/payloads/local/vr-enable/vr-enable.elf,/data/pldmgr/payloads/local/ps5-vi-vr-auto/ps5-vi-vr-auto.elf');
expect('the launcher is resident', pm.running().length === 1 && read('/data/vivr/ps5-fg-auto.txt').includes('resident (payload'));
expect('every request to Payload Manager carried its two headers', globalThis.__gvRequests.filter(item => item.url.includes('/loadpayload:'))
  .every(item => item.method === 'POST' && item.headers['X-PLDMGR-Request'] === '1' && item.headers.Origin === `http://127.0.0.1:${pm.port}`));
let status = m.modStatus(recipe);
expect('status: installed, vr-v0.2.4, in autoload', status.installed && status.tag === 'vr-v0.2.4' && m.pmState(recipe).autoload);
expect('the download folder is gone', !existsSync(at('/data/ghostvr/payloadmods/vivr/vr-v0.2.4')));
expect('no update offered for the release that is installed', m.newerThan(status, await m.lookNewest(recipe, true)) === null);

// --- reinstall (the same release): vr-enable finds nothing to do, the launcher takes over from itself ---
result = await run(m.installPayloadMod);
await later(250);
expect('Reinstall VR: no error', !result.error || console.log(result.error));
expect('vr-enable\'s "nothing to do: already set" counts as done', read('/data/vivr/ps5-vi-vr/vr-enable.txt').includes('nothing to do: already set'));
expect('the new launcher replaced the running one: one resident', pm.running().length === 1 && pm.launchers.length === 2
  && read('/data/vivr/ps5-fg-auto.txt').includes('replaced the running launcher'));
expect('the replaced files stay as .previous, the autoload line is there once', existsSync(`${elf('ps5-vi-vr-auto.elf')}.previous`)
  && read('/data/pldmgr/autoload.txt').split('\n').filter(line => line === 'local/ps5-vi-vr-auto').length === 1);

// --- an update ----------------------------------------------------------------------------------
const v025 = serve({...structuredClone(v024), tag_name: 'vr-v0.2.5', published_at: '2026-12-11T09:00:00Z',
  html_url: 'https://github.com/thenayr/vivr/releases/tag/vr-v0.2.5',
  assets: v024.assets.map(asset => ({...asset, browser_download_url: asset.browser_download_url.replace('vr-v0.2.4', 'vr-v0.2.5'), digest: ''}))});
releases = [v025, ...releases];
const offered = m.newerThan(m.modStatus(recipe), await m.lookNewest(recipe, true));
expect('a newer release is offered (Update VR)', offered?.tag === 'vr-v0.2.5');
result = await run(m.installPayloadMod);
expect('Update VR: no error', !result.error || console.log(result.error));
status = m.modStatus(recipe);
expect('now vr-v0.2.5, its files in place, the vr-v0.2.4 launcher kept as .previous', status.tag === 'vr-v0.2.5'
  && sha(readFileSync(elf('ps5-vi-vr-auto.elf'))) === sha(fileOf(v025, 'ps5-vi-vr-auto.elf'))
  && sha(readFileSync(`${elf('ps5-vi-vr-auto.elf')}.previous`)) === sha(fileOf(v024, 'ps5-vi-vr-auto.elf')));
expect('nothing newer is offered after the update', m.newerThan(status, await m.lookNewest(recipe, true)) === null);
const byHand = {installed: true, tag: '', published: ''};
expect('files put there by hand: the newest is offered', m.newerThan(byHand, await m.lookNewest(recipe))?.tag === 'vr-v0.2.5');

// --- how the last session ended (the launcher's own line) ------------------------------------------
writeFileSync(at('/data/vivr/ps5-fg-auto.txt'), `${read('/data/vivr/ps5-fg-auto.txt')}12:00:01 cycle 1: the game started (pid 90)\n`
  + '12:40:12 cycle 1: the game closed (frame generation ran)\n');
expect('last session: "frame generation ran"', m.lastSession(recipe) === 'frame generation ran');

// --- a tampered download: nothing is placed ------------------------------------------------------
const v026 = serve({...structuredClone(v025), tag_name: 'vr-v0.2.6', published_at: '2026-12-12T09:00:00Z',
  assets: v025.assets.map(asset => ({...asset, browser_download_url: asset.browser_download_url.replace('vr-v0.2.5', 'vr-v0.2.6'), digest: ''}))});
served.set(v026.assets[1].browser_download_url, Buffer.from('not what GitHub listed'));
releases = [v026, ...releases];
const loadsBefore = pm.loads.length;
result = await run(m.installPayloadMod);
expect('a file that doesn\'t match GitHub\'s SHA-256: the install stops', /SHA-256|size/.test(result.error?.message || ''));
expect('… and the installed files and record stay vr-v0.2.5, nothing started', m.modStatus(recipe).tag === 'vr-v0.2.5'
  && sha(readFileSync(elf('ps5-vi-vr-auto.elf'))) === sha(fileOf(v025, 'ps5-vi-vr-auto.elf')) && pm.loads.length === loadsBefore);
releases = releases.slice(1);

// --- the game isn't in the app database: vr-enable's reason, the launcher not started --------------
makeAppinfo(root, APPINFO.filter(([title]) => title !== 'PPSA38500'));
result = await run(m.installPayloadMod);
expect('game missing from the database: vr-enable\'s own reason, the launcher not started',
  /vr-enable\.elf: the game \(PPSA38500\) is not in the database/.test(result.error?.message || '')
  && !pm.loads.slice(loadsBefore).some(path => path.endsWith('ps5-vi-vr-auto.elf')));
makeAppinfo(root, APPINFO);
result = await run(m.installPayloadMod);
expect('with the game back, Install VR works again', !result.error && attribute3(root, 'PPSA38500').join() === String(8192 | 0x400));

// --- Payload Manager down -----------------------------------------------------------------------
await pm.close();
result = await run(m.installPayloadMod);
expect('Payload Manager not answering: says so', result.error?.message === m.PM_DOWN);
result = await run(m.removePayloadMod);
expect('Remove VR with Payload Manager down: says so and removes nothing', result.error?.message === m.PM_DOWN
  && m.modStatus(recipe).installed && m.pmState(recipe).autoload && attribute3(root, 'PPSA38500').join() === String(8192 | 0x400));
pm = await startSimPm({root, vrEnable});
m.setPayloadEnv({pm: `http://127.0.0.1:${pm.port}`});
result = await run(m.installPayloadMod);   // the new Payload Manager has a launcher running again
expect('Payload Manager back: Install VR works', !result.error && pm.running().length === 1);

// --- Remove VR ----------------------------------------------------------------------------------
result = await run(m.removePayloadMod);
await later(300);
expect('Remove VR: no error, the one-time step undone, the launcher asked to stop', !result.error && result.out?.undone && result.out?.stopped);
expect('vr-enable cleared the PS VR2 bit (VIVR\'s undo), its other bits kept', attribute3(root, 'PPSA38500').join() === '8192'
  && read('/notifications.txt').includes('the game is a flat app again'));
expect('the undo marker is gone again, so a new install sets the bit', !existsSync(at(recipe.once.undo)));
expect('the launcher ended (its stop file, a lock not its own)', pm.running().length === 0
  && read('/data/vivr/ps5-fg-auto.txt').includes('a newer launcher took over - exiting'));
expect('both payloads gone from Payload Manager, its autoload without them, the rest kept',
  !existsSync(at(m.folderOf('vr-enable.elf'))) && !existsSync(at(m.folderOf('ps5-vi-vr-auto.elf')))
  && read('/data/pldmgr/autoload.txt') === 'local/kstuff\n!3000\nlocal/tgovr\n' && existsSync(at('/data/pldmgr/payloads/local/tgovr/tgovr.elf')));
expect('VIVR\'s own settings and logs stay', existsSync(at('/data/vivr/ps5-vi-vr/vr-enable.txt')) && !m.modStatus(recipe).installed);
result = await run(m.removePayloadMod);
expect('Remove VR again, with nothing installed: fine', !result.error && result.out && !result.out.stopped);
result = await run(m.installPayloadMod);
expect('and Install VR after a removal: the bit and the launcher come back', !result.error
  && attribute3(root, 'PPSA38500').join() === String(8192 | 0x400) && pm.running().length === 1);

// --- a mod of one payload, with no one-time step and no log ---------------------------------------
await run(m.removePayloadMod);
const one = {game: recipe.game, ids: recipe.ids, titles: recipe.titles, mod: 'One', by: 'maker', page: 'https://github.com/thenayr/vivr', repo: recipe.repo,
  resident: {asset: 'one.elf'}};
expect('the live fixes take a mod of one payload', checkFixes({version: 't', payloadmods: {[KEY]: one}}).dropped === 0);
globalThis.__gvLive = {payloadmods: {[KEY]: one}};
const oneBytes = Buffer.concat([Buffer.from([0x7f, 0x45, 0x4c, 0x46, 2, 1, 1, 9]), Buffer.from('one')]);
served.set('https://github.com/thenayr/vivr/releases/download/one/one.elf', oneBytes);
releases = [{tag_name: 'one', published_at: '2026-12-16T09:00:00Z', draft: false, prerelease: false, html_url: 'https://github.com/thenayr/vivr',
  assets: [{name: 'one.elf', size: oneBytes.length, digest: `sha256:${sha(oneBytes)}`, browser_download_url: 'https://github.com/thenayr/vivr/releases/download/one/one.elf'}]}];
pm.loads.length = 0;
result = await run(m.installPayloadMod);
expect('a mod of one payload installs, is started and starts with the console', !result.error && m.modStatus(one).installed && m.modStatus(one).tag === 'one'
  && pm.loads.length === 1 && pm.loads[0].endsWith('/one/one.elf') && m.pmState(one).autoload);
expect('… with no last session to tell', m.lastSession(one) === null);
result = await run(m.removePayloadMod);
expect('… and comes out again', !result.error && !m.modStatus(one).installed && !m.pmState(one).autoload && !existsSync(at(m.folderOf('one.elf'))));

await pm.close();
rmSync(temp, {recursive: true, force: true});
console.log(`release files: ${real ? `${real} real VIVR files from ${realDir}` : 'stand-ins (set VIVR_RELEASE_DIR to use VIVR\'s real files)'}`);
console.log(failed ? `${failed} failed` : 'all passed');
process.exit(failed ? 1 : 0);
