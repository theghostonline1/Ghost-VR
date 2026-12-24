// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Steam online (G3, research/13-steam-host-g3.md): the entry lines the tile shell reads (steam = online, [helper]),
// the round trip on an existing tile's entry.ini, features.txt and why a game can't go online.
import {existsSync, readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-steamonline-'));
const data = readFileSync(join(source, 'gamedata.json'), 'utf8');
const entryCode = readFileSync(join(source, 'entry.js'), 'utf8').replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;')
  .replace("import GAME_DATA from './gamedata.json';", `const GAME_DATA = ${data};`)
  .replace("import RELEASE from './runtimes.json';", "const RELEASE = {current: 'kit028', helper: ['kit028']};");
writeFileSync(join(temp, 'entry.js'), entryCode);
const onlineCode = readFileSync(join(source, 'steamonline.js'), 'utf8')
  .replace("import {Downloads, FileSystem, Http} from '@ps5-react/core';", 'const FileSystem = {readFile: () => { throw new Error("none"); }};')
  .replace("import {ON_CONSOLE, installInfo, installedGames} from './console.js';", 'const ON_CONSOLE = false, installInfo = () => null, installedGames = () => [];')
  .replace("import {DATA_DIR, note, prefs, setPref} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = () => {}, prefs = {}, setPref = () => {};")
  .replace("import {steamState} from './steam.js';", 'const steamState = () => ({signedIn: true});')
  .replace("import {usesEac} from './console.js';", 'const usesEac = () => false;');
writeFileSync(join(temp, 'steamonline.mjs'), onlineCode);
const {makeEntry, entryIni, withSteamOnline, steamOnlineIni, STEAM_HOST, runsHelper, DIRECT_CALLS, makesDirectCalls} = await import(join(temp, 'entry.js'));
const {featuresOf, onlineBlocker, iniValue} = await import(join(temp, 'steamonline.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const has = (ini, line) => ini.split('\n').includes(line);

const game = {k: 'steam:620', n: 'Portal 2', i: {steam: 620}};
const made = makeEntry(game, {dir: '/data/pcvr/Portal 2', exe: 'portal2.exe', method: 'openvr', tile: 'FAKE79500'});
const offline = entryIni(made);
const online = entryIni(withSteamOnline(made, true));
expect('offline: no steam line, no [helper]', !/^steam =/m.test(offline) && !offline.includes('[helper]'));
expect('online: steam = online in [game]', has(online, 'steam = online') &&
  online.indexOf('steam = online') < online.indexOf('[env]'));
expect('online: [helper] names Ghost VR\'s steam.exe beside Valve\'s client', has(online, '[helper]') &&
  has(online, 'program = Z:\\data\\ghostvr\\steam-client\\client\\steam.exe'));
expect('online: ready file below drive_c, 60 s wait (Playden kSteamHostReady/WaitSeconds)',
  has(online, 'ready = ghostvr/steam-host.ready') && has(online, 'wait = 60'));
expect('the host program is a Windows path, no line breaks', !/[\r\n]/.test(STEAM_HOST.program) && STEAM_HOST.program.startsWith('Z:\\'));
expect('offline entry is unchanged by withSteamOnline(false)', entryIni(withSteamOnline(made, false)) === offline);
// Only a runtime whose Wine and shell run a second process
const old = {...made, runtime: 'kit021'};
expect('kit021 runs no helper', !runsHelper('kit021') && runsHelper('kit028'));
expect('online on kit021: stays offline', entryIni(withSteamOnline(old, true)) === entryIni(old));
expect('no Steam app id: stays offline', entryIni(withSteamOnline({...made, steam_appid: ''}, true)) === entryIni({...made, steam_appid: ''}));
expect('quest: stays offline', !withSteamOnline({...made, method: 'quest'}, true).steam);

// An existing tile's entry.ini, changed by other refreshes since it was made, round trips.
const edited = offline.replace('[settings]', '[settings]\nre2_fw_config.txt FirstPerson_Enabled=true');
const on = steamOnlineIni(edited, true);
expect('round trip on: steam line + [helper] added', has(on, 'steam = online') && has(on, '[helper]') &&
  has(on, 're2_fw_config.txt FirstPerson_Enabled=true'));
expect('round trip on: the steam line sits in [game] after dlc_prefix', on.indexOf('steam = online') > on.indexOf('dlc_prefix =') &&
  on.indexOf('steam = online') < on.indexOf('[env]'));
expect('round trip on twice: unchanged', steamOnlineIni(on, true) === on);
expect('round trip off: back to the text as it was', steamOnlineIni(on, false) === edited);
expect('round trip off on an offline entry: unchanged', steamOnlineIni(edited, false) === edited);
expect('on, made from the entry itself: same lines as entryIni', steamOnlineIni(offline, true) === online);
expect('round trip on for kit021: unchanged', steamOnlineIni(entryIni(old), true) === entryIni(old));
// The shell's reader takes [helper] as key = value lines (pc/vrtitle 0003)
const helper = on.slice(on.indexOf('[helper]')).split('\n').filter(Boolean);
expect('[helper] is the last section, three keys', helper.length === 4 && helper.slice(1).every(line => / = /.test(line)));

// Direct system calls (Denuvo): the line that hands them to Wine, only with Steam online on a Get from Steam copy
const racer = {k: 'steam:4078430', n: 'STAR WARS: Galactic Racer', i: {steam: 4078430}, drm: 'Denuvo Anti-Tamper, 5 machine activation limit'};
expect('direct calls: the line is the one prospero-win 1053 reads', DIRECT_CALLS === 'PW_SYSCALL_DISPATCH=1');
expect('direct calls: a Denuvo game downloaded with Get from Steam', makesDirectCalls(racer, 'steam'));
expect('direct calls: never a folder, a link or an unknown source', !['folder', 'link', 'vr', '', undefined].some(from => makesDirectCalls(racer, from)));
expect('direct calls: not a game without Denuvo', !makesDirectCalls(game, 'steam') && !makesDirectCalls({...game, drm: 'SteamStub'}, 'steam') && !makesDirectCalls(null, 'steam'));
const catalog = JSON.parse(readFileSync(join(source, '../catalog/catalog.json'), 'utf8')).games;
expect('direct calls: the catalogue names Galactic Racer\'s Denuvo', makesDirectCalls(catalog.find(one => one.k === racer.k), 'steam'));
const flat = makeEntry(racer, {dir: '/data/ghostvr/pc/steam-4078430', exe: 'SWGR-Win64-Shipping.exe', method: 'uevr', tile: 'FAKE79502'});
const flatOff = entryIni(flat);
const flatOn = entryIni(withSteamOnline(flat, true, true));
const envOf = ini => ini.slice(ini.indexOf('[env]') + 6, ini.indexOf('[settings]')).split('\n').filter(Boolean);
expect('direct calls: first in [env], the other lines kept', envOf(flatOn)[0] === DIRECT_CALLS && envOf(flatOn).slice(1).join() === envOf(flatOff).join());
expect('direct calls: none with Steam offline', !entryIni(withSteamOnline(flat, false, true)).includes(DIRECT_CALLS));
expect('direct calls: none for a game that makes none', !entryIni(withSteamOnline(flat, true)).includes(DIRECT_CALLS));
expect('direct calls: none on a runtime that stays offline', !entryIni(withSteamOnline({...flat, runtime: 'kit021'}, true, true)).includes(DIRECT_CALLS));
expect('direct calls, tile on: same lines as entryIni', steamOnlineIni(flatOff, true, true) === flatOn);
expect('direct calls, tile on twice: unchanged', steamOnlineIni(flatOn, true, true) === flatOn);
expect('direct calls, tile off: back to the text as it was', steamOnlineIni(flatOn, false, true) === flatOff);
expect('direct calls, online but no longer theirs: only the line goes', steamOnlineIni(flatOn, true, false) === entryIni(withSteamOnline(flat, true)));
const byHand = flatOff.replace('[env]', `[env]\n${DIRECT_CALLS}`);
expect('direct calls, a player\'s own line on an offline tile stays', steamOnlineIni(byHand, false) === byHand);
// The runtime the tiles are on has to read the line (kit 0.42 on): a kit without it would end these games again, silently.
const kit = JSON.parse(readFileSync(join(here, '../../pc/upstream.json'), 'utf8')).kit.name.replace(/^kit0/, '');
const ntdll = join(here, `../../pc/dl/playden-kit-0.${kit}-runtime/lib/wine/x86_64-unix/ntdll.prx`);
if (existsSync(ntdll)) expect(`direct calls: kit 0.${kit}'s ntdll reads the line`, readFileSync(ntdll).includes('PW_SYSCALL_DISPATCH'));
else console.log(`skip direct calls: no kit 0.${kit} runtime in pc/dl`);

// features.txt (Playden's rules: one per line, # and blank lines skipped)
expect('features: online-steam on', featuresOf('# Ghost VR\n\nonline-steam\n').has('online-steam'));
expect('features: commented out is off', !featuresOf('#online-steam\n').has('online-steam'));
expect('features: CRLF and spaces', featuresOf('  online-steam \r\n').has('online-steam'));
expect('features: empty', featuresOf('').size === 0);

// Why a game can't go online
const pc = {kind: 'pc', tile: 'FAKE79500'};
expect('blocker: none for a PC Steam game on kit028', onlineBlocker(game, pc, online, {signedIn: true, eac: false}) === '');
expect('blocker: not a PC tile', /PC games/.test(onlineBlocker(game, {kind: 'ps4'}, online, {signedIn: true})));
expect('blocker: no app id', /app ID/.test(onlineBlocker(game, pc, offline.replace('steam_appid = 620', 'steam_appid = '), {signedIn: true})));
expect('blocker: kit021', /kit021/.test(onlineBlocker(game, pc, entryIni(old), {signedIn: true, eac: false})));
expect('blocker: EAC', /Anti-Cheat/.test(onlineBlocker(game, pc, online, {signedIn: true, eac: true})));
expect('blocker: signed out', /Sign in/.test(onlineBlocker(game, pc, online, {signedIn: false, eac: false})));
expect('iniValue reads [game] keys', iniValue(online, 'profile') === 'fake79500' && iniValue(online, 'runtime') === 'kit028');

// On the console: the start-up sweep and a sign-out, over tiles in memory and a bridge that records its calls.
const files = new Map();
const calls = [];
globalThis.__gvOnline = {files, prefs: {steamOnline: {'steam:620': true}}, games: {FAKE79500: game, FAKE79501: {k: 'steam:400', n: 'Portal'}}};
globalThis.__ghostvr = {call: (name, args) => { calls.push([name, JSON.parse(args)]); return '{}'; }};
const consoleCode = readFileSync(join(source, 'steamonline.js'), 'utf8')
  .replace("import {Downloads, FileSystem, Http} from '@ps5-react/core';",
    'const FileSystem = {readFile: path => { const t = globalThis.__gvOnline.files.get(path); if (t === undefined) throw new Error("none"); return t; }, writeFile: (path, text) => globalThis.__gvOnline.files.set(path, text)};')
  .replace("import {ON_CONSOLE, installInfo, installedGames} from './console.js';", 'const ON_CONSOLE = true, installInfo = game => globalThis.__gvOnline.infos?.[game?.k] || null, installedGames = () => [];')
  .replace("import {DATA_DIR, note, prefs, setPref} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = () => {}, prefs = globalThis.__gvOnline.prefs, setPref = () => {};")
  .replace("import {steamState} from './steam.js';", 'const steamState = () => ({signedIn: true});')
  .replace("import {usesEac} from './console.js';", 'const usesEac = () => false;')
  .replace("(features ??= featuresOf(textOf(FEATURES_FILE)))", "(features ??= featuresOf('online-steam'))");
writeFileSync(join(temp, 'steamonline-console.mjs'), consoleCode);
const live = await import(join(temp, 'steamonline-console.mjs'));
const portal = entryIni(made);
const other = entryIni({...makeEntry({k: 'steam:400', n: 'Portal', i: {steam: 400}}, {dir: '/data/pcvr/Portal', exe: 'hl2.exe', method: 'openvr', tile: 'FAKE79501'})});
const reset = () => { files.set('/data/ghostvr/games/FAKE79500/entry.ini', portal); files.set('/data/ghostvr/games/FAKE79501/entry.ini', steamOnlineIni(other, true)); calls.length = 0; };
const byTile = title => globalThis.__gvOnline.games[title] || null;
const cleared = () => calls.filter(([name]) => name === 'steam.online.clear').map(([, args]) => args.profile).sort().join(',');
const signedOut = () => calls.some(([name]) => name === 'steam.client.signout');
reset();
live.sweepOnline(['FAKE79500', 'FAKE79501'], byTile);
expect('sweep: the online game\'s entry turned on, the other one back to offline',
  has(files.get('/data/ghostvr/games/FAKE79500/entry.ini'), 'steam = online') && !files.get('/data/ghostvr/games/FAKE79501/entry.ini').includes('[helper]'));
expect('sweep, not kept for Home: every bottle cleared and the client\'s account list removed', cleared() === 'fake79500,fake79501' && signedOut());
reset();
globalThis.__gvOnline.prefs.steamKeep = true;
live.sweepOnline(['FAKE79500', 'FAKE79501'], byTile);
expect('sweep, kept for Home: the online game keeps its sign-in, the offline one is cleared, the client list stays',
  cleared() === 'fake79501' && !signedOut());
const racerPath = '/data/ghostvr/games/FAKE79502/entry.ini';
Object.assign(globalThis.__gvOnline.games, {FAKE79502: racer});
globalThis.__gvOnline.prefs.steamOnline[racer.k] = true;
const sweepRacer = from => {
  globalThis.__gvOnline.infos = {[racer.k]: {kind: 'pc', tile: 'FAKE79502', source: from}};
  files.set(racerPath, flatOff);
  live.sweepOnline(['FAKE79502'], byTile);
  return files.get(racerPath);
};
expect('sweep: a Get from Steam copy gets the direct-calls line', sweepRacer('steam') === flatOn);
expect('sweep: a folder copy goes online without it', has(sweepRacer('folder'), 'steam = online') && !sweepRacer('folder').includes(DIRECT_CALLS));
delete globalThis.__gvOnline.prefs.steamOnline[racer.k];
reset();
live.clearAllSignIns(['FAKE79500', 'FAKE79501']);
expect('sign-out: every bottle cleared and the client list removed, even when kept', cleared() === 'fake79500,fake79501' && signedOut());

console.log(failed ? `${failed} failed` : 'steam online tests passed');
process.exit(failed ? 1 : 0);
