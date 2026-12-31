// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The community mods (app/ghost-vr/src/data/modfeed.js and community.js) with the app's real data and stand-ins only
// for the console: every mod the app already installed is listed once with its maker and still installs by the very
// same recipe; a feed mod joins, is claimed, picked, pulled; a bad one is dropped alone.
import {existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join, relative} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const src = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src');
const temp = mkdtempSync(join(tmpdir(), 'gv-community-'));
const out = join(temp, 'src');
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };

// The real modules, with what only a console has replaced.
const FAKE = {
  '@ps5-react/core': `export const FileSystem = globalThis.__fs, Http = globalThis.__http, Downloads = {}, Archives = {}, BackHandler = {}, Platform = {OS: 'ps5'};`,
  'data/state.js': `export const DATA_DIR = '/data/ghostvr', note = t => globalThis.__notes.push(t), prefs = {}, customGames = () => [];
    export const setPref = (k, v) => { prefs[k] = v; };`,
  'data/engine.js': 'export const tool = async () => ({});',
  'data/drives.js': 'export const needSpace = () => {};',
  'data/works.js': 'export const playersSayWorks = k => globalThis.__works.has(k), worksVersion = () => globalThis.__works.size;',
  'data/sharefix.js': 'export const fixIsOn = (fix, game, info) => Boolean(info && info.args === fix.args);',
  'data/console.js': `export const installInfo = g => globalThis.__here.get(g?.k) || null; export const installedGames = () => globalThis.__games();`,
};
const write = (rel, text) => { const to = join(out, rel); mkdirSync(dirname(to), {recursive: true}); writeFileSync(to, text); };
write('package.json', '{"type": "module"}');
for (const [name, text] of Object.entries(FAKE)) write(name.startsWith('@') ? 'core.js' : name, text);
for (const rel of ['theme.js', 'catalog/index.js', 'catalog/order.js', ...readdirSync(join(src, 'data')).filter(n => /^(fixes|modfeed|community|payloadmods|titlemods|ps5files|mods|uevr)\.js$/.test(n)).map(n => `data/${n}`)]) {
  const up = relative(dirname(join(out, rel)), join(out, 'core.js'));
  write(rel, readFileSync(join(src, rel), 'utf8').replace(/'@ps5-react\/core'/g, `'${up.startsWith('.') ? up : `./${up}`}'`)
    .replace(/(import \w+ from '[^']+\.json')/g, "$1 with {type: 'json'}"));
}
for (const name of ['payloadmods', 'apps', 'modrecipes', 'uevrpacks', 'titlemods', 'uevrcredits', 'modabout', 'nexusrecipes', 'diskmods']) write(`data/${name}.json`, readFileSync(join(src, `data/${name}.json`)));
write('catalog/catalog.json', readFileSync(join(src, 'catalog/catalog.json')));

const files = new Map();
globalThis.__notes = [];
globalThis.__works = new Set();
globalThis.__here = new Map();
globalThis.__fs = {readFile: p => { if (!files.has(p)) throw new Error('none'); return files.get(p); }, writeFile: (p, t) => files.set(p, t),
  mkdir() {}, rename: (a, b) => { files.set(b, files.get(a)); files.delete(a); }, exists: p => files.has(p) || [...files.keys()].some(k => k.startsWith(`${p}/`)), readDir: () => []};
let served = null;
globalThis.__http = {request: async () => ({ok: Boolean(served), json: async () => structuredClone(served)})};
const load = rel => import(pathToFileURL(join(out, rel)).href);

const catalog = await load('catalog/index.js');
globalThis.__games = () => [...globalThis.__here.keys()].map(catalog.gameByKey).filter(Boolean);
const feed = await load('data/modfeed.js');
const c = await load('data/community.js');
const {payloadMod} = await load('data/payloadmods.js');
const {modRecipe} = await load('data/mods.js');
const {uevrPack} = await load('data/uevr.js');
const {modSetFor} = await load('data/titlemods.js');
const json = name => JSON.parse(readFileSync(join(src, `data/${name}.json`), 'utf8'));
const PAYLOADS = json('payloadmods'), APPS = json('apps'), RECIPES = json('modrecipes'), PACKS = json('uevrpacks'), SETS = json('titlemods'), DISK = json('diskmods');

// --- what the app already installs -----------------------------------------------------------------
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
const all = c.allMods();
const inCatalog = keys => keys.filter(catalog.gameByKey);
const want = inCatalog(Object.keys(PAYLOADS)).length + inCatalog(Object.keys(APPS)).length + inCatalog(Object.keys(RECIPES)).length + inCatalog(Object.keys(PACKS)).length + Object.keys(SETS).length + Object.keys(DISK).length;
const FOUND = JSON.parse(readFileSync(join(src, 'data/nexusrecipes.json')));
const sent = () => feed.feedMods().filter(mod => !mod.found);   // the site's, without the app's own finds
expect(`every mod the app installs is listed once (${all.length})`, all.length === want + Object.keys(FOUND).length && new Set(all.map(m => m.id)).size === all.length);
expect('every one names its maker', all.every(m => m.by && m.maker && m.name && m.game));
expect('every one still installs by the app’s own recipe', inCatalog(Object.keys(PAYLOADS)).every(k => same(payloadMod(catalog.gameByKey(k)), PAYLOADS[k]))
  && inCatalog(Object.keys(RECIPES)).every(k => same(modRecipe(catalog.gameByKey(k)), RECIPES[k]))
  && inCatalog(Object.keys(PACKS)).every(k => same(uevrPack(catalog.gameByKey(k)), PACKS[k])) && modSetFor('CUSA12392').name === 'astrobot-dualsense');
{
  const mod = c.modById('re7-vr-mode'), ps5 = catalog.gameByKey('ps5:PPSA04405'), pc = catalog.gameByKey('steam:418370');
  expect('Resident Evil 7’s VR mode is SazanOFF’s, for the PS5 game', mod.by === 'SazanOFF' && mod.kind === 'ps5files' && mod.game === ps5 && mod.versions.join() === '01.000.004' && mod.tag === 'v1.1');
  expect('it’s on the page of every version of the game', [ps5, pc, catalog.gameByKey('ps4:CUSA03962')].every(g => c.modsFor(g).includes(mod)));
  expect('the PC version still leads and works', ps5.head === pc && catalog.statusOf(pc) === 'works' && catalog.GAMES.includes(pc) && catalog.gameByPs5('PPSA04405') === ps5);
  expect('with his own pages, on his page as well', ['telegram', 'vk', 'youtube', 'donate'].every(name => mod.makerLinks[name].startsWith('https://')) && same(c.makerOf('sazanoff').links, mod.makerLinks));
  expect('it goes in with its game while nobody else’s is picked', c.goesIn(mod));
}
expect('profile makers are credited by name', c.modById('uevr-steam-1013140')?.by === 'markmon' && c.makers().length > 100);
expect('a whole-game mod leads Popular before anything is counted', c.modRows()[0].key === 'popular' && c.modRows()[0].mods[0].id === 'vivr');
expect('no empty rows', c.modRows().every(row => row.mods.length) && !c.modRows().some(row => row.key === 'fixes' || row.key === 'yours'));
expect('the Library list has each game once', new Set(c.moddedGames().map(g => g.k)).size === c.moddedGames().length && c.moddedGames().length > 450);
globalThis.__here.set('steam:1465360', {kind: 'pc', method: 'mod', path: '/x'});
expect('a game on this console brings its mod to the top', c.modRows()[0].key === 'yours' && c.modRows()[0].mods[0].id === 'snowrunner-vr');
expect('and the mod shows as in place', c.stateOf(c.modById('snowrunner-vr')).state === 'on');

// --- the feed --------------------------------------------------------------------------------------
const sha = 'a'.repeat(64);
const vivr = {...structuredClone(PAYLOADS['ps5:PPSA38500']), tag: 'vr-v0.3.0', pins: [{asset: 'vr-enable.elf', sha256: sha}]};
const cyber = {name: 'CyberpunkVR Port', by: 'dariulone', maker: 'dariulone', kind: 'pcfiles', games: ['steam:1091500'], summary: 'Night City in VR',
  links: {source: 'https://github.com/dariulone/cyberpunk-vr-port', discord: 'javascript:alert(1)'}, pop: 900, updated: '2026-12-10',
  install: {mod: 'CyberpunkVR Port', by: 'dariulone', exe: 'Cyberpunk2077.exe', vr: 'openxr', parts: [{repo: 'dariulone/cyberpunk-vr-port', asset: '^mod\\.zip$', tag: 'v1', sha256: sha}]}};
const good = {
  schema: 1, version: 'one',
  mods: {
    vivr: {name: 'VIVR', by: 'thenayr', maker: 'thenayr', kind: 'payload', games: ['ps5:PPSA38500'], install: vivr, banner: 'https://theghostonline.dev/gvr/mods/vivr/banner.jpg', links: {donate: 'https://buymeacoffee.com/x'}, pop: 5000, updated: '2026-12-12'},
    cyberpunk: cyber,
    'snow-two': {name: 'SnowRunner Other', by: 'someone', kind: 'pcfiles', games: ['steam:1465360'], install: {...cyber.install, exe: 'SnowRunner.exe', parts: [{repo: 'someone/other', asset: 'x.zip'}]}},
    'race-kit': {name: 'Race Kit', by: 'maker', kind: 'payload', games: ['ps5:PPSA77777'], install: {...vivr, repo: 'maker/race', titles: ['PPSA77777'], tag: undefined, pins: undefined}},
    'bad-path': {...cyber, games: ['steam:550'], install: {...cyber.install, exe: '../../system/x.exe'}},
    'bad-host': {name: 'Set', by: 'x', kind: 'ps4files', games: ['ps4:x'], install: {label: 'x', titles: ['CUSA12392'], url: 'https://evil.example/x.zip', bytes: 1, sha256: sha}},
    'bad-field': {...cyber, games: ['steam:550'], install: {...cyber.install, run: 'rm -rf /'}},
    'Bad Id': cyber,
    'no-maker': {...cyber, by: '  '},
  },
  games: [{k: 'ps5:PPSA77777', n: 'Race Game', ids: ['PPSA77777'], y: 2025, art: ['ap/rnd/202501/0101/abc.png']}, {k: 'ps5:PPSA1', n: 'x', ids: ['../etc']}],
  makers: {thenayr: {name: 'thenayr', avatar: 'https://avatars.githubusercontent.com/u/1?v=4', links: {discord: 'https://discord.gg/VaUjGK9N9A'}}},
  stats: {'Timguin-87/Snowrunner-VR': {tag: 'v0.6', updated: '2026-12-15', pop: 1234}},
  pulled: {'old-mod': 'Its maker took it down.'},
};
delete good.mods['race-kit'].install.tag; delete good.mods['race-kit'].install.pins;
served = good;
await feed.refreshFeed();
expect('the five bad entries are dropped and only they are', sent().length === 4 && globalThis.__notes.some(n => n.includes('5 dropped')));
expect('a claimed mod is listed once, as its maker wrote it', c.allMods().filter(m => m.game.k === 'ps5:PPSA38500').length === 1 && c.modById('vivr').banner && !c.modById('vivr').own);
expect('and installs the release it was checked with', payloadMod(catalog.gameByKey('ps5:PPSA38500')).tag === 'vr-v0.3.0');
expect('a link that isn’t https is left out', !c.modById('cyberpunk').links.discord && c.modById('cyberpunk').links.source);
const cp = catalog.gameByKey('steam:1091500');
expect('a held-back game with a mod now installs it', cp.t === 'mod' && !cp.w && modRecipe(cp).mod === 'CyberpunkVR Port');
expect('and is in the VR mods list', catalog.gamesOfList('uevr').includes(cp));
const race = catalog.gameByKey('ps5:PPSA77777');
expect('a PS5 game only the feed knows is added', race?.n === 'Race Game' && catalog.gameByPs5('PPSA77777') === race && payloadMod(race)?.repo === 'maker/race' && catalog.search('race game').includes(race));
expect('a feed game with a bad id is not', !catalog.gameByKey('ps5:PPSA1'));
expect('downloads the site counted sort the rows', c.modRows().find(r => r.key === 'popular').mods.slice(0, 3).map(m => m.id).join() === 'vivr,snowrunner-vr,cyberpunk');
expect('a mod updated lately is in New and updated', c.modRows(new Date('2026-12-17')).find(r => r.key === 'new').mods[0].id === 'snowrunner-vr');
expect('its maker has a page with their own links', c.makerOf('thenayr').links.discord === 'https://discord.gg/VaUjGK9N9A' && c.makerOf('thenayr').mods.length === 1);

// two mods for one game
const snow = catalog.gameByKey('steam:1465360');
expect('a second mod for a game leaves the app’s own in place', same(modRecipe(snow), RECIPES['steam:1465360']) && c.modsFor(snow).length === 2);
feed.pickMod('pcfiles', 'steam:1465360', 'snow-two');
expect('until the player picks it', c.goesIn(c.modById('snow-two')) && !c.goesIn(c.modById('snowrunner-vr')) && modRecipe(snow).parts[0].repo === 'someone/other' && c.modsFor(snow).length === 2);
expect('picked but not installed, the app’s own is still the one that’s in', c.stateOf(c.modById('snow-two')).state === 'none' && c.stateOf(c.modById('snowrunner-vr')).state === 'on'
  && c.inItsPlace(c.modById('snow-two')).id === 'snowrunner-vr');
globalThis.__here.get('steam:1465360').mod = good.mods['snow-two'].install.mod;
expect('installed, it is', c.stateOf(c.modById('snow-two')).state === 'on' && c.stateOf(c.modById('snowrunner-vr')).state === 'none');
feed.pickMod('pcfiles', 'steam:1465360', null);
expect('and can go back', same(modRecipe(snow), RECIPES['steam:1465360']));
// a mod for a game whose own way in is a UEVR profile: only the player's pick switches it
const uevrGame = catalog.gameByKey('steam:1013140');
good.mods['outcast-mod'] = {...good.mods['snow-two'], name: 'Outcast VR', games: ['steam:1013140'], install: {...cyber.install, exe: 'Outcast.exe'}};
good.version = 'two';
await feed.refreshFeed();
expect('a mod beside a UEVR profile changes nothing by itself', uevrGame.t === 'uevr' && c.modsFor(uevrGame).length === 2);
feed.pickMod('pcfiles', 'steam:1013140', 'outcast-mod');
expect('picked, the game runs by the mod', uevrGame.t === 'mod' && modRecipe(uevrGame).exe === 'Outcast.exe');
feed.pickMod('uevr', 'steam:1013140', null);
expect('and by its profile again', uevrGame.t === 'uevr' && same(uevrPack(uevrGame), PACKS['steam:1013140']));
delete good.mods['outcast-mod'];
await feed.refreshFeed();
expect('a mod taken off the list says why', feed.pulledWhy('old-mod') === 'Its maker took it down.');

// a mod that's taken off the list while a console has it
const other = good.mods['snow-two'];
delete good.mods['snow-two'];
good.pulled['snow-two'] = {...other, why: 'It broke saves.'};
good.version = 'three';
feed.pickMod('pcfiles', 'steam:1465360', 'snow-two');
await feed.refreshFeed();
const out2 = c.modById('snow-two');
expect('a console that has it still sees it, first, with the reason', out2.pulled === 'It broke saves.' && c.stateOf(out2).state === 'on'
  && c.modsFor(snow)[0] === out2 && c.modRows()[0].mods[0] === out2 && c.marksOf(out2).join() === 'warning' && c.pulledHere().length === 1);
expect('nothing installs it again, though it was picked', same(modRecipe(snow), RECIPES['steam:1465360']) && c.goesIn(c.modById('snowrunner-vr')) && !c.allMods().includes(out2)
  && c.inItsPlace(c.modById('snowrunner-vr')) === out2);
delete globalThis.__here.get('steam:1465360').mod;
expect('a console that doesn’t have it isn’t shown it', !c.pulledHere().length && c.modsFor(snow).length === 1);
good.mods['snow-two'] = other; delete good.pulled['snow-two'];
feed.pickMod('pcfiles', 'steam:1465360', null);
await feed.refreshFeed();

// only the maker's own repository makes an entry theirs: what two mods both need doesn't
const [missKey, miss] = Object.entries(RECIPES).find(([, recipe]) => recipe.parts.length > 1 && catalog.gameByKey);
const missGame = catalog.gameByKey(missKey), own = miss.parts.at(-1);
good.mods['shares-a-loader'] = {name: 'Another', by: 'rival', kind: 'pcfiles', games: [missKey], repo: 'rival/another', install: {...miss, mod: 'Another', by: 'rival', parts: [miss.parts[0], {...own, repo: 'rival/another'}]}};
good.version = 'claims';
await feed.refreshFeed();
expect(`a second mod for ${missGame.n} on the same ${miss.parts[0].repo.split('/')[1]} takes nothing over`, feed.feedMod('shares-a-loader') && same(modRecipe(missGame), miss) && c.modsFor(missGame).filter(m => m.own).length === 1);
good.mods['shares-a-loader'].repo = own.repo; good.mods['shares-a-loader'].install.parts[1] = own; good.version = 'claims2';
await feed.refreshFeed();
expect('from the app’s own entry’s repository, it’s that mod’s maker', modRecipe(missGame).mod === 'Another' && !c.modsFor(missGame).some(m => m.own));
delete good.mods['shares-a-loader'];

// a shared fix beside a game's mod
good.mods['fix-snow'] = {name: 'Fix for SnowRunner', by: 'Player', kind: 'settings', games: ['steam:1465360'], summary: 'No black screen', install: {args: '-dx11'}, works: 2};
good.mods.vivr.logs = true;
good.results = {'fix-snow': [{fw: '13.60', works: 2, fails: 0}], 'snowrunner-vr': [{fw: '9.00', works: 1, fails: 1}], '../x': [{fw: '1', works: 1}], 'junk-row': [{works: 5}]};
good.version = 'fixes';
feed.checkFixesWith(fix => typeof fix.args === 'string');
await feed.refreshFeed();
expect('it’s on the game’s list and in Community fixes, and stands in for nothing', c.modsFor(snow).length === 3 && c.modRows().find(row => row.key === 'fixes').mods[0].id === 'fix-snow' && same(modRecipe(snow), RECIPES['steam:1465360'])
  && !c.goesIn(c.modById('fix-snow')) && c.inItsPlace(c.modById('fix-snow')) === null && !c.modRows().find(row => row.key === 'popular').mods.some(m => m.kind === 'settings'));
expect('the game is played with its mod', c.inPlay(snow).map(m => m.id).join() === 'snowrunner-vr' && !c.inPlay(cp).length);
globalThis.__here.get('steam:1465360').args = '-dx11';
expect('and with the fix once it’s on, the mod first', c.inPlay(snow).map(m => m.id).join() === 'snowrunner-vr,fix-snow' && c.goesIn(c.modById('fix-snow')));
expect('what players said is there for both, by firmware', c.modById('fix-snow').results[0].works === 2 && c.modById('snowrunner-vr').results[0].fails === 1 && !feed.feedResults('../x').length && !feed.feedResults('junk-row').length);
expect('a maker who can be sent logs says so', c.modById('vivr').logs === true && !c.modById('cyberpunk').logs);
delete globalThis.__here.get('steam:1465360').args; delete good.mods['fix-snow']; delete good.results;
good.version = 'after';
await feed.refreshFeed();

// --- updates ------------------------------------------------------------------------------------------
const marks = id => c.marksOf(c.modById(id)).join();
const cpHere = {kind: 'pc', method: 'mod', path: '/c', mod: cyber.install.mod, version: 'v1'};
globalThis.__here.set('steam:1091500', cpHere);
expect('a PC mod from before its maker had an entry goes by its releases', !c.hasUpdate(c.modById('cyberpunk')) && marks('cyberpunk').startsWith('here') && !c.updatesHere().length);
cpHere.mod_setup = (await load('data/uevr.js')).setupOf(cyber.install);
expect('and by its files from then on', !c.hasUpdate(c.modById('cyberpunk')));
good.mods.cyberpunk = {...cyber, tag: 'v2', install: {...cyber.install, parts: [{...cyber.install.parts[0], tag: 'v2', sha256: 'b'.repeat(64)}]}};
good.version = 'newer';
await feed.refreshFeed();
expect('its maker’s next release is an update: on the card, the tab, and first in its row', c.hasUpdate(c.modById('cyberpunk')) && marks('cyberpunk').startsWith('update')
  && c.updatesHere().map(m => m.id).join() === 'cyberpunk' && c.modRows()[0].mods[0].id === 'cyberpunk');
delete cpHere.mod_setup; delete cpHere.version;
expect('one whose record has no release is offered it too', c.hasUpdate(c.modById('cyberpunk')));
expect('one of the app’s own has nothing to compare', !c.hasUpdate(c.modById('snowrunner-vr')));
good.mods.cyberpunk = cyber;
globalThis.__here.delete('steam:1091500');
// a UEVR profile its maker has an entry for: what went in is in its record's uevr
const outcast = {name: 'Outcast first person', by: 'someone', kind: 'uevr', games: ['steam:1013140'], tag: 'v3', updated: '2026-12-14', links: {source: 'https://github.com/someone/outcast'},
  install: {profile: {repo: 'someone/outcast', asset: 'Outcast.zip', tag: 'v3', sha256: sha}}};
good.mods.outcast = outcast;
good.version = 'profile';
feed.pickMod('uevr', 'steam:1013140', 'outcast');
await feed.refreshFeed();
const outHere = {kind: 'pc', method: 'uevr', path: '/o', mod: 'someone/outcast', uevr: {rev: uevrPack(uevrGame).rev, files: []}};
globalThis.__here.set('steam:1013140', outHere);
expect('a maker’s profile has a version and says whose it is', uevrPack(uevrGame).whose === 'someone/outcast' && uevrPack(uevrGame).rev && !c.hasUpdate(c.modById('outcast')));
outHere.uevr = {rev: 'an older one', files: []};
expect('and its next release is an update', c.hasUpdate(c.modById('outcast')) && c.updatesHere().length === 1);
delete good.mods.outcast;
globalThis.__here.delete('steam:1013140');
feed.pickMod('uevr', 'steam:1013140', null);
// a payload: by the release in its own record
const pm = '/data/pldmgr/payloads/local';
const putVivr = record => { for (const name of ['vr-enable', 'ps5-vi-vr-auto']) files.set(`${pm}/${name}/${name}.elf`, 'x'); files.set(`${pm}/ps5-vi-vr-auto/ghostvr.json`, JSON.stringify(record)); };
globalThis.__here.set('ps5:PPSA38500', {kind: 'ps5', id: 'PPSA38500'});
good.version = 'payload';
good.stats['thenayr/vivr'] = {tag: 'vr-v0.4.0', updated: '2026-12-16', pop: 1};
await feed.refreshFeed();
putVivr({tag: 'vr-v0.2.4', published: '2026-12-10T10:00:00Z'});
expect('an older payload has an update', c.stateOf(c.modById('vivr')).state === 'on' && c.hasUpdate(c.modById('vivr')) && c.modById('vivr').updated === '2026-12-12');
putVivr({tag: 'vr-v0.3.0', published: '2026-12-12T10:00:00Z'});
expect('the same one has none', !c.hasUpdate(c.modById('vivr')));
putVivr({tag: 'vr-v0.4.0', published: '2026-12-16T10:00:00Z'});
expect('a newer one than the checked one isn’t taken back', !c.hasUpdate(c.modById('vivr')));
for (const key of [...files.keys()].filter(key => key.startsWith(pm))) files.delete(key);
globalThis.__here.delete('ps5:PPSA38500');
delete good.stats['thenayr/vivr'];
good.version = 'after updates';
await feed.refreshFeed();

// the kept copy, and a site that isn't answering
const kept = JSON.parse(files.get('/data/ghostvr/mods.json'));
const again = feed.checkFeed(kept, () => true);
expect('the kept copy passes its own check', again.dropped === 0 && Object.keys(again.feed.mods).length === 4 && again.feed.games.length === 1);
served = null;
await feed.refreshFeed();
expect('with the site down the last good copy stays', sent().length === 4);
served = {schema: 1, mods: {}};
await feed.refreshFeed();
expect('an answer with no version changes nothing', sent().length === 4);
for (const junk of [null, [], 'x', {version: 'v', mods: []}, {version: 'v', mods: {a: null, b: 3}, stats: 5, games: {}, makers: [1]}]) feed.checkFeed(junk, () => true);
expect('junk never throws', true);

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `community: ${failed} failed` : 'community: all passed');
process.exit(failed ? 1 : 0);
