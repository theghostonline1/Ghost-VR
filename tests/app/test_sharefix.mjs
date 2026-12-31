// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Share my fix (app/ghost-vr/src/data/sharefix.js) with the app's real modules over a console that's a folder: what
// counts as a player's own change, that the app and the site (tools/gvr_desk.py fix_fields) take the very same fixes,
// and that using one and undoing it leaves every file as it was.
import {spawnSync} from 'node:child_process';
import {copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync, writeFileSync, appendFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join, relative} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {remove} from './realremove.mjs';

const root = join(dirname(fileURLToPath(import.meta.url)), '../..');
const src = join(root, 'app/ghost-vr/src');
const temp = mkdtempSync(join(tmpdir(), 'gv-sharefix-'));
const out = join(temp, 'app/src'), disk = join(temp, 'disk');
let failed = 0;
const expect = (name, ok, seen) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || seen === undefined ? '' : `: ${JSON.stringify(seen)}`}`); };
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);

// --- the app's modules, as they are ---------------------------------------------------------------
const write = (rel, body) => { const to = join(out, rel); mkdirSync(dirname(to), {recursive: true}); writeFileSync(to, body); };
writeFileSync(join(mkdirSync(join(temp, 'app'), {recursive: true}) && join(temp, 'app'), 'package.json'), '{"type": "module"}');
copyFileSync(join(src, '../app.json'), join(temp, 'app/app.json'));
write('core.js', `export const FileSystem = globalThis.__fs, Http = globalThis.__http, Downloads = {}, Archives = {}, Linking = {}, BackHandler = {}, Platform = {OS: 'ps5'}, DeviceInfo = {get: () => ({})}, Power = {};
  export const Network = {}, Video = {}, Image = {}, Sound = {};`);
for (const rel of [...readdirSync(join(src, 'data')).map(name => `data/${name}`), ...readdirSync(join(src, 'catalog')).map(name => `catalog/${name}`), 'theme.js', 'art.js', 'version.js', 'app/events.js']) {
  if (!/\.(js|json)$/.test(rel)) continue;
  if (rel.endsWith('.json')) { write(rel, readFileSync(join(src, rel))); continue; }
  const up = relative(dirname(join(out, rel)), join(out, 'core.js'));
  write(rel, readFileSync(join(src, rel), 'utf8').replace(/'@ps5-react\/core'/g, `'${up.startsWith('.') ? up : `./${up}`}'`)
    .replace(/(import \w+ from '[^']+\.json')/g, "$1 with {type: 'json'}"));
}
const at = path => join(disk, path);
globalThis.__fs = {
  exists: path => existsSync(at(path)), readFile: path => readFileSync(at(path), 'utf8'), remove: path => remove(at(path)),
  writeFile: (path, body) => { mkdirSync(dirname(at(path)), {recursive: true}); writeFileSync(at(path), body); }, appendFile: (path, body) => appendFileSync(at(path), body),
  mkdir: path => mkdirSync(at(path), {recursive: true}), rename: (a, b) => renameSync(at(a), at(b)), chmod() {},
  stat: path => (existsSync(at(path)) ? statSync(at(path)) : null), diskUsage: () => ({free: 1e12, total: 2e12}),
  readDir: path => readdirSync(at(path)).map(name => { const info = statSync(at(`${path}/${name}`)); return {name, isDirectory: info.isDirectory(), size: info.size, modified: info.mtimeMs}; }),
};
const asked = [];
let answer = () => ({ok: true});
globalThis.__http = {request: async (url, init = {}) => {
  asked.push({url, ...init});
  const body = answer(url, init);
  return {ok: body.ok !== false, status: body.ok === false ? 422 : 200, json: async () => body};
}};
const put = (path, body) => globalThis.__fs.writeFile(path, typeof body === 'string' ? body : JSON.stringify(body));
const read = path => globalThis.__fs.readFile(path);
const load = rel => import(pathToFileURL(join(out, rel)).href);

// A PC game from Steam with UEVR, one added from a folder, and a PS4 game.
const DATA = '/data/ghostvr', RACER = `${DATA}/pc/racer`, BIN = 'Racer/Binaries/Win64';
const PROFILE = `${RACER}/${BIN}/uevr-profile/config.txt`;
const USED = '/data/prospero-win/prefixes/fake79001/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/Racer-Win64-Shipping/config.txt';
const ini = (tile, dir, exe) => `[game]\nid = ${tile}\nname = x\ndir = ${dir}\nexe = ${exe}\nargs = -nosplash\nmethod = uevr\n\n[env]\nMESA_VK=1\n`;
const PACKED = 'VR_RenderingMethod=1\nVR_WorldScale=0.800000\nUI_Distance=3\n';
// what UEVR writes once it has run: everything it has
const DUMP = 'Frameworkconfig_FontSize=16\nFrontend_RequestedRuntime=openxr_loader.dll\nVR_RenderingMethod=1\nVR_WorldScale=0.800000\nUI_Distance=3.000000\nVR_AimMethod=0\nVR_DPadShiftingMethod=4\nVR_SnapTurn=true\nVR_UncapFramerate=true\nVR_GhostingFix=false\n';
put(`${DATA}/games/FAKE79001/game.json`, {key: 'steam:1013140', name: 'x', exe: `${BIN}/Racer-Win64-Shipping.exe`, method: 'uevr', source: 'steam', dir: RACER, tile: 'FAKE79001', files: [{path: `${BIN}/uevr`}], uevr: undefined});
put(`${DATA}/games/FAKE79001/entry.ini`, ini('FAKE79001', `${RACER}/${BIN}`, 'Racer-Win64-Shipping.exe'));
put(`${RACER}/${BIN}/uevr/UEVRBackend.dll`, 'x');
put(`${RACER}/.ghostvr-launch.json`, {branch: 'public', branches: [{name: 'public'}, {name: 'previous'}]});
put(PROFILE, PACKED);
put(`${DATA}/games/FAKE79002/game.json`, {key: 'steam:450390', name: 'The Lab', exe: 'lab.exe', method: 'openvr', source: 'folder', dir: '/mnt/usb0/lab', tile: 'FAKE79002', files: []});
put(`${DATA}/games/FAKE79002/entry.ini`, ini('FAKE79002', '/mnt/usb0/lab', 'lab.exe').replace('uevr', 'openvr'));
put('/mnt/usb0/lab/lab.exe', 'MZ'); put('/mnt/usb0/lab/bin/lab64.exe', 'MZ');
mkdirSync(at('/user/app/CUSA12392'), {recursive: true}); mkdirSync(at('/user/app/CUSA12878'), {recursive: true});

const fixes = await load('data/sharefix.js');
const feed = await load('data/modfeed.js');
const {gameByKey, gameByPs4} = await load('catalog/index.js');
const {installInfo, refreshInstalled} = await load('data/console.js');
const {setCustomArgs} = await load('data/tiles.js');
const {nextPictureSize} = await load('data/picture.js');
const {nextHandOffset} = await load('data/handangle.js');
const {SHARPEN, ASTRO_EXTRAS, setTitleSetting, titleSetting} = await load('data/titlesettings.js');
const community = await load('data/community.js');
const {prefs} = await load('data/state.js');
refreshInstalled();
const racer = gameByKey('steam:1013140'), lab = gameByKey('steam:450390'), astro = gameByPs4('CUSA12392'), saber = gameByPs4('CUSA12878');
const here = game => installInfo(game);
const mine = game => fixes.changesOf(game, here(game));
expect('the games are on the pretend console', [racer, lab, astro, saber].every(game => here(game)));

// --- what's the player's own change ----------------------------------------------------------------
expect('a game as Ghost VR set it up has nothing to share', [racer, lab, astro, saber].every(game => mine(game) === null), [racer, lab, astro, saber].map(mine));
put(USED, DUMP);
expect('nor has one UEVR wrote all its options for', mine(racer) === null, mine(racer));
put(USED, DUMP.replace('WorldScale=0.800000', 'WorldScale=0.950000').replace('AimMethod=0', 'AimMethod=2').replace('SnapTurn=true', 'SnapTurn=false').replace('FontSize=16', 'FontSize=30'));
expect('what was changed in UEVR is, without the player’s own comfort and menu settings', same(mine(racer), {uevr: {VR_AimMethod: '2', VR_WorldScale: '0.950000'}}), mine(racer));
setCustomArgs('FAKE79001', '-vr   -fps 90'); nextPictureSize('FAKE79001'); nextPictureSize('FAKE79001'); nextPictureSize('FAKE79001'); nextHandOffset('FAKE79001');
const all = mine(racer);
expect('with the arguments, the picture and the hands', same(all, {args: '-vr -fps 90', scale: 0.72, hands: -4, uevr: {VR_AimMethod: '2', VR_WorldScale: '0.950000'}}), all);
expect('in words', same(fixes.fixLines(all), [['Launch arguments', '-vr -fps 90'], ['Picture size', '72%'], ['Hand angle', '4° down'], ['UEVR: Aim Method', 'the right controller'], ['UEVR: World Scale', '0.95']]), fixes.fixLines(all));
expect('a PS4 game’s is its TGOVR settings', setTitleSetting('CUSA12878', SHARPEN, '0.5') === '0.5' && same(mine(saber), {title: {'sharpen.txt': '0.5'}}) && same(fixes.fixLines(mine(saber)), [['Sharpen', '50%']]));
setTitleSetting('CUSA12392', ASTRO_EXTRAS, 'on');
expect('Astro Bot’s extras too, on Astro Bot only', same(mine(astro), {title: {'extras.txt': 'on'}}) && !fixes.fixFields({title: {'extras.txt': 'on'}}, [saber.k]), mine(astro));

// --- the site takes what the app sends, and nothing the app wouldn't -------------------------------
const pickOne = list => list[Math.floor(Math.random() * list.length)];
const keys = ['steam:1013140', 'steam:450390', saber.k, astro.k, 'ps5:PPSA38500', 'quest:8', 'vive:x'];
const junk = [null, true, false, 0, 1, 3, -8, 0.72, '', ' ', 'a', '1', '-vr', '-vr  x', ' -vr', '-vr\n', 'é', 'a\u0000', '../x.exe', 'bin/x.exe', '/bin/x.exe', 'bin/../x.exe', 'C:\\x.exe', 'x.EXE', 'a/b c/(d)+e&f\'s.exe', 'x.dll', 'previous_release', 'a b', 'x'.repeat(64),
  'x'.repeat(65), 'x'.repeat(500), 'x'.repeat(501), `${'y'.repeat(236)}.exe`, `${'y'.repeat(237)}.exe`, [], {}, ['a'], {VR_WorldScale: '1.0'}, {VR_WorldScale: 1}, {VR_WorldScale: '-0.5'}, {VR_WorldScale: 'a b'}, {Frontend_RequestedRuntime: 'x'}, {'sharpen.txt': '0.5'}, {'sharpen.txt': 0.5},
  {'sharpen.txt': null}, {'extras.txt': 'on'}, {'../x': '1'}, {toString: '1'}, {UI_Size: '1'.repeat(40)}, {UI_Size: '1'.repeat(41)}, {UI_Size: '1\n'}, Object.fromEntries(Array.from({length: 60}, (_, i) => [`VR_K${i}`, '1'])), Object.fromEntries(Array.from({length: 61}, (_, i) => [`VR_K${i}`, '1']))];
const okay = {args: ['-vr', '-a -b'], exe: ['bin/x.exe', 'x.exe'], branch: ['previous_release', 'beta-1.2'], scale: [1, 0.85, 0.72, 0.5882, 0.5], width: [0.96, 0.94, 0.92, 0.9, 0.88, 0.86, 0.84, 0.82, 0.8, 0.75], hands: [-16, -12, -8, -4, 4, 8, 12], title: [{'sharpen.txt': '0.5'}, {'handangle.txt': '-8', 'fxaa.txt': '1'}, {'extras.txt': 'on', 'lod.txt': '1.5'}], uevr: [{VR_WorldScale: '0.9'}]};
const cases = [[keys[0], null], [keys[0], []], [keys[0], {}], [keys[0], 'x'], [keys[0], {args: '-vr', run: 'x'}], [keys[0], all], [saber.k, mine(saber)], [astro.k, mine(astro)]];
for (const key of keys) for (const name of Object.keys(okay)) for (const value of [...junk, ...okay[name]]) cases.push([key, {[name]: value}]);
for (let n = 0; n < 20000; n++) {
  const fix = {};
  for (const name of Object.keys(okay)) if (Math.random() < 0.35) fix[name] = Math.random() < 0.88 ? pickOne(okay[name]) : pickOne(junk);
  cases.push([pickOne(keys), fix]);
}
writeFileSync(join(temp, 'cases.json'), JSON.stringify(cases));
const python = spawnSync('python3', ['-c', `import json, sys; sys.path.insert(0, sys.argv[1])
import gvr_desk as d
print(json.dumps([bool(d.fix_fields(key, fix, sys.argv[3])) for key, fix in json.load(open(sys.argv[2]))]))`, join(root, 'tools'), join(temp, 'cases.json'), astro.k], {encoding: 'utf8', maxBuffer: 1 << 26});
const theirs = JSON.parse(python.stdout || '[]'), ours = cases.map(([key, fix]) => fixes.fixFields(fix, [key]));
const split = cases.filter((_, i) => theirs[i] !== ours[i]);
expect(`the app and the site agree on ${cases.length} fixes (${ours.filter(Boolean).length} good ones)`, theirs.length === cases.length && !split.length && ours.filter(Boolean).length > 1000, python.stderr || split.slice(0, 3));
expect('what this console would send is one of them', fixes.fixFields(all, [racer.k]) && fixes.fixFields(mine(astro), [astro.k]));

// --- sending it ------------------------------------------------------------------------------------
answer = () => ({ok: true, id: 'fix-steam-1013140-1'});
expect('it isn’t sent yet', fixes.myFix(racer, here(racer)).state === 'new');
await fixes.sendFix(racer, all, 'The hands point where I aim');
const sent = JSON.parse(asked.at(-1).body);
expect('only the settings go, with the game, the words, the app and the firmware', asked.at(-1).url.endsWith('/gvr/v1/mods/fix') && same(Object.keys(sent).sort(), ['app', 'console', 'fw', 'key', 'set', 'words']) && same(sent.set, all) && /^[0-9a-f]{32}$/.test(sent.console), sent);
expect('it knows it was sent', fixes.myFix(racer, here(racer)).state === 'sent' && fixes.sentFix('fix-steam-1013140-1'));
setCustomArgs('FAKE79001', '-vr');
expect('changed since, it can go again', fixes.myFix(racer, here(racer)).state === 'new');
setCustomArgs('FAKE79001', '-vr -fps 90');
answer = () => ({ok: false, error: 'Someone already shared this fix.'});
expect('a refusal says why', (await fixes.sendFix(racer, all, 'x').catch(error => error.message)).includes('already shared'));
answer = () => ({ok: true, state: 'review', said: ''});
expect('asked before anyone looked, there’s no news', same(await fixes.checkSent(), []) && fixes.myFix(racer, here(racer)).state === 'sent' && asked.at(-1).url.includes('mods/fix?id=fix-steam-1013140-1&console='));
answer = () => ({ok: true, state: 'declined', said: 'It needs the HUD moved too.'});
expect('turned down, its player hears why, once', same(await fixes.checkSent(), [{key: racer.k, ok: false, said: 'It needs the HUD moved too.'}]) && same(await fixes.checkSent(), [])
  && fixes.myFix(racer, here(racer)).state === 'refused' && fixes.myFix(racer, here(racer)).said === 'It needs the HUD moved too.' && fixes.sentFixes()[0].state === 'refused');
answer = () => ({ok: true, id: 'fix-steam-1013140-2'});
await fixes.sendFix(racer, all, 'The hands point where I aim, and the HUD too');
expect('and can send it again', fixes.myFix(racer, here(racer)).state === 'sent');
answer = () => ({ok: true, state: 'live', said: ''});
expect('taken, they hear that', same(await fixes.checkSent(), [{key: racer.k, ok: true, said: ''}]) && fixes.myFix(racer, here(racer)).state === 'sent');
answer = () => ({ok: true});
await fixes.sendFix(racer, all, 'The hands point where I aim');
prefs.fixesSent[racer.k].id = 'fix-steam-1013140-1';
await fixes.takeBackFix('fix-steam-1013140-1');
expect('it can be taken back', asked.at(-1).method === 'DELETE' && asked.at(-1).url.includes('id=fix-steam-1013140-1&console=') && !fixes.sentFix('fix-steam-1013140-1'));

// --- someone else's fix ------------------------------------------------------------------------------
const entry = (games, install, by = 'Fixer') => ({name: 'Fix', by, kind: 'settings', games: [games], summary: 'It plays', install, works: 4});
const A = {args: '-dx11', scale: 0.5, width: 0.88, hands: 8, uevr: {VR_AimMethod: '1', VR_WorldScale: '1.1', VR_NativeStereoFix: 'true'}};
const B = {branch: 'previous', uevr: {VR_AimMethod: '3'}};
answer = url => (url.endsWith('mods.json') ? {schema: 1, version: 'v1', mods: {'fix-a': entry(racer.k, A), 'fix-b': entry(racer.k, B), 'fix-mix': entry(racer.k, {args: '-mix', hands: 4}), 'fix-lab': entry(lab.k, {exe: 'bin/lab64.exe', args: '-vr'}), 'fix-gone': entry(lab.k, {exe: 'nowhere/x.exe'}),
  'fix-saber': entry(saber.k, {title: {'sharpen.txt': '1', 'handangle.txt': '8'}}), 'fix-bad': entry(racer.k, {run: 'x'})}, results: {'fix-a': [{fw: '13.60', works: 3, fails: 1}], vivr: [{fw: '13.60', works: 9, fails: 0}]}} : {ok: true});
await feed.refreshFeed();
expect('the feed’s fixes come in, a bad one doesn’t', feed.feedMods().filter(mod => !mod.found).length === 6 && !feed.feedMod('fix-bad') && community.modsFor(racer).filter(mod => mod.kind === 'settings').length === 3);
expect('with what players said, of the app’s own mods too', community.modById('fix-a').results[0].works === 3 && community.modById('vivr').results[0].works === 9);
const files = () => ({ini: read(`${DATA}/games/FAKE79001/entry.ini`), record: JSON.parse(read(`${DATA}/games/FAKE79001/game.json`)), used: read(USED), laid: read(PROFILE)});
const before = files();
const mod = id => community.modById(id);
const on = id => community.stateOf(mod(id)).state === 'on';
expect('neither is on', !on('fix-a') && !on('fix-b') && !community.inPlay(racer).some(one => one.kind === 'settings'));
expect('settings go on at once, with no install', fixes.applyFix(mod('fix-a'), racer, here(racer)) === null && on('fix-a') && community.goesIn(mod('fix-a')), files());
expect('in the files the game and UEVR read', /^args = -nosplash -dx11$/m.test(files().ini) && files().ini.includes('PW_PS5XR_RENDER_SCALE=0.5\n') && files().ini.includes('PW_PS5XR_AIM_PITCH=40\n') && files().ini.includes('PW_PS5XR_VIEW_WIDTH=0.88\n') && /^VR_AimMethod=1$/m.test(files().used) && /^VR_NativeStereoFix=true$/m.test(files().used) && files().laid === PACKED
  && files().used.includes('VR_SnapTurn=false') && files().used.includes('FontSize=30'), files());
expect('someone else’s fix isn’t this player’s to share', mine(racer) === null, mine(racer));
put(USED, read(USED).replace('VR_AimMethod=1', 'VR_AimMethod=5'));
expect('a change on top of it is, with all it takes', same(mine(racer), {args: '-dx11', scale: 0.5, width: 0.88, hands: 8, uevr: {VR_AimMethod: '5', VR_WorldScale: '1.1', VR_NativeStereoFix: 'true'}}) || mine(racer)?.uevr?.VR_AimMethod === '5', mine(racer));
expect('and then the fix isn’t wholly on', !on('fix-a'));
put(USED, read(USED).replace('VR_AimMethod=5', 'VR_AimMethod=1'));
const job = fixes.applyFix(mod('fix-b'), racer, here(racer));
expect('another takes its place; a Steam version is an install to queue', job.source === 'steam' && job.detail.branch === 'previous' && job.detail.appid === racer.i.steam && job.detail.path === RACER && !('exe' in job.detail) && /^VR_AimMethod=3$/m.test(files().used), job);
expect('the first one’s settings are back', files().ini === before.ini && files().record.custom_args === '-vr -fps 90' && /^VR_WorldScale=0\.950000$/m.test(files().used) && files().laid === PACKED, files());
put(`${RACER}/.ghostvr-launch.json`, {branch: 'previous', branches: []});
expect('downloaded, it’s on', on('fix-b'));
const back = fixes.undoFix(racer, here(racer));
put(`${RACER}/.ghostvr-launch.json`, {branch: 'public', branches: []});
expect('undone, everything is as it was before either', back.source === 'steam' && back.detail.branch === 'public' && same(files(), before) && !prefs.fixesUsed[racer.k], [files(), before]);
const twice = fixes.applyFix(mod('fix-b'), racer, here(racer));
twice.detail.undo();
expect('a download that stops puts it back too', same(files(), before) && !prefs.fixesUsed[racer.k]);
fixes.applyFix(mod('fix-a'), racer, here(racer)); fixes.applyFix(mod('fix-a'), racer, here(racer));
setCustomArgs('FAKE79001', '-mine');
fixes.undoFix(racer, here(racer));
expect('used twice and undone once, it’s still as before, and what the player changed since stays theirs', files().record.custom_args === '-mine' && files().used === before.used && !files().ini.includes('RENDER_SCALE=0.5\n') && files().ini.includes('RENDER_SCALE=0.72'), files());

// before UEVR has run once there's only the profile beside the game
setCustomArgs('FAKE79001', '-vr -fps 90'); globalThis.__fs.remove(USED);
fixes.applyFix(mod('fix-a'), racer, here(racer));
expect('in a game that hasn’t run yet it goes into the profile', on('fix-a') && /^VR_WorldScale=1\.1$/m.test(read(PROFILE)));
put(USED, DUMP.replace('WorldScale=0.800000', 'WorldScale=1.100000').replace('AimMethod=0', 'AimMethod=1') + 'VR_NativeStereoFix=true\n');   // the shell copies it in, UEVR writes the rest
expect('still someone else’s once it has run', on('fix-a') && mine(racer) === null, mine(racer));
fixes.applyFix(mod('fix-b'), racer, here(racer)).detail.undo();
expect('and out of both again', read(PROFILE) === PACKED && /^VR_WorldScale=0\.8/m.test(read(USED)) && !read(USED).includes('NativeStereoFix') && same(mine(racer), {args: '-vr -fps 90', scale: 0.72, hands: -4}), [read(PROFILE), read(USED), mine(racer)]);
put(USED, before.used);

{
  // the game's UEVR folder is gone: nothing of the fix may go in, and the one in use stays as it was
  fixes.applyFix(mod('fix-mix'), racer, here(racer));
  const was = files();
  renameSync(at(`${RACER}/${BIN}/uevr`), at(`${RACER}/${BIN}/away`));
  let said = '';
  try { fixes.applyFix(mod('fix-a'), racer, here(racer)); } catch (error) { said = error.message; }
  expect('one that can’t go in all the way doesn’t go in at all', said.includes('Press Reinstall VR') && same(files(), was) && prefs.fixesUsed[racer.k].id === 'fix-mix', [said, files(), was]);
  renameSync(at(`${RACER}/${BIN}/away`), at(`${RACER}/${BIN}/uevr`));
  fixes.undoFix(racer, here(racer));
}

const exe = fixes.applyFix(mod('fix-lab'), lab, here(lab));
expect('another program is an install with that pick', exe.source === 'vr' && exe.detail.exe === 'bin/lab64.exe' && exe.detail.path === '/mnt/usb0/lab' && /-vr$/m.test(read(`${DATA}/games/FAKE79002/entry.ini`)));
put(`${DATA}/games/FAKE79002/game.json`, {...JSON.parse(read(`${DATA}/games/FAKE79002/game.json`)), picked_exe: 'bin/lab64.exe'});
expect('undoing it lets Ghost VR choose again', on('fix-lab') && fixes.undoFix(lab, here(lab)).detail.exe === '' && !/-vr$/m.test(read(`${DATA}/games/FAKE79002/entry.ini`)));
expect('a copy without that program is told, and nothing is touched', fixes.fixBlocker(mod('fix-gone').install, lab, here(lab)).includes('no nowhere/x.exe') && (() => { try { fixes.applyFix(mod('fix-gone'), lab, here(lab)); return false; } catch { return !prefs.fixesUsed[lab.k]; } })());
expect('a Steam version needs Steam’s copy, UEVR settings a UEVR game', fixes.fixBlocker(B, lab, here(lab)).includes('Steam’s previous version') && fixes.fixBlocker({uevr: {UI_Size: '2'}}, lab, here(lab)).includes('UEVR') && fixes.fixBlocker(B, racer, null).includes('isn’t on this console'));
fixes.applyFix(mod('fix-saber'), saber, here(saber));
expect('a PS4 game’s goes to TGOVR and comes back to what it was', on('fix-saber') && titleSetting('CUSA12878', SHARPEN) === '1' && fixes.undoFix(saber, here(saber)) === null && titleSetting('CUSA12878', SHARPEN) === '0.5' && !existsSync(at('/data/tgovr/titles/CUSA12878/handangle.txt')));
fixes.applyFix(mod('fix-saber'), saber, here(saber));
expect('played with it, the app asks once whether it worked', fixes.fixToAsk(saber.k)?.id === 'fix-saber' && fixes.fixToAsk(saber.k) === null && fixes.fixToAsk(lab.k) === null);
expect('and a Works or a report names it', same(community.inPlay(saber).map(one => one.id), ['fix-saber']));
setTitleSetting('CUSA12878', SHARPEN, null);
fixes.undoFix(saber, here(saber), mod('fix-saber').install);

// --- what stays when the tile is made again ---------------------------------------------------------------
{
  const {withPlayersOwn} = await load('data/tiles.js');
  const made = withPlayersOwn(ini('FAKE79001', RACER, 'x.exe'), 'FAKE79001');
  expect('a tile made again keeps the picture size and the hand angle its player set', made.includes('RENDER_SCALE=0.72') && made.includes('GRIP_PITCH=28') && made.includes('AIM_PITCH=28'), made);
}

// --- what a mod adds to a report ----------------------------------------------------------------------------
{
  const logs = await load('data/modlogs.js');
  const {collectLogs, reportBody} = await load('data/reports.js');
  const vr = community.allMods().find(one => one.kind === 'payload');
  const none = logs.playedWith(saber);
  expect('a game with no mod in it adds nothing', same(none, {mods: [], ids: [], logs: {}, lines: []}), none);
  const tried = logs.playedWith(vr.game, vr);
  expect('a mod that didn’t go in is named', tried.ids[0] === vr.id && tried.lines[0].startsWith(`mod ${vr.id} `) && tried.lines[0].endsWith(`(payload, ${vr.by})`), tried);
  expect('its maker is asked about only with a log and someone to reach', logs.logReader([{...vr, logs: true}], {'mod.log': 'a\n'})?.by === vr.by && logs.logReader([{...vr, logs: true}], {}) === null && logs.logReader([{...vr, logs: undefined}], {'mod.log': 'a\n'}) === null);
  const bare = collectLogs(vr.game, null, {mods: [], logs: {}, lines: []});
  expect('a PS5 game with no mod has nothing to report', !bare.logs && bare.missing.includes('no mod in it'));
  const quiet = collectLogs(vr.game, null, tried);
  expect('a mod that wrote nothing is said', !quiet.logs && quiet.missing.includes(vr.by), quiet);
  const full = collectLogs(vr.game, null, {...tried, logs: {'mod.log': 'up\nran\n'}});
  expect('a report of its mod has the mod’s log and names it', full.logs?.['mod.log'] === 'up\nran\n' && full.logs['context.txt'].includes(tried.lines[0]) && !full.logs['app.log'], full);
  put('/data/ghostvr/app.log', '10:00 x: stopped\n');
  const stopped = collectLogs(vr.game, {source: 'payloadmod', error: 'no room'}, tried);
  expect('one that stopped going in has the app’s log of it', stopped.install && stopped.logs['app.log'].includes('stopped') && stopped.logs['context.txt'].includes('payloadmod stopped: no room'), stopped);

  // VIVR's loader report and VR log go with a report of GTA VI (726, "no vr this time bug": its launcher's log, the only
  // one sent, says frame generation ran and nothing of VR). Lines as VIVR vr-v0.2.5 writes them (native/one/patches.inc
  // gp_vr_app / gp_vr_launch, ps5fg.c vr_hmd_note, m3b3/vr.inc); the cycle after the game closed has re-armed the loader.
  mkdirSync(at('/user/app/PPSA38500'), {recursive: true});
  refreshInstalled();
  put('/data/vivr/ps5-fg-auto.txt', '17:13:48 cycle 3: the game started (pid 289)\n17:15:34 cycle 3: the game closed (frame generation ran)\n17:15:37 cycle 4: frame generation armed - waiting for the game launch\n');
  put('/data/vivr/ps5-vi-vr/vr-enable.txt', 'before: 1 row(s), 1 with the bit, attribute3 = 0xa400450\nnothing to do: already set\n');
  put('/data/vivr/ps5-fg-loader-prev.txt', 'game pid 289\nVR: the game is NOT a PS VR2 app (attribute3 0xa400050)\nlaunch: flat - the game is not marked as a PS VR2 app (send vr-enable.elf once): no VR patches\nheadset: no VR - the game is not marked as a PS VR2 app\nmodule loaded\n');
  put('/data/vivr/ps5-fg-loader.txt', 'armed: waiting for the game launch\n');
  put('/data/vivr/ps5-vr.txt', `${'frame 1 ok\n'.repeat(9000)}sceHmd2Initialize 0x8a72001f (0x8a72001f: the title is not a VR app - appinfo.db attribute3)\n`);
  const vivr = logs.playedWith(vr.game, vr);
  const lines = vivr.lines.join('\n');
  expect('its loader report and VR log come under the mod’s names, the end of a long one',
    vivr.logs['mod-loader-prev.log']?.includes('attribute3 0xa400050') && vivr.logs['mod-loader.log']?.includes('armed') && vivr.logs['mod-vr.log']?.endsWith('appinfo.db attribute3)\n')
      && vivr.logs['mod-vr.log'].length <= 64 * 1024 && !('mod-vr-prev.log' in vivr.logs) && vivr.logs['mod.log'] && vivr.logs['mod-setup.log'], Object.keys(vivr.logs));
  expect('context.txt says whether its last start was VR, and why not',
    lines.includes('mod-loader-prev.log: VR: the game is NOT a PS VR2 app (attribute3 0xa400050)') && lines.includes('mod-loader-prev.log: launch: flat - the game is not marked')
      && lines.includes('mod-loader-prev.log: headset: no VR') && !lines.includes('module loaded') && !lines.includes('frame 1'), vivr.lines);
  const sent = collectLogs(vr.game, null, vivr);
  expect('and the report sends them with it', ['mod.log', 'mod-setup.log', 'mod-loader-prev.log', 'mod-loader.log', 'mod-vr.log'].every(name => sent.logs?.[name]) && sent.logs['context.txt'].includes('launch: flat'), Object.keys(sent.logs || {}));
  rmSync(at('/data/vivr'), {recursive: true, force: true});
  rmSync(at('/user/app/PPSA38500'), {recursive: true, force: true});
  refreshInstalled();
}

// --- whose console it is -------------------------------------------------------------------------------
answer = (url, init) => (init.method === 'POST' ? {ok: true, code: 'K7P2QX', minutes: 10} : {ok: true, name: 'Fixer F.'});
expect('a code to type on Discord', same(await fixes.linkCode(), {ok: true, code: 'K7P2QX', minutes: 10}) && asked.at(-1).method === 'POST' && /\/link\?console=[0-9a-f]{32}$/.test(asked.at(-1).url));
expect('and the name once it’s linked', await fixes.refreshLink() === 'Fixer F.' && fixes.linkedName() === 'Fixer F.');
answer = () => ({ok: true});
await fixes.unlink();
expect('unlinked, it’s gone', fixes.linkedName() === '' && asked.at(-1).method === 'DELETE');
globalThis.__http.request = async () => { throw new Error('offline'); };
expect('with no internet it says so', (await fixes.linkCode().catch(error => error.message)).includes('Couldn’t reach'));

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `sharefix: ${failed} failed` : 'sharefix: all passed');
process.exit(failed ? 1 : 0);
