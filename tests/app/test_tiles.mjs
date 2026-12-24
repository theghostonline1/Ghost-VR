// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Tile numbers and registration (app/ghost-vr/src/data/tiles.js) against ShadowMount lists like the
// ones testers' consoles had, and prospero-win's launcher index: reports 58 and 70 (11-04, 11-05).
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-tiles-'));
const files = new Map();
const dirs = new Map();
const {extendedGame, helperProgram} = await import('../../app/ghost-vr/src/data/detect.js');
let games = [];
globalThis.__gv = {
  extendedGame,
  helperProgram,
  FileSystem: {
    exists: path => files.has(path) || dirs.has(path),
    readFile: path => { if (!files.has(path)) throw new Error('none'); return files.get(path); },
    writeFile: (path, text) => { files.set(path, text); },
    remove: path => { files.delete(path); },
    readDir: path => (dirs.get(path) || []).map(name => ({name, isDirectory: !files.has(`${path}/${name}`)})),
    chmod: (path, mode) => { globalThis.__gv.chmods.push([path, mode]); },
    mkdir: path => { if (!dirs.has(path)) dirs.set(path, []); },
    stat: path => (files.has(path) ? {size: files.get(path).length} : dirs.has(path) ? {size: 0} : null),
    rename: (from, to) => { if (!files.has(from)) throw new Error(`rename: no ${from}`); files.set(to, files.get(from)); files.delete(from); },
  },
  chmods: [],
  Archives: {},
  Http: {request: async () => ({json: () => ({status: 0, games})})},
  notes: [],
  prefs: {},
  tools: [],
  streaming: [],
};
// the real programHome (entry.js) and its folderOf, for refreshProgramHome
const entrySrc = readFileSync(join(source, 'entry.js'), 'utf8');
const homeAt = entrySrc.indexOf('export function programHome');
const programHomeSrc = "const folderOf = path => (path.includes('/') ? path.slice(0, path.lastIndexOf('/')) : '');\n"
  + entrySrc.slice(homeAt, entrySrc.indexOf('\n}\n', homeAt) + 3).replace('export function', 'function') + '\n';
// the real addonFor / addonLines (entry.js), for refreshAddon
const legacyAt = entrySrc.indexOf('export const onLegacyReframework');
const linesAt = entrySrc.indexOf('export function addonLines');
const addonSrc = "const clean = value => String(value ?? '').replace(/[\\r\\n]+/g, ' ').trim();\n"
  + entrySrc.slice(legacyAt, entrySrc.indexOf('\n', entrySrc.indexOf('export const addonFor')) + 1).replaceAll('export const', 'const')
  + entrySrc.slice(linesAt, entrySrc.indexOf('\n}\n', linesAt) + 3).replace('export function', 'function') + '\n';
writeFileSync(join(temp, 'unityvr.mjs'), readFileSync(join(source, 'unityvr.js'), 'utf8'));
writeFileSync(join(temp, 'tiles.mjs'), readFileSync(join(source, 'tiles.js'), 'utf8')
  .replace("import {Archives, Downloads, FileSystem, Http, Platform} from '@ps5-react/core';",
    "const {FileSystem, Http, Archives} = globalThis.__gv, Downloads = {}, Platform = {OS: 'ps5'};")
  .replace("import {coverOf, loadHero} from '../art.js';", 'const coverOf = () => null, loadHero = () => null;')
  .replace("import {typeOf} from '../theme.js';", 'const typeOf = () => ({color: "#8a8f9c"});')
  .replace("import {DATA_DIR, note, prefs} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = text => globalThis.__gv.notes.push(text), prefs = globalThis.__gv.prefs;")
  .replace("import {directCalls, isOnline, sweepOnline} from './steamonline.js';", 'const directCalls = () => false, isOnline = () => false, sweepOnline = () => [];')
  .replace("import {lastRunEnd, lastRunFacts} from './reports.js';", 'const lastRunEnd = tile => globalThis.__gv.runEnd?.[tile] ?? null, lastRunFacts = () => null;')
  .replace("import {cleanArgs} from './launchfile.js';", "const cleanArgs = text => String(text ?? '').replace(/[\\u0000-\\u001f]+/g, ' ').replace(/ {2,}/g, ' ').trim().slice(0, 500);")
  .replace("import {makeEntry, entryIni, paramJson, withSteamOnline, gameData, programHome, addonFor, addonLines, OLD_WINEDEBUG, WINEDEBUG, OVERRIDES_ADDED, SETTINGS_ADDED, RUNTIME, VENTURE, VENTURE_EXE,\n  DXVK_CONF, DXVK_ENV, OLD_DXVK_ENV, QUEST_RATE} from './entry.js';",
    programHomeSrc + addonSrc + "const makeEntry = null, entryIni = null, paramJson = null, withSteamOnline = entry => entry, gameData = key => globalThis.__gv.gamedata?.[key] || {}, OLD_WINEDEBUG = ['err+all,+loaddll', 'err+all,+loaddll,+dialog,+msgbox'], WINEDEBUG = 'err+all,warn+module,+loaddll,+dialog,+msgbox', OVERRIDES_ADDED = ['vulkan-1=b'], SETTINGS_ADDED = {refw: ['re2_fw_config.txt FirstPerson_Enabled=true']}, RUNTIME = {refw: 'pw020', quest: 'kit012', default: 'kit020'}, VENTURE = 'venture-0251', VENTURE_EXE = 'venture-runtime.exe', DXVK_CONF = 'dxvk.allowMemoryOvercommit = True\\ndxgi.maxDeviceMemory = 4096\\n', DXVK_ENV = 'DXVK_CONFIG_FILE=Z:/data/ghostvr/dxvk.conf', OLD_DXVK_ENV = 'DXVK_CONFIG=dxvk.allowMemoryOvercommit=True', QUEST_RATE = 'PW_PS5XR_REFRESH=90';")
  .replace("import {refreshQuestStorage} from './queststorage.js';", 'const refreshQuestStorage = () => [];').replace("import {subscribeMeta} from './meta.js';", 'const subscribeMeta = () => {};')
  .replace("import {needSpace} from './drives.js';", "const needSpace = (path, bytes, what) => globalThis.__gv.needSpace?.(path, bytes, what);")
  .replace("import {tool} from './engine.js';", 'const tool = async (name, args) => { globalThis.__gv.tools.push([name, args]); return globalThis.__gv.onTool?.(name, args); };')
  .replace("import {extendedGame, helperProgram, scanFolder} from './detect.js';", 'const extendedGame = globalThis.__gv.extendedGame, helperProgram = globalThis.__gv.helperProgram; const scanFolder = async dir => globalThis.__gv.scan?.(dir) || {openvr: []};')
  .replace("import {gameBySteam, gameByKey} from '../catalog/index.js';", 'const gameBySteam = () => null; const gameByKey = () => null;')
  .replace("import {UEVR_BASE, UEVR_PROFILE, UEVR_WHOSE, nextConfig, uevrPack, withTopSettings, withoutTopSettings} from './uevr.js';", "const nextConfig = (mine, last, next, keep) => `${mine}|${last}|${next}|${keep}`, UEVR_PROFILE = 'uevr-profile', UEVR_BASE = 'base', UEVR_WHOSE = '.ghostvr-profile', uevrPack = game => (game.k === 'steam:502500' ? {kit: '502500'} : null), withTopSettings = x => `TOP\\n${x.replace(/^TOP\\n/, '')}`, withoutTopSettings = x => x.replace(/^TOP\\n/, '');")
  .replace("import {STREAM_ENV, streams, streamingGames} from './remote.js';", "const STREAM_ENV = 'PW_GV_REMOTE=1', streams = () => false, streamingGames = () => globalThis.__gv.streaming;")
  .replace("import {pictureScale, withPictureScale} from './picture.js';", 'const pictureScale = () => null, withPictureScale = x => x;')
  .replace("import {handOffset, withHandOffset} from './handangle.js';", 'const handOffset = () => null, withHandOffset = x => x;')
  .replace("import {pictureWidth, withPictureWidth} from './picturewidth.js';", 'const pictureWidth = () => null, withPictureWidth = x => x;')
  .replace("import {refreshTextures, withPlayersTextures} from './textures.js';", 'const refreshTextures = () => [], withPlayersTextures = x => x;')
  .replace("'./unityvr.js'", "'./unityvr.mjs'")
  .replace("import {upscalingOf} from './upscalerstate.js';", 'const upscalingOf = () => ({on: false});')
  .replace("import {eyesInTurns} from './vrset.js';", 'const eyesInTurns = () => false;').replace("import {syncEyes} from './eyes.js';", 'const syncEyes = () => false;').replace("import {syncFirstPerson} from './firstperson.js';", 'const syncFirstPerson = () => false;').replace("import {syncGraphics, unrealLinesOf} from './graphics.js';", 'const syncGraphics = () => false, unrealLinesOf = () => [];')
  .replace("import RELEASE from './runtimes.json';", 'const RELEASE = {runtimes: {kit020: [], pw020: []}};')
  .replace('async function freeTitle()', 'export async function freeTitle()'));
const {SHADOWMOUNT_DOWN, UNIX_FIXES, patchDlls, registration, freeTitle, listTilesInIndex, refreshWinedebug, refreshTurns, TURNS, newUnrealCrash, SEH_TRACE, refreshDxvk, refreshOverrides, refreshSound, refreshLaunchArgs, hmdArgFor, setCustomArgs, customArgsOf, refreshProgramHome, refreshExtended, refreshDotnet, DOTNET_CHECK, refreshAddon, uevrLoaderDirs, placeUevrLoaderInPrefix, reclaimTileWine, applyBackdrops, refreshSettings, setPerfView, perfView, nextPerfView, rumbleStrength, setRumbleStrength, nextRumble, shellBehind, runtimeMoves, switchRuntimes, retiredRuntimes, openRuntimes, ntdllFor, unixFixFor, PE_FIXES, peFixFor, placeCaptureHelper, CAPTURE_DIR, placeOpenVrRuntime, openVr32Left, is32Bit, OPENVR_0911, markOpenVr0911, OPENVR_PATHS_JSON, setOwnGraphics, ownGraphics, writeUevrScripts, uevrDpadOnce, syncUevrProfile, layUevrScripts, withHeadDpad, UEVR_DPAD, uevrFrameLagOnce, withoutFrameLag, UEVR_NO_FRAME_LAG, staleStages, ventureMoves, switchVenture, freshenVenture, retiredVentures, refreshQuestRate, applyRuntimeFix, fixBeforeStart, removeTile, keepPrefix, takeKeptPrefix, savesIn, PREFIX_GAME} = await import(join(temp, 'tiles.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const row = (title, extra) => ({title_id: title, path: `/data/homebrew/${title}`, source_type: 'folder',
  managed: true, installed: true, mounted: true, source_available: true, ...extra});

// 70: the game's own tile, installed again by ShadowMount's folder scan (no manual mark)
games = [row('FAKE79002', {managed: false})];
expect('report 70: our own tile without the manual mark is ready, not a collision', await registration('FAKE79002') === 'ready');
games = [row('FAKE79002', {managed: false, installed: false})];
expect('the same, not installed yet: pending', await registration('FAKE79002') === 'pending');
games = [row('FAKE79002', {path: '/data/homebrew/SomeoneElse'})];
expect('another folder under that number is a collision', await registration('FAKE79002') === 'collision');
games = [row('FAKE79002', {managed: false, installed: false, mounted: false, source_available: false})];
expect('a removed tile\'s leftover row counts as gone', await registration('FAKE79002') === 'absent');

// a number ShadowMount still lists is not free, though no folder of it is left
dirs.set('/data/ghostvr/games', ['FAKE79000']);
games = [row('FAKE79000'), row('FAKE79001', {path: '/data/elsewhere/FAKE79001'})];
expect('a free number skips ShadowMount\'s rows', await freeTitle() === 'FAKE79002');
dirs.set('/data/prospero-win/prefixes', ['fake79002', 'hla', 'xrtest']);
expect('a removed tile\'s Wine prefix keeps its number taken', await freeTitle() === 'FAKE79003');
dirs.delete('/data/prospero-win/prefixes');

// 58: prospero-win's index named none of the tiles, so the shell opened its launcher
dirs.set('/data/ghostvr/games', ['FAKE79000', 'FAKE79001']);
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nid = FAKE79000\nprofile = fake79000\n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\nid = FAKE79001\nprofile = hla\n');
expect('no index: nothing written', listTilesInIndex().length === 0 && !files.has('/data/prospero-win/profiles/profiles.lst'));
files.set('/data/prospero-win/profiles/profiles.lst', '# my games\nnotepad.profile');
const added = listTilesInIndex();
const index = files.get('/data/prospero-win/profiles/profiles.lst');
expect('report 58: the tiles\' profiles are listed', added.join() === 'fake79000.profile,hla.profile' &&
  index === '# my games\nnotepad.profile\nfake79000.profile\nhla.profile\n');
expect('a second start adds nothing', listTilesInIndex().length === 0);

// reports 37, 42, 50: existing tiles get the dialog lines in their logs; a hand-set line stays
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nprofile = fake79000\nwinedebug = err+all,+loaddll\nargs = \n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\nprofile = hla\nwinedebug = err+all,+loaddll,+relay\n');
expect('old class winedebug refreshed, a hand-set one kept', refreshWinedebug().join() === 'FAKE79000' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini').includes('winedebug = err+all,warn+module,+loaddll,+dialog,+msgbox\nargs') &&
  files.get('/data/ghostvr/games/FAKE79001/entry.ini').includes('+relay'));
expect('and only once', refreshWinedebug().length === 0);
// DOOM VFR 408: Wine ended the last run on an unhandled exception: the next launch carries Wine's exception trace;
// a hand-set winedebug is never touched; a clean run after it takes the trace off.
globalThis.__gv.runEnd = {FAKE79000: 'unhandled', FAKE79001: 'unhandled'};
expect('unhandled exception: the next launch traces exceptions, a hand-set one kept', refreshWinedebug().join() === 'FAKE79000' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini').includes(`winedebug = err+all,warn+module,+loaddll,+dialog,+msgbox${SEH_TRACE}\n`) &&
  files.get('/data/ghostvr/games/FAKE79001/entry.ini').includes('winedebug = err+all,+loaddll,+relay\n'));
expect('still unhandled: left as it is', refreshWinedebug().length === 0);
globalThis.__gv.runEnd = {FAKE79000: 'clean'};
refreshWinedebug();
globalThis.__gv.runEnd = {FAKE79000: 'early'};
expect('Wine ended before VR loaded (UnLoop 457): the next launch traces exceptions too', refreshWinedebug().join() === 'FAKE79000' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini').includes(`+msgbox${SEH_TRACE}\n`));
globalThis.__gv.runEnd = {FAKE79000: null};
expect('no finished run: left as it is', refreshWinedebug().length === 0);
// Fallout 4 VR 688: its threads kept every core and the title's loop got no turn (1.4.5's log); a mark makes the next start's
// threads take turns. Two cores busy is not that, a tile with the mark keeps it, and a tile without a run gets none.
{
  const runs = {FAKE79000: "PW_WINE64 the title's loop had no turn for 49627 ms, 12.9 cores busy meanwhile", FAKE79001: "PW_WINE64 the title's loop had no turn for 3073 ms, 2.0 cores busy meanwhile"};
  const marked = refreshTurns(['FAKE79000', 'FAKE79001', 'FAKE79002'], title => runs[title]);
  expect('688: a run whose threads held every core gets the mark, two cores do not', marked.join() === 'FAKE79000' &&
    files.get(`/data/ghostvr/games/FAKE79000/${TURNS}`).startsWith("the title's loop had no turn for 49627 ms") && !files.has(`/data/ghostvr/games/FAKE79001/${TURNS}`));
  expect('688: and only once', refreshTurns(['FAKE79000'], title => runs[title]).length === 0);
  files.delete(`/data/ghostvr/games/FAKE79000/${TURNS}`);
}
globalThis.__gv.runEnd = {FAKE79000: 'clean'};
expect('a clean run: the trace comes off', refreshWinedebug().join() === 'FAKE79000' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini').includes('winedebug = err+all,warn+module,+loaddll,+dialog,+msgbox\n'));
globalThis.__gv.runEnd = {};
// Bodycam 527: Unreal caught its own crash and the run ended from the system menu (no run end Wine saw); its new
// crash record turns the trace on, once; a record already seen doesn't
{
  const crashDir = '/data/prospero-win/prefixes/fake79000/drive_c/users/prospero/AppData/Local/Bodycam/Saved/Crashes/UECC-1';
  files.set(`${crashDir}/CrashContext.runtime-xml`, '<ErrorMessage>EXCEPTION_ACCESS_VIOLATION</ErrorMessage>');
  for (const [d, n] of [['/data/prospero-win/prefixes/fake79000/drive_c/users/prospero/AppData/Local', 'Bodycam'],
    ['/data/prospero-win/prefixes/fake79000/drive_c/users/prospero/AppData/Local/Bodycam', 'Saved'],
    ['/data/prospero-win/prefixes/fake79000/drive_c/users/prospero/AppData/Local/Bodycam/Saved', 'Crashes'],
    ['/data/prospero-win/prefixes/fake79000/drive_c/users/prospero/AppData/Local/Bodycam/Saved/Crashes', 'UECC-1'],
    [crashDir, 'CrashContext.runtime-xml']]) dirs.set(d, [...new Set([...(dirs.get(d) || []), n])]);
  globalThis.__gv.runEnd = {FAKE79000: null};
  expect('a new Unreal crash record: the next launch traces exceptions', refreshWinedebug(['FAKE79000']).join() === 'FAKE79000' &&
    files.get('/data/ghostvr/games/FAKE79000/entry.ini').includes(`+msgbox${SEH_TRACE}\n`));
  expect('the same record again: nothing new', newUnrealCrash('FAKE79000') === false);
  globalThis.__gv.runEnd = {FAKE79000: 'clean'};
  expect('a clean run after it: the trace comes off', refreshWinedebug(['FAKE79000']).join() === 'FAKE79000');
  globalThis.__gv.runEnd = {};
}
// Borderlands 2 VR 334/431: tiles on the 1.0.12 default (with or without the trace) get warn+module, the trace kept
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nwinedebug = err+all,+loaddll,+dialog,+msgbox\n');
files.set('/data/ghostvr/games/FAKE79002/entry.ini', `[game]\nwinedebug = err+all,+loaddll,+dialog,+msgbox${SEH_TRACE}\n`);
expect('1.0.12 default -> failed DLL loads logged too, its trace kept', refreshWinedebug(['FAKE79000', 'FAKE79002']).join() === 'FAKE79000,FAKE79002' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini').includes('winedebug = err+all,warn+module,+loaddll,+dialog,+msgbox\n') &&
  files.get('/data/ghostvr/games/FAKE79002/entry.ini').includes(`winedebug = err+all,warn+module,+loaddll,+dialog,+msgbox${SEH_TRACE}\n`));
files.delete('/data/ghostvr/games/FAKE79002/entry.ini');

// Reports 189/192 (HL:A out of memory on kit020): DXVK's options come from dxvk.conf, with the card named 4 GB;
// old tiles' DXVK_CONFIG line is swapped for the file's, a hand-set DXVK line stays.
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nid = FAKE79000\n[env]\nMESA_VK_WSI_HEADLESS_SWAPCHAIN=true\nDXVK_CONFIG=dxvk.allowMemoryOvercommit=True\n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\nid = FAKE79001\n[env]\nDXVK_CONFIG=dxgi.maxFrameRate=60\n');
expect('dxvk: old line swapped, a hand-set one kept', refreshDxvk(['FAKE79000', 'FAKE79001']).join() === 'FAKE79000' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini').includes('\nDXVK_CONFIG_FILE=Z:/data/ghostvr/dxvk.conf\n') &&
  files.get('/data/ghostvr/games/FAKE79001/entry.ini').includes('DXVK_CONFIG=dxgi.maxFrameRate=60'));
expect('dxvk.conf written: overcommit and the 4 GB card', (files.get('/data/ghostvr/dxvk.conf') || '').includes('dxgi.maxDeviceMemory = 4096') &&
  files.get('/data/ghostvr/dxvk.conf').includes('dxvk.allowMemoryOvercommit = True'));
expect('dxvk: and only once', refreshDxvk(['FAKE79000', 'FAKE79001']).length === 0);

// A shell fix reaches tiles already on Home: each tile's mark names the kit shell.zip it has.
files.set('/data/homebrew/FAKE79000/eboot.bin', 'shell');
files.set('/data/homebrew/FAKE79001/eboot.bin', 'shell');
files.set('/data/homebrew/FAKE79001/.ghostvr-shell', '1608321');
expect('HARD BULLET: a tile with an older or no shell mark is behind', shellBehind(['FAKE79000', 'FAKE79001'], '1611000').join() === '/data/homebrew/FAKE79000,/data/homebrew/FAKE79001');
expect('a tile with the kit\'s shell is not', shellBehind(['FAKE79000', 'FAKE79001'], '1608321').join() === '/data/homebrew/FAKE79000');
expect('no shell in the kit (the Mac preview): nothing', shellBehind(['FAKE79000'], '-1').length === 0);

// Report 100: tiles made before vulkan-1=b get it on their overrides line once; a hand-set vulkan-1 stays.
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\noverrides = d3d8,d3d9,d3d10core,d3d11,d3d12,d3d12core,dxgi=n;openvr_api=n\nargs = \n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\noverrides = dxgi=n;vulkan-1=n\n');
expect('vulkan-1=b added to an old tile, a hand-set one kept', refreshOverrides(['FAKE79000', 'FAKE79001']).join() === 'FAKE79000' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini').includes('overrides = d3d8,d3d9,d3d10core,d3d11,d3d12,d3d12core,dxgi=n;openvr_api=n;vulkan-1=b\nargs'));
expect('and only once', refreshOverrides(['FAKE79000', 'FAKE79001']).length === 0);

// Settings > Game sound on the TV too: PW_VR_AUDIO=tv in every tile's [env], and out again.
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nid = FAKE79000\n[env]\nDXVK_NO_VR=1\n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\nid = FAKE79001\n');
expect('on: the line goes into [env], a tile without [env] gets one', refreshSound(['FAKE79000', 'FAKE79001'], true).join() === 'FAKE79000,FAKE79001' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini') === '[game]\nid = FAKE79000\n[env]\nPW_VR_AUDIO=tv\nDXVK_NO_VR=1\n' &&
  files.get('/data/ghostvr/games/FAKE79001/entry.ini').endsWith('[env]\nPW_VR_AUDIO=tv\n'));
expect('on again: nothing to write', refreshSound(['FAKE79000', 'FAKE79001'], true).length === 0);
expect('off: the line goes, the rest stays', refreshSound(['FAKE79000'], false).join() === 'FAKE79000' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini') === '[game]\nid = FAKE79000\n[env]\nDXVK_NO_VR=1\n');
// Report 80: a tile made without Steam's VR entry arguments gets them (catalog `l`), once, only when
// its args line is empty and it starts Steam's program.
const STEAM = {1232570: {l: ['PaperBeast.exe', '-store steam']}, 218620: {l: ['PAYDAY2.exe', '-vr']}};
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nexe = PaperBeast.exe\nargs = \ngraphics = \nsteam_appid = 1232570\n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\nexe = payday2_win32_release.exe\nargs = \nsteam_appid = 218620\n');
files.set('/data/ghostvr/games/FAKE79002/entry.ini', '[game]\nexe = PaperBeast.exe\nargs = -mine\nsteam_appid = 1232570\n');
expect('Steam launch arguments: an empty args line gets them', refreshLaunchArgs(['FAKE79000', 'FAKE79001', 'FAKE79002'], id => STEAM[id]).join() === 'FAKE79000 (-store steam)' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini') === '[game]\nexe = PaperBeast.exe\nargs = -store steam\ngraphics = \nsteam_appid = 1232570\n');
expect('another program or the tile\'s own arguments: left alone', files.get('/data/ghostvr/games/FAKE79001/entry.ini').includes('args = \n') &&
  files.get('/data/ghostvr/games/FAKE79002/entry.ini').includes('args = -mine'));
expect('and only once', refreshLaunchArgs(['FAKE79000'], id => STEAM[id]).length === 0);
// Paper Beast 332: `XR Enabled=False`, openvr_api.dll never loaded. Unity's VR switch where boot.config doesn't start it.
const unityGame = (title, boot, plugin = 'Plugins/x86_64/openvr_api.dll', args = '-store steam', method = 'openvr') => {
  const dir = `/mnt/ext1/${title}`;
  files.set(`/data/ghostvr/games/${title}/entry.ini`, `[game]\ndir = ${dir}\nexe = Game.exe\nmethod = ${method}\nargs = ${args}\n`);
  if (boot !== null) files.set(`${dir}/Game_Data/boot.config`, boot);
  if (plugin) files.set(`${dir}/Game_Data/${plugin}`, 'x');
};
unityGame('FAKE79100', 'gfx-enable-gfx-jobs=1\nvr-enabled=0\n');
unityGame('FAKE79101', 'vr-enabled=1\nvr-device-list=None,OpenVR,Oculus\n', 'Plugins/openvr_api.dll', '');
unityGame('FAKE79102', 'vr-enabled=1\nvr-device-list=OpenVR,Oculus\n');
unityGame('FAKE79103', 'vr-enabled=0\n', null);
unityGame('FAKE79104', null);
unityGame('FAKE79105', 'vr-enabled=0\n', 'Plugins/x86_64/openvr_api.dll', '-vrmode openvr');
unityGame('FAKE79106', 'vr-enabled=0\n', 'Plugins/x86_64/openvr_api.dll', '', 'openxr');
const unityTitles = ['FAKE79100', 'FAKE79101', 'FAKE79102', 'FAKE79103', 'FAKE79104', 'FAKE79105', 'FAKE79106'];
const switched = refreshLaunchArgs(unityTitles, () => null);
expect('Unity VR switch: VR off in boot.config, or another device first, and OpenVR\'s plugin there',
  switched.join() === 'FAKE79100 (-store steam -vrmode OpenVR),FAKE79101 (-vrmode OpenVR)');
expect('Unity VR switch: added to the arguments already there',
  files.get('/data/ghostvr/games/FAKE79100/entry.ini').includes('args = -store steam -vrmode OpenVR\n') &&
  files.get('/data/ghostvr/games/FAKE79101/entry.ini').includes('args = -vrmode OpenVR\n'));
expect('Unity VR switch: OpenVR first, no plugin, no boot.config, already there or not OpenVR: left alone',
  ['FAKE79102', 'FAKE79103', 'FAKE79104'].every(t => files.get(`/data/ghostvr/games/${t}/entry.ini`).includes('args = -store steam\n')) &&
  files.get('/data/ghostvr/games/FAKE79105/entry.ini').includes('args = -vrmode openvr\n') &&
  files.get('/data/ghostvr/games/FAKE79106/entry.ini').includes('args = \n'));
// Unity 5 (no boot.config): the list in globalgamemanagers, strings with their length in front. BeacHouSeX 611 (5.5.0f3).
const listed = (...names) => [names.length, ...names.flatMap(n => [n])].map((v, i) => i ? `${String.fromCharCode(v.length)}\0\0\0${v}${'\0'.repeat((4 - v.length % 4) % 4)}` : `${String.fromCharCode(v)}\0\0\0`).join('');
const unity5 = (title, names, args = '', plugin) => {
  unityGame(title, null, plugin, args);
  files.set(`/mnt/ext1/${title}/Game_Data/globalgamemanagers`, `\0\0\x05\x005.5.0f3\0\ufffd\ufffd\x04\0\0\0None\x09\0\0\0Something\0\0\0${names ? listed(...names) : ''}\x01\0\0\0\ufffd`);
};
unity5('FAKE79120', ['None', 'OpenVR']);
unity5('FAKE79121', ['Oculus', 'None', 'OpenVR'], '-screen-width 1280');
unity5('FAKE79122', ['Oculus', 'OpenVR']);
unity5('FAKE79123', ['Oculus', 'None']);
unity5('FAKE79124', ['OpenVR', 'Oculus', 'None']);
unity5('FAKE79125', null);
unity5('FAKE79126', ['None', 'OpenVR'], '', null);
expect('Unity 5: "None" before OpenVR in the game\'s list: the switch; every other list: left alone',
  refreshLaunchArgs(['FAKE79120', 'FAKE79121', 'FAKE79122', 'FAKE79123', 'FAKE79124', 'FAKE79125', 'FAKE79126'], () => null).join() ===
  'FAKE79120 (-vrmode OpenVR),FAKE79121 (-screen-width 1280 -vrmode OpenVR)');
expect('Unity VR switch: only once', refreshLaunchArgs(unityTitles, () => null).length === 0);
// Portal 2 VR 622: the mod's bin/d3d9.dll ends the game when -insecure isn't on the line (its dllmain.cpp), and the tile had none
const sourceGame = (title, args = '', has = ['bin/d3d9.dll', 'VR/SteamVRActionManifest/action_manifest.json'], method = 'openvr') => {
  const dir = `/mnt/ext1/${title}`;
  files.set(`/data/ghostvr/games/${title}/entry.ini`, `[game]\ndir = ${dir}\nexe = portal2.exe\nmethod = ${method}\nargs = ${args}\n`);
  for (const file of has) files.set(`${dir}/${file}`, 'x');
};
sourceGame('FAKE79110');
sourceGame('FAKE79111', '-insecure -novid');
sourceGame('FAKE79112', '', ['bin/d3d9.dll']);
sourceGame('FAKE79113', '+map sp_a1_intro1');
sourceGame('FAKE79114', '', undefined, 'uevr');
sourceGame('FAKE79115');
files.set('/mnt/ext1/FAKE79115/left4dead2', 'x');
const sourceTitles = ['FAKE79110', 'FAKE79111', 'FAKE79112', 'FAKE79113', 'FAKE79114', 'FAKE79115'];
const argsOf = title => /^args = (.*)$/m.exec(files.get(`/data/ghostvr/games/${title}/entry.ini`))[1];
expect('Source VR mod: its launch line on the tiles that have the mod and not the line', refreshLaunchArgs(sourceTitles, () => null).length === 3 &&
  /^-insecure -window -novid .*\+mat_queue_mode 0 .*-width 1280 -height 720$/.test(argsOf('FAKE79110')) && argsOf('FAKE79113').startsWith('+map sp_a1_intro1 -insecure ') &&
  argsOf('FAKE79115').endsWith('+crosshair 0'));
expect('Source VR mod: the player\'s own -insecure line, a game without the mod, another method: left alone',
  argsOf('FAKE79111') === '-insecure -novid' && argsOf('FAKE79112') === '' && argsOf('FAKE79114') === '');
expect('Source VR mod: only once', refreshLaunchArgs(sourceTitles, () => null).length === 0);
// Into the Radius 434: Steam's VR entry "-hmd=SteamVr" on an OpenXR install: Unreal started SteamVR, no OpenXR at all
expect('-hmd=SteamVr on OpenXR -> OpenXRHMD', hmdArgFor('openxr', '-hmd=SteamVr -vr') === '-hmd=OpenXRHMD -vr');
expect('-hmd=OpenXR on OpenVR -> SteamVR', hmdArgFor('openvr', '-vr -hmd=OpenXR') === '-vr -hmd=SteamVR');
expect('the right one, another plugin, no -hmd, or another method: left as it is',
  hmdArgFor('openxr', '-hmd=OpenXRHMD') === '-hmd=OpenXRHMD' && hmdArgFor('openxr', '-hmd=OculusHMD') === '-hmd=OculusHMD' &&
  hmdArgFor('openxr', '-vr') === '-vr' && hmdArgFor('uevr', '-hmd=SteamVR') === '-hmd=SteamVR' && hmdArgFor('openxr', '') === '');
files.set('/data/ghostvr/games/FAKE79028/entry.ini', '[game]\nexe = IntoTheRadius/Binaries/Win64/IntoTheRadius-Win64-Shipping.exe\nmethod = openxr\nargs = -hmd=SteamVr -vr\nsteam_appid = 1012790\n');
expect('an existing tile gets the plugin its install serves', refreshLaunchArgs(['FAKE79028'], () => null).join() === 'FAKE79028 (-hmd=OpenXRHMD -vr)' &&
  files.get('/data/ghostvr/games/FAKE79028/entry.ini').includes('args = -hmd=OpenXRHMD -vr\n'));
expect('  ...once', refreshLaunchArgs(['FAKE79028'], () => null).length === 0);
// Discord suggestion 1572174627155873842 (impurfect): the player's own launch arguments, after Ghost VR's, in both records
files.set('/data/ghostvr/games/FAKE79029/game.json', JSON.stringify({key: 'steam:1', dir: '/mnt/ext1/kayak', exe: 'Kayak.exe', tile: 'FAKE79029'}));
files.set('/mnt/ext1/kayak/ghostvr.json', JSON.stringify({key: 'steam:1', dir: '/mnt/ext1/kayak', exe: 'Kayak.exe', tile: 'FAKE79029'}));
files.set('/data/ghostvr/games/FAKE79029/entry.ini', '[game]\nexe = Kayak.exe\nmethod = openvr\nargs = -vr\n');
expect('launch arguments: set, after Ghost VR\'s own, in both records', setCustomArgs('FAKE79029', '  -force-d3d11\n  -windowed ') &&
  files.get('/data/ghostvr/games/FAKE79029/entry.ini').includes('args = -vr -force-d3d11 -windowed\n') &&
  customArgsOf('FAKE79029') === '-force-d3d11 -windowed' &&
  JSON.parse(files.get('/mnt/ext1/kayak/ghostvr.json')).custom_args === '-force-d3d11 -windowed');
expect('launch arguments: changed, Ghost VR\'s own kept', setCustomArgs('FAKE79029', '-dx11') &&
  files.get('/data/ghostvr/games/FAKE79029/entry.ini').includes('args = -vr -dx11\n'));
expect('launch arguments: taken off', setCustomArgs('FAKE79029', '') && files.get('/data/ghostvr/games/FAKE79029/entry.ini').includes('args = -vr\n') &&
  customArgsOf('FAKE79029') === '' && !('custom_args' in JSON.parse(files.get('/mnt/ext1/kayak/ghostvr.json'))));
expect('no record: nothing set', setCustomArgs('FAKE79099', '-vr') === false);
// a player's own -hmd= isn't turned to the install's
setCustomArgs('FAKE79029', '-hmd=SteamVR');
files.set('/data/ghostvr/games/FAKE79029/entry.ini', '[game]\nexe = Kayak.exe\nmethod = openxr\nargs = -vr -hmd=SteamVR\n');
expect('the player\'s own -hmd= stays', refreshLaunchArgs(['FAKE79029'], () => null).length === 0 &&
  files.get('/data/ghostvr/games/FAKE79029/entry.ini').includes('args = -vr -hmd=SteamVR\n'));
// 0.9.10: the shell loads Wine from its runtime's folder, so a tile on the kit's shell drops its copy;
// a tile on an older shell, or whose runtime has no Wine, keeps it.
for (const t of ['FAKE79000', 'FAKE79001', 'FAKE79002']) dirs.set(`/data/homebrew/${t}/win`, []);
files.set('/data/homebrew/FAKE79000/.ghostvr-shell', '1700000');
files.set('/data/homebrew/FAKE79001/.ghostvr-shell', '1608321');
files.set('/data/homebrew/FAKE79002/.ghostvr-shell', '1700000');
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nruntime = kit012\n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\nruntime = kit012\n');
files.set('/data/ghostvr/games/FAKE79002/entry.ini', '[game]\nruntime = pw020\n');
files.set('/data/ghostvr/runtime/kit012/win/wine/lib/wine/x86_64-unix/ntdll.prx', 'prx');
globalThis.__gv.tools.length = 0;
// 0.9.12: not before the runtime's files are open to the games (reports 133-156: the unpacker's 0666
// files, `load_prx failed due to 0xd`), so a console whose runtime would refuse keeps its working copy
expect('Wine: a tile keeps its copy while its runtime\'s files aren\'t open to the games',
  (await reclaimTileWine(['FAKE79000'], '1700000')).length === 0 && globalThis.__gv.tools.length === 0);
files.set('/data/ghostvr/runtime/kit012/.ghostvr-open', '1761');
const reclaimed = await reclaimTileWine(['FAKE79000', 'FAKE79001', 'FAKE79002'], '1700000');
expect('Wine: only the tile on the kit\'s shell with its runtime\'s Wine there loses its copy', reclaimed.join() === 'FAKE79000' &&
  JSON.stringify(globalThis.__gv.tools) === JSON.stringify([['rmtree', {path: '/data/homebrew/FAKE79000/win'}]]));
expect('Wine: nothing on the Mac preview (no shell in the kit)', (await reclaimTileWine(['FAKE79000'], '-1')).length === 0);
// 1.0 (Imperfect, 11-16): Home shows a tile's background only from pic0.dds; a tile made before gets one from
// the art it kept, with its title so the console's /user/appmeta copy is refreshed; a tile that has one is left.
files.set('/data/homebrew/FAKE79000/sce_sys/param.json', '{}');
files.set('/data/homebrew/FAKE79001/sce_sys/param.json', '{}');
files.set('/data/homebrew/FAKE79001/sce_sys/pic0.dds', 'dds');
files.set('/data/ghostvr/games/FAKE79000/art/hero.jpg', 'jpg');
games = [];
globalThis.__gv.tools.length = 0;
const backdrops = await applyBackdrops(['FAKE79000', 'FAKE79001', 'FAKE79002']);
const artCall = globalThis.__gv.tools[0];
expect('backgrounds: only the tile without pic0.dds is drawn again, from its kept art and with its title',
  backdrops.join() === 'FAKE79000' && globalThis.__gv.tools.length === 1 && artCall[0] === 'art' &&
  artCall[1].out === '/data/homebrew/FAKE79000/sce_sys' && artCall[1].title === 'FAKE79000' &&
  artCall[1].hero === '/data/ghostvr/games/FAKE79000/art/hero.jpg' && !('cover' in artCall[1]) && /^#/.test(artCall[1].color));
// An installed tile also loses its console record, so ShadowMount installs it again (Home reads the
// background only at install, console 11-16).
files.delete('/data/homebrew/FAKE79000/sce_sys/pic0.dds');
games = [{title_id: 'FAKE79000', path: '/data/homebrew/FAKE79000', installed: true, source_available: true, source_type: 'folder', managed: true}];
globalThis.__gv.tools.length = 0;
await applyBackdrops(['FAKE79000']);
expect('backgrounds: an installed tile is removed from the console\'s list after its art, to install again',
  JSON.stringify(globalThis.__gv.tools.map(([name]) => name)) === '["art","remove"]' &&
  globalThis.__gv.tools[1][1].title === 'FAKE79000');
games = [];
// User 11-08: REFramework games start in first person; an RE2 tile made before gets the line once, a
// tile that set the key itself keeps it.
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nmethod = refw\n\n[settings]\nre2_fw_config.txt VR_AlternateFrameRendering=true\n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\nmethod = refw\n\n[settings]\nre2_fw_config.txt FirstPerson_Enabled=false\n');
files.set('/data/ghostvr/games/FAKE79002/entry.ini', '[game]\nmethod = openvr\n');
expect('first person: added to an REFramework tile\'s [settings]', refreshSettings(['FAKE79000', 'FAKE79001', 'FAKE79002']).join() === 'FAKE79000' &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini') === '[game]\nmethod = refw\n\n[settings]\nre2_fw_config.txt FirstPerson_Enabled=true\nre2_fw_config.txt VR_AlternateFrameRendering=true\n');
expect('first person: a tile\'s own value stays, and only once', files.get('/data/ghostvr/games/FAKE79001/entry.ini').includes('FirstPerson_Enabled=false') &&
  refreshSettings(['FAKE79000', 'FAKE79001']).length === 0);
files.set('/data/ghostvr/games/FAKE79003/entry.ini', '[game]\nmethod = refw\nsteam_appid = 883710\n\n[settings]\nre2_fw_config.txt VR_ForceAntiAliasing=false\n');
const RE2 = {'steam:883710': {settings: ['re2_fw_config.txt VR_AlternateFrameRendering=true']}};
expect('settings: the game\'s own data line too (RE2 AFR), with the class line', refreshSettings(['FAKE79003'], key => RE2[key]).join() === 'FAKE79003' &&
  files.get('/data/ghostvr/games/FAKE79003/entry.ini').includes('FirstPerson_Enabled=true\nre2_fw_config.txt VR_AlternateFrameRendering=true\nre2_fw_config.txt VR_ForceAntiAliasing=false'));
// prospero-win moved on (kit020): tiles on older runtimes move once the new one is in, and only then
// take the kit's shell; runtimes no tile names go.
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nmethod = refw\nruntime = kit012\n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\nmethod = openvr\nruntime = kit012\n');
files.set('/data/ghostvr/games/FAKE79002/entry.ini', '[game]\nmethod = uevr\nruntime = kit020\n');
files.set('/data/ghostvr/games/FAKE79004/entry.ini', '[game]\nmethod = quest\nruntime = kit012\n');
expect('runtime: a Quest tile stays on kit012', runtimeMoves(['FAKE79004']).length === 0);
const three = ['FAKE79000', 'FAKE79001', 'FAKE79002'];
expect('runtime: tiles on older runtimes are found', JSON.stringify(runtimeMoves(three)) ===
  JSON.stringify([{title: 'FAKE79000', from: 'kit012', to: 'pw020'}, {title: 'FAKE79001', from: 'kit012', to: 'kit020'}]));
for (const t of three) files.set(`/data/homebrew/${t}/eboot.bin`, 'eboot');
expect('shell: a tile still on an older runtime keeps its shell', shellBehind(three, '1800000').join() === '/data/homebrew/FAKE79002');
expect('runtime: nothing moves before the runtime is in', switchRuntimes(runtimeMoves(three), () => false).length === 0 &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini').includes('runtime = kit012'));
expect('runtime: moved once it is in', switchRuntimes(runtimeMoves(three), name => name === 'kit020' || name === 'pw020').length === 2 &&
  files.get('/data/ghostvr/games/FAKE79000/entry.ini') === '[game]\nmethod = refw\nruntime = pw020\n' &&
  files.get('/data/ghostvr/games/FAKE79001/entry.ini') === '[game]\nmethod = openvr\nruntime = kit020\n' && runtimeMoves(three).length === 0);
expect('shell: then every tile takes the kit\'s shell', shellBehind(three, '1800000').length === 3);
// RE2 481/529: its pw020 crashed in RADV (vkCreateComputePipelines); gamedata gives it its own runtime (kit028 + ntdll 1900)
files.set('/data/ghostvr/games/FAKE79005/entry.ini', '[game]\nmethod = refw\nsteam_appid = 883710\nruntime = pw020\n');
files.set('/data/ghostvr/games/FAKE79006/entry.ini', '[game]\nmethod = refw\nsteam_appid = 418370\nruntime = pw020\n');
{
  const data = key => ({'steam:883710': {runtime: 'kit028'}})[key] || {};
  expect('runtime: a game\'s own runtime wins over its method\'s (RE2 to kit028), RE7 stays on pw020',
    JSON.stringify(runtimeMoves(['FAKE79005', 'FAKE79006'], data)) === JSON.stringify([{title: 'FAKE79005', from: 'pw020', to: 'kit028'}]));
}
dirs.set('/data/ghostvr/runtime', ['pw020', 'kit012', 'kit020', 'kit020.part', 'venture-0201']);
files.set('/data/ghostvr/games/FAKE79000/entry.ini', '[game]\nmethod = refw\nruntime = pw020\n');
expect('runtime: Wine runtimes no tile names go (not the current one), nothing else', retiredRuntimes(three, name => name !== 'venture-0201').join() === 'kit012');
expect('runtime: a kept runtime no tile uses goes too', retiredRuntimes(['FAKE79001'], name => name !== 'venture-0201').join() === 'pw020,kit012');
// The Thrill of the Fight 2 (Discord 12-16): a Quest tile already on Home keeps no Venture behind its back. Its entry
// changes to this release's once that is in, with nothing else of it changed; the old folder goes when no tile names it.
{
  const old = '[game]\nid = FAKE79007\ndir = /data/ghostvr/runtime/venture-0201\nexe = venture-runtime.exe\nmethod = quest\nruntime = kit012\nargs = --runtime-worker --game "Z:\\data\\venture-0201"\n';
  files.set('/data/ghostvr/games/FAKE79007/entry.ini', old);
  files.set('/data/ghostvr/games/FAKE79008/entry.ini', old.replace('venture-0201\nexe', 'venture-0251\nexe'));
  const tiles = ['FAKE79007', 'FAKE79008', 'FAKE79000'];
  expect('Venture: a Quest tile on an older one is found, PC tiles are not',
    JSON.stringify(ventureMoves(tiles)) === JSON.stringify([{title: 'FAKE79007', from: 'venture-0201'}]));
  expect('Venture: nothing moves before the new one is in', switchVenture(ventureMoves(tiles)).length === 0 &&
    files.get('/data/ghostvr/games/FAKE79007/entry.ini') === old);
  dirs.set('/data/ghostvr/runtime', ['kit012', 'venture-0201', 'venture-0251', 'venture-0251.part']);
  expect('Venture: the old folder stays while a tile starts it', retiredVentures(tiles).length === 0);
  files.set('/data/ghostvr/runtime/venture-0251/venture-runtime.exe', 'MZ');
  expect('Venture: moved once it is in, only its folder line', switchVenture(ventureMoves(tiles)).join() === 'FAKE79007 venture-0201->venture-0251' &&
    files.get('/data/ghostvr/games/FAKE79007/entry.ini') === old.replace('venture-0201\nexe', 'venture-0251\nexe') && ventureMoves(tiles).length === 0);
  expect('Venture: then the old folder goes, nothing else', retiredVentures(tiles).join() === 'venture-0201');
  for (const t of ['FAKE79007', 'FAKE79008']) files.delete(`/data/ghostvr/games/${t}/entry.ini`);
  files.delete('/data/ghostvr/runtime/venture-0251/venture-runtime.exe');
}
// The Thrill of the Fight 2 (616): Quest tiles get a Quest 3's 90 Hz once, PC tiles and a tile with a rate of its own don't.
{
  const at = t => `/data/ghostvr/games/${t}/entry.ini`;
  files.set(at('FAKE79007'), '[game]\nmethod = quest\nruntime = kit012\n\n[env]\nMESA=true\nPW_VR_AUDIO=tv\n\n[settings]\n');
  files.set(at('FAKE79008'), '[game]\nmethod = quest\n\n[env]\nPW_PS5XR_REFRESH=120\n');
  files.set(at('FAKE79000'), '[game]\nmethod = openxr\n\n[env]\nMESA=true\n');
  const pc = files.get(at('FAKE79000')), own = files.get(at('FAKE79008'));
  expect('quest rate: 90 Hz on a Quest tile, first in its [env]', refreshQuestRate(['FAKE79007', 'FAKE79008', 'FAKE79000']).join() === 'FAKE79007' &&
    files.get(at('FAKE79007')).includes('[env]\nPW_PS5XR_REFRESH=90\nMESA=true\nPW_VR_AUDIO=tv\n\n[settings]'));
  expect('quest rate: once, and not over a tile\'s own rate or on a PC game', refreshQuestRate(['FAKE79007', 'FAKE79008', 'FAKE79000']).length === 0 &&
    files.get(at('FAKE79008')) === own && files.get(at('FAKE79000')) === pc);
  for (const t of ['FAKE79007', 'FAKE79008']) files.delete(at(t));
}
// Reports 133-156 (0.9.11): every file of a runtime the unpacker wrote is opened to the games, once,
// folders included; a runtime with the mark, or with no Wine, is left alone.
dirs.set('/data/ghostvr/runtime', ['pw020', 'kit012', 'venture-0201', 'kit012.part']);
dirs.set('/data/ghostvr/runtime/pw020', ['win', '.ghostvr-runtime']);
files.set('/data/ghostvr/runtime/pw020/.ghostvr-runtime', 'v0.9.0-beta');
dirs.set('/data/ghostvr/runtime/pw020/win', ['wine']);
dirs.set('/data/ghostvr/runtime/pw020/win/wine', ['ntdll.prx', 'kernel32.dll']);
files.set('/data/ghostvr/runtime/pw020/win/wine/ntdll.prx', 'prx');
files.set('/data/ghostvr/runtime/pw020/win/wine/kernel32.dll', 'dll');
dirs.set('/data/ghostvr/runtime/venture-0201', ['venture.jar']);
globalThis.__gv.chmods.length = 0;
const opened = openRuntimes();
const modes = globalThis.__gv.chmods;
expect('runtime files: pw020 opened (3 files), kit012 already marked, venture has no Wine',
  opened.join() === 'pw020 (3)' && files.get('/data/ghostvr/runtime/pw020/.ghostvr-open') === '3');
expect('runtime files: every file and folder 0777',
  ['/data/ghostvr/runtime/pw020', '/data/ghostvr/runtime/pw020/win', '/data/ghostvr/runtime/pw020/win/wine',
    '/data/ghostvr/runtime/pw020/win/wine/ntdll.prx', '/data/ghostvr/runtime/pw020/win/wine/kernel32.dll']
    .every(path => modes.some(([p, m]) => p === path && m === 0o777)));
expect('runtime files: once', openRuntimes().length === 0);
// The thread table fix: the patched ntdll is laid only over the shipped file of the size it was made from.
const stage = '/data/ghostvr/cache/runtime-fix-x';
files.set(`${stage}/ntdll/3/ntdll.prx`, 'patched');
files.set('/data/homebrew/FAKE79009/win/wine/lib/wine/x86_64-unix/ntdll.prx', 'dev-build');
expect('ntdll: a shipped one of the matching size gets the fix', ntdllFor(stage, '/data/ghostvr/runtime/kit012') === `${stage}/ntdll/3`);
expect('ntdll: another build keeps its own', ntdllFor(stage, '/data/homebrew/FAKE79009') === null);
expect('ntdll: no Wine, nothing', ntdllFor(stage, '/data/ghostvr/runtime/venture-0201') === null);
// winebus with the special controllers: only over kit021's own (by its size), not pw020's or kit012's
files.set(`${stage}/winebus/5/winebus.prx`, 'special');
files.set('/data/ghostvr/runtime/kit021/win/wine/lib/wine/x86_64-unix/winebus.prx', 'kit21');
files.set('/data/ghostvr/runtime/kit012/win/wine/lib/wine/x86_64-unix/winebus.prx', 'kit012-bus');
expect('winebus: kit021\'s size gets the special controllers', unixFixFor(stage, '/data/ghostvr/runtime/kit021', 'winebus') === `${stage}/winebus/5`);
expect('winebus: another runtime\'s keeps its own', unixFixFor(stage, '/data/ghostvr/runtime/kit012', 'winebus') === null);
// Koikatsu 354 and the microphone (330): both modules go over the kit they were built from, only that one
files.set('/data/ghostvr/runtime/kit028/win/wine/lib/wine/x86_64-unix/wineserver.prx', 'x'.repeat(9));
files.set('/data/ghostvr/runtime/kit028/win/wine/lib/wine/x86_64-unix/wineps5.prx', 'x'.repeat(4));
files.set(`${stage}/wineserver/9/wineserver.prx`, 'parks mappings');
files.set(`${stage}/wineps5/4/wineps5.prx`, 'microphone');
expect('the fix lays wineserver and wineps5 too', UNIX_FIXES.includes('wineserver') && UNIX_FIXES.includes('wineps5'));
expect('wineserver: the kit it was built from gets it', unixFixFor(stage, '/data/ghostvr/runtime/kit028', 'wineserver') === `${stage}/wineserver/9`);
expect('wineps5: the kit it was built from gets it', unixFixFor(stage, '/data/ghostvr/runtime/kit028', 'wineps5') === `${stage}/wineps5/4`);
expect('wineserver: a runtime without that build keeps its own', unixFixFor(stage, '/data/ghostvr/runtime/kit012', 'wineserver') === null);
expect('winebus: a runtime without one, nothing', unixFixFor(stage, '/data/ghostvr/runtime/pw020', 'winebus') === null);
// Wine PE modules built for kit028 (ntdll 1900, winedmo on FFmpeg): only over kit028's own files, by their size
files.set('/data/ghostvr/runtime/kit028/win/wine/lib/wine/x86_64-windows/ntdll.dll', 'u'.repeat(7));
files.set('/data/ghostvr/runtime/kit028/win/wine/lib/wine/x86_64-windows/winedmo.dll', 'd'.repeat(3));
files.set('/data/ghostvr/runtime/pw020/win/wine/lib/wine/x86_64-windows/ntdll.dll', 'u'.repeat(6));
files.set(`${stage}/pe/x86_64-windows/ntdll.dll/7/ntdll.dll`, 'hosted driver threads get TLS');
files.set(`${stage}/pe/x86_64-windows/winedmo.dll/3/winedmo.dll`, 'ffmpeg');
expect('PE fixes: winedmo and ntdll (both kinds), not user32 (held)', !PE_FIXES.some(([, n]) => n === 'user32.dll') &&
  PE_FIXES.some(([, n]) => n === 'winedmo.dll') && PE_FIXES.filter(([, n]) => n === 'ntdll.dll').length === 2);
expect('ntdll: kit028 gets it', peFixFor(stage, '/data/ghostvr/runtime/kit028', 'x86_64-windows', 'ntdll.dll') ===
  `${stage}/pe/x86_64-windows/ntdll.dll/7`);
expect('PE fixes: the 64-bit video decoders (686)', PE_FIXES.filter(([, n]) => n === 'winegstreamer.dll').map(([a]) => a).join() === 'x86_64-windows');
expect('winedmo: kit028 gets it', peFixFor(stage, '/data/ghostvr/runtime/kit028', 'x86_64-windows', 'winedmo.dll') ===
  `${stage}/pe/x86_64-windows/winedmo.dll/3`);
files.set(`${stage}/pe/x86_64-windows/winedmo.dll/same.txt`, '8373248 3\n9 3\n');
files.set('/data/ghostvr/runtime/kit012/win/wine/lib/wine/x86_64-windows/winedmo.dll', 'e'.repeat(9));
expect('winedmo: our earlier build gets the kit\'s file too', peFixFor(stage, '/data/ghostvr/runtime/kit012', 'x86_64-windows', 'winedmo.dll') ===
  `${stage}/pe/x86_64-windows/winedmo.dll/3`);
files.delete('/data/ghostvr/runtime/kit012/win/wine/lib/wine/x86_64-windows/winedmo.dll');
// 1.4.2 to 1.4.6 laid our mfmp4srcsnk.dll (105472 bytes there) over the kit's: a newer one replaces it (Gal*Gun 2 692)
files.set('/data/ghostvr/runtime/kit028/win/wine/lib/wine/x86_64-windows/mfmp4srcsnk.dll', 'o'.repeat(8));
files.set(`${stage}/pe/x86_64-windows/mfmp4srcsnk.dll/5/mfmp4srcsnk.dll`, 'bottom row first');
expect('media sources: without a size list an earlier build of ours would stay', peFixFor(stage, '/data/ghostvr/runtime/kit028', 'x86_64-windows', 'mfmp4srcsnk.dll') === null);
files.set(`${stage}/pe/x86_64-windows/mfmp4srcsnk.dll/same.txt`, '8 5\n');
expect('media sources: with it (pc/winedmo/pe_tree.py) it is replaced', peFixFor(stage, '/data/ghostvr/runtime/kit028', 'x86_64-windows', 'mfmp4srcsnk.dll') ===
  `${stage}/pe/x86_64-windows/mfmp4srcsnk.dll/5`);
files.delete('/data/ghostvr/runtime/kit028/win/wine/lib/wine/x86_64-windows/mfmp4srcsnk.dll');
expect('the media sources go with it', ['mfmp4srcsnk', 'mfasfsrcsnk', 'mfsrcsnk'].every(name => PE_FIXES.some(([, n]) => n === `${name}.dll`)));
expect('ntdll: pw020 keeps its own', peFixFor(stage, '/data/ghostvr/runtime/pw020', 'x86_64-windows', 'ntdll.dll') === null);
expect('no file there, nothing', peFixFor(stage, '/data/ghostvr/runtime/kit012', 'i386-windows', 'ntdll.dll') === null);
// GizmoVR 537: every kit's own kernelbase.dll is patched in place, both kinds, whatever its size
{
  const gv = globalThis.__gv, kit = '/data/ghostvr/runtime/pw020', lib = `${kit}/win/wine/lib/wine`;
  const said = {};
  gv.onTool = (name, {path}) => { if (!(path.endsWith('/ntdll.dll') ? ['unixcall'] : ['ownmem', 'ownwrite']).includes(name)) throw new Error(name); if (said[path] instanceof Error) throw said[path]; return said[path] || {patched: true, code: 0, reason: 'patched'}; };
  gv.tools.length = 0; gv.notes.length = 0;
  const ntdll = files.get(`${lib}/x86_64-windows/ntdll.dll`); files.delete(`${lib}/x86_64-windows/ntdll.dll`);
  expect('own memory: a runtime without the files is left', (await patchDlls(kit)).length === 0 && !gv.tools.length);
  files.set(`${lib}/x86_64-windows/kernelbase.dll`, 'a'); files.set(`${lib}/i386-windows/kernelbase.dll`, 'b');
  expect('own memory: both kinds', (await patchDlls(kit)).join(' ') === 'x86_64-windows,kernelbase.dll i386-windows,kernelbase.dll x86_64-windows,kernelbase.dll i386-windows,kernelbase.dll' && !gv.notes.length &&
    gv.tools.map(t => t.name || t[0] || t).join(' ').includes('ownwrite'));
  said[`${lib}/x86_64-windows/kernelbase.dll`] = {patched: false, code: 1, reason: 'already patched'};
  said[`${lib}/i386-windows/kernelbase.dll`] = {patched: false, code: 4, reason: 'its functions start another way'};
  expect('own memory: done already says nothing, one it can\'t do is noted', (await patchDlls(kit)).length === 0 && gv.notes.length === 2 && gv.notes.every(text => text.includes('another way')));
  said[`${lib}/x86_64-windows/kernelbase.dll`] = new Error('read-only');
  expect('own memory: an error leaves the other one its turn', (await patchDlls(kit)).length === 0 && gv.notes.length === 6 && gv.notes.filter(text => text.includes('read-only')).length === 2);
  // RESIDENT EVIL 7 533: the 64-bit ntdll.dll doesn't lead code scans into the PS5's own modules
  gv.notes.length = 0; files.set(`${lib}/x86_64-windows/ntdll.dll`, 'n'); files.set(`${lib}/i386-windows/ntdll.dll`, 'n32'); said[`${lib}/x86_64-windows/kernelbase.dll`] = {patched: false, code: 1, reason: 'already patched'};
  said[`${lib}/i386-windows/kernelbase.dll`] = said[`${lib}/x86_64-windows/kernelbase.dll`];
  expect('code scans: the 64-bit ntdll.dll only', (await patchDlls(kit)).join(' ') === 'x86_64-windows,ntdll.dll' && !gv.notes.length);
  files.delete(`${lib}/i386-windows/ntdll.dll`); if (ntdll === undefined) files.delete(`${lib}/x86_64-windows/ntdll.dll`); else files.set(`${lib}/x86_64-windows/ntdll.dll`, ntdll);
  delete gv.onTool; gv.notes.length = 0; gv.tools.length = 0;
  for (const arch of ['x86_64', 'i386']) files.delete(`${lib}/${arch}-windows/kernelbase.dll`);
}
// The performance view for every game: /data/ghostvr/osd, which PS5XR and TGOVR look at (core/perf.h prf_everywhere)
expect('performance view: none without the file', perfView() === 0);
expect('frames a second: a file that starts with f', setPerfView(1) === 1 && files.get('/data/ghostvr/osd') === 'fps\n');
expect('everything: one that does not', setPerfView(2) === 2 && files.get('/data/ghostvr/osd') === 'everything\n');
files.set('/data/ghostvr/osd', 'resolution\n');
expect('the old resolution view switched on is everything', perfView() === 2);
expect('off: no file', setPerfView(0) === 0 && !files.has('/data/ghostvr/osd'));
expect('presses step off, frames a second, everything, off', [0, 1, 2].map(l => nextPerfView(l)).join() === '1,2,0');
// Rumble in games (report 405): the percent TGOVR and PS5XR read (core/rumble.h); 100 = no file, the game's own
expect('rumble: no file is the game\'s own strength', rumbleStrength() === 100);
expect('rumble: presses step 100, 75, 50, 25, off, 100', [100, 75, 50, 25, 0].map(nextRumble).join() === '75,50,25,0,100');
expect('rumble 50: the file holds 50', setRumbleStrength(50) === 50 && files.get('/data/ghostvr/rumble.txt') === '50\n');
expect('rumble off: 0, not the default', setRumbleStrength(0) === 0 && files.get('/data/ghostvr/rumble.txt') === '0\n');
expect('rumble back to 100: the file goes', setRumbleStrength(100) === 100 && !files.has('/data/ghostvr/rumble.txt'));
expect('rumble set by hand to 60: the next press is 100', nextRumble(60) === 100);
// Stream to headset: the capture helper goes into Payload Manager's folder when a tile streams
{
  const stage = '/stage';
  files.set(`${stage}/capture/gv-capture.elf`, 'ELF');
  dirs.set('/data/pldmgr/payloads', ['local']);
  globalThis.__gv.tools.length = 0;
  globalThis.__gv.streaming = [];
  expect('capture helper: nothing placed while no tile streams', await placeCaptureHelper('', () => stage) === false && !globalThis.__gv.tools.length);
  globalThis.__gv.streaming = [{title: 'FAKE79003', name: 'Google Earth VR'}];
  const placed = await placeCaptureHelper('', () => stage);
  const copy = globalThis.__gv.tools.find(([name]) => name === 'copy');
  files.set(`${CAPTURE_DIR}/gv-capture.elf`, 'ELF');   // what the copy made
  const meta = JSON.parse(files.get(`${CAPTURE_DIR}/meta.json`) || '{}');
  expect('capture helper: copied from the fix into Payload Manager\'s folder', placed && copy && copy[1].to === CAPTURE_DIR && copy[1].from === `${stage}/capture`);
  expect('capture helper: meta.json as Payload Manager writes it', meta.schema === 2 && meta.kind === 'local' && meta.filename === 'gv-capture.elf');
  globalThis.__gv.tools.length = 0;
  expect('capture helper: not again once this fix\'s copy is there', await placeCaptureHelper('', () => stage) === false && !globalThis.__gv.tools.length);
  files.set(`${CAPTURE_DIR}/.ghostvr-fix`, '0.9.16-1');
  expect('capture helper: an older one is replaced', await placeCaptureHelper('', () => stage) === true);
  dirs.delete('/data/pldmgr/payloads');
  files.delete(`${CAPTURE_DIR}/gv-capture.elf`);
  expect('capture helper: no Payload Manager, a note and nothing placed', await placeCaptureHelper('', () => stage) === false && globalThis.__gv.notes.some(n => n.includes('no Payload Manager')));
  globalThis.__gv.streaming = [];
}
// RE Engine tiles made before 1.0.3 with the program a level down (313/314) start it in its own folder; others stay
files.set('/data/ghostvr/games/FAKE79004/entry.ini', '[game]\nid = FAKE79004\ndir = /mnt/usb0/pcvr/RE2\nexe = RESIDENT EVIL 2 DX12/re2.exe\nlauncher = \nmethod = refw\nsteam_dir = RESIDENT EVIL 2 DX12\n');
files.set('/data/ghostvr/games/FAKE79001/entry.ini', '[game]\nid = FAKE79001\ndir = /data/pcvr/HLA\nexe = game/bin/win64/hlvr.exe\nmethod = openvr\nsteam_dir = game/bin/win64\n');
const moved = refreshProgramHome(['FAKE79004', 'FAKE79001']);
const re2Ini = files.get('/data/ghostvr/games/FAKE79004/entry.ini');
expect('RE Engine tile a level down: dir, exe, steam_dir rewritten', moved.join() === 'FAKE79004' && re2Ini.includes('dir = /mnt/usb0/pcvr/RE2/RESIDENT EVIL 2 DX12\n')
  && re2Ini.includes('exe = re2.exe\n') && re2Ini.includes('steam_dir = \n') && files.get('/data/ghostvr/games/FAKE79001/entry.ini').includes('dir = /data/pcvr/HLA\n'));
expect('and only once', refreshProgramHome(['FAKE79004']).length === 0);

// --- a tile made with a script extender's loader starts the game itself (Skyrim VR 430) -------
{
  const sky = '/data/ghostvr/games/FAKE79430', home = '/data/ghostvr/pc/steam-611670';
  const ini = `[game]\ndir = ${home}\nexe = sksevr_loader.exe\nargs = \n`;
  files.set(`${sky}/entry.ini`, ini);
  files.set(`${sky}/game.json`, JSON.stringify({key: 'steam:611670', exe: 'sksevr_loader.exe', picked_exe: 'sksevr_loader.exe', stub_check: 1, files: []}));
  expect('without the game beside it nothing changes', refreshExtended(['FAKE79430']).length === 0 && files.get(`${sky}/entry.ini`) === ini);
  files.set(`${home}/SkyrimVR.exe`, 'x');
  const changed = refreshExtended(['FAKE79430']), record = JSON.parse(files.get(`${sky}/game.json`));
  expect('the extender\'s loader becomes the game', changed.length === 1 && files.get(`${sky}/entry.ini`) === ini.replace('sksevr_loader.exe', 'SkyrimVR.exe'));
  expect('and its record, looked at for Steam\'s DRM again', record.exe === 'SkyrimVR.exe' && record.picked_exe === 'SkyrimVR.exe' && record.stub_check === 0);
  expect('and only once', refreshExtended(['FAKE79430']).length === 0);
}
// --- VRChat 705: Steam's entry launch.exe is a .NET program ("Wine Mono is not installed"), VRChat.exe never ran ----
{
  const tile = '/data/ghostvr/games/FAKE79002', home = '/data/ghostvr/pc/steam-438100';
  const ini = `[game]\nid = FAKE79002\ndir = ${home}\nexe = launch.exe\nmethod = openvr\nsteam_dir = VRChat_Data/Plugins/x86_64\n`;
  const record = {key: 'steam:438100', exe: 'launch.exe', method: 'openvr', dir: home, stub_check: 1, files: []};
  files.set(`${tile}/entry.ini`, ini);
  files.set(`${tile}/game.json`, JSON.stringify(record));
  for (const name of ['launch.exe', 'VRChat.exe', 'start_protected_game.exe', 'UnityCrashHandler64.exe', 'install.exe']) files.set(`${home}/${name}`, 'MZ');
  dirs.set(home, ['launch.exe', 'VRChat.exe', 'VRChat_Data', 'start_protected_game.exe', 'UnityCrashHandler64.exe', 'install.exe', 'EasyAntiCheat']);
  dirs.set(`${home}/VRChat_Data`, []);
  const asked = [];
  const dotnet = async (dir, exe) => { asked.push(exe); return exe === 'launch.exe'; };
  const changed = await refreshDotnet(['FAKE79002'], dotnet), now = JSON.parse(files.get(`${tile}/game.json`));
  expect('.NET: the launcher becomes the Unity player beside it', changed.length === 1 && files.get(`${tile}/entry.ini`) === ini.replace('exe = launch.exe', 'exe = VRChat.exe'));
  expect('.NET: its record too, looked at for Steam\'s DRM again, and marked', now.exe === 'VRChat.exe' && now.stub_check === 0 && now.dotnet_check === DOTNET_CHECK);
  expect('.NET: the player itself was checked not to be a .NET one', asked.join(' ') === 'launch.exe VRChat.exe');
  expect('.NET: a note says which and why', globalThis.__gv.notes.some(text => text.includes('program FAKE79002: launch.exe is a .NET program') && text.includes('VRChat.exe instead')));
  asked.length = 0;
  expect('.NET: and only once', (await refreshDotnet(['FAKE79002'], dotnet)).length === 0 && asked.length === 0);
  // the player's own pick of the launcher stays, a native program is left as it is, and one with two players beside it too
  files.set(`${tile}/entry.ini`, ini);
  files.set(`${tile}/game.json`, JSON.stringify({...record, picked_exe: 'launch.exe'}));
  expect('.NET: not over the player\'s own pick', (await refreshDotnet(['FAKE79002'], dotnet)).length === 0 && files.get(`${tile}/entry.ini`) === ini
    && JSON.parse(files.get(`${tile}/game.json`)).dotnet_check === DOTNET_CHECK);
  files.set(`${tile}/game.json`, JSON.stringify(record));
  expect('.NET: a gv-tool that can\'t say leaves it for the next start', (await refreshDotnet(['FAKE79002'], async () => null)).length === 0
    && files.get(`${tile}/entry.ini`) === ini && JSON.parse(files.get(`${tile}/game.json`)).dotnet_check === undefined);
  expect('.NET: a native program stays', (await refreshDotnet(['FAKE79002'], async () => false)).length === 0 && files.get(`${tile}/entry.ini`) === ini);
  files.set(`${tile}/game.json`, JSON.stringify(record));
  files.set(`${home}/Other.exe`, 'MZ');
  dirs.set(home, [...dirs.get(home), 'Other.exe', 'Other_Data']);
  dirs.set(`${home}/Other_Data`, []);
  expect('.NET: two Unity players beside it: none picked', (await refreshDotnet(['FAKE79002'], dotnet)).length === 0 && files.get(`${tile}/entry.ini`) === ini
    && globalThis.__gv.notes.some(text => text.includes('no single Unity player beside it (VRChat.exe, Other.exe)')));
}
// Report 364: RE7 VR Reloaded out of a tile whose REFramework is the stable release's TDB49 build, back with the nightly;
// other sections stay, a game with no add-on is left alone
{
  const addon = {dir: 'pcvr/RE7-Reloaded', mark: 'reframework/autorun/re7_vr_reload.lua', name: 'RE7 VR Reloaded', kit: 're7-reloaded'};
  globalThis.__gv.gamedata = {'steam:418370': {addon}};
  const ini = '[game]\nid = FAKE79000\ndir = /mnt/usb1/RE7\nexe = re7.exe\nmethod = refw\nruntime = pw020\n\n[env]\nA=1\n\n[settings]\n\n[addon]\ndir = pcvr/RE7-Reloaded\nmark = reframework/autorun/re7_vr_reload.lua\nname = RE7 VR Reloaded\nkit = re7-reloaded\n\n[helper]\nprogram = x\n';
  files.set('/data/ghostvr/games/FAKE79000/entry.ini', ini);
  files.set('/data/ghostvr/games/FAKE79000/game.json', JSON.stringify({key: 'steam:418370', method: 'refw', version: 'v1.5.9.1 RE7_TDB49.zip'}));
  files.set('/data/ghostvr/games/FAKE79001/game.json', JSON.stringify({key: 'steam:546560', method: 'openvr'}));
  // the game's folder is on a USB drive that isn't there: nothing changes yet
  expect('add-on: game folder missing, [addon] kept for later', refreshAddon(['FAKE79000']).length === 0
    && files.get('/data/ghostvr/games/FAKE79000/entry.ini') === ini);
  dirs.set('/mnt/usb1/RE7', []);
  const put = ['reframework/autorun/re7_vr_reload.lua', 'reframework/autorun/re7_vr_holster.lua', 'reframework/data/re7_vr/re7_vr_holster.json', 'reframework/plugins/x.dll'];
  for (const rel of put) files.set(`/mnt/usb1/RE7/${rel}`, 'mod');
  files.set('/mnt/usb1/RE7/reframework/autorun/ps5vr_settings.lua', 'ours');
  files.set('/mnt/usb1/RE7/pcvr-addon-files.txt', `${put.join('\n')}\n`);
  files.set('/data/ghostvr/runtime/pw020/pcvr/addons/re7-reloaded/rules', '# x\ntake reframework\nskip reframework/plugins/assets\nkeep reframework/data\n');
  const off = refreshAddon(['FAKE79000', 'FAKE79001']);
  const offIni = files.get('/data/ghostvr/games/FAKE79000/entry.ini');
  expect('RE7 on TDB49: [addon] out (364)', off.join() === 'FAKE79000 off' && !offIni.includes('[addon]') && !offIni.includes('re7-reloaded')
    && offIni.includes('[env]\nA=1\n') && offIni.includes('[settings]\n\n[helper]\nprogram = x\n'));
  expect('RE7 on TDB49: the add-on\'s files out, its settings and ours stay', !files.has('/mnt/usb1/RE7/reframework/autorun/re7_vr_reload.lua')
    && !files.has('/mnt/usb1/RE7/reframework/autorun/re7_vr_holster.lua') && !files.has('/mnt/usb1/RE7/reframework/plugins/x.dll')
    && files.has('/mnt/usb1/RE7/reframework/data/re7_vr/re7_vr_holster.json') && files.has('/mnt/usb1/RE7/reframework/autorun/ps5vr_settings.lua')
    && !files.has('/mnt/usb1/RE7/pcvr-addon-files.txt'));
  expect('add-on: once', refreshAddon(['FAKE79000']).length === 0);
  files.set('/data/ghostvr/games/FAKE79000/game.json', JSON.stringify({key: 'steam:418370', method: 'refw', version: 'nightly-01143'}));
  const on = refreshAddon(['FAKE79000']);
  const onIni = files.get('/data/ghostvr/games/FAKE79000/entry.ini');
  expect('RE7 back on the nightly: [addon] again', on.join() === 'FAKE79000 on' && onIni.endsWith('\n[addon]\ndir = pcvr/RE7-Reloaded\nmark = reframework/autorun/re7_vr_reload.lua\nname = RE7 VR Reloaded\nkit = re7-reloaded\n'));
  expect('a game with no add-on is left alone', !files.get('/data/ghostvr/games/FAKE79001/entry.ini').includes('[addon]'));
  delete globalThis.__gv.gamedata;
}
// 1.0.10: the fix lays the kit's UEVR loader over the version.dll install.js put beside a UEVR game's program
files.set('/mnt/usb1/Returnal/Returnal/Binaries/Win64/version.dll', 'old loader');
files.set('/mnt/usb1/Stray/version.dll', 'old loader');
expect('UEVR loader: where install put it, a level down or at the top', uevrLoaderDirs({dir: '/mnt/usb1/Returnal', uevr: ['Returnal/Binaries/Win64']}).join() === '/mnt/usb1/Returnal/Returnal/Binaries/Win64'
  && uevrLoaderDirs({dir: '/mnt/usb1/Stray', uevr: ['']}).join() === '/mnt/usb1/Stray');
expect('UEVR loader: no version.dll there, nothing laid', uevrLoaderDirs({dir: '/mnt/usb1/Gone', uevr: ['']}).length === 0 && uevrLoaderDirs({dir: '/x', uevr: []}).length === 0);
// Ghostrunner 687: the loader in the tile prefix's system32 too, for a UEVR tile only; out again when it isn't one
{
  globalThis.__gv.onTool = (name, args) => {
    if (name !== 'copy') return;
    for (const n of args.names ? args.names.split(' ') : []) if (files.has(`${args.from}/${n}`)) files.set(`${args.to}/${n}`, files.get(`${args.from}/${n}`));
  };
  const sys = '/data/prospero-win/prefixes/fake79002/drive_c/windows/system32';
  files.set('/mnt/usb0/Ghostrunner/Ghostrunner/Binaries/Win64/version.dll', 'uevr loader');
  files.set('/data/ghostvr/games/FAKE79002/entry.ini', 'method = uevr\nprofile = fake79002\n');
  const dirs = uevrLoaderDirs({dir: '/mnt/usb0/Ghostrunner', uevr: ['Ghostrunner/Binaries/Win64']});
  const laid = await placeUevrLoaderInPrefix('FAKE79002', dirs);
  expect('687: a UEVR tile has the loader in its prefix\'s system32 too, marked ours', laid && files.get(`${sys}/version.dll`) === 'uevr loader' && files.has(`${sys}/version.dll.ghostvr`));
  files.set('/data/ghostvr/games/FAKE79002/entry.ini', 'method = openxr\nprofile = fake79002\n');
  const gone = await placeUevrLoaderInPrefix('FAKE79002', []);
  expect('687: and out again when the tile is no UEVR one', !gone && !files.has(`${sys}/version.dll`) && !files.has(`${sys}/version.dll.ghostvr`));
  files.set(`${sys}/version.dll`, 'wine');
  expect('687: a version.dll that isn\'t ours stays', !await placeUevrLoaderInPrefix('FAKE79002', []) && files.get(`${sys}/version.dll`) === 'wine');
  files.delete(`${sys}/version.dll`);
  delete globalThis.__gv.onTool;
}
// Half-Life: Alyx 412: ShadowMount+ not running, the install failed on "Could not connect to server"
{
  const before = globalThis.__gv.Http.request;
  globalThis.__gv.Http.request = async () => { throw new Error('Http.request: Could not connect to server'); };
  let said = '';
  try { await registration('FAKE79002'); } catch (error) { said = error.message; }
  expect('ShadowMount+ not running: the player is told to load it', said === SHADOWMOUNT_DOWN && said.includes('Payload Manager'));
  globalThis.__gv.Http.request = before;
}
// U9: Valve's own openvr_api.dll anywhere in an OpenVR game reaches OpenComposite through the prefix's
// openvrpaths.vrpath (tests/oc/run.sh proves the path on Wine); a UEVR game's prefix gets no runtime
{
  globalThis.__gv.onTool = (name, args) => {
    if (name !== 'copy') return;
    for (const [path, text] of [...files]) if (path.startsWith(`${args.from}/`)) files.set(`${args.to}/${path.slice(args.from.length + 1)}`, text);
  };
  const oc = '/data/ghostvr/cache/opencomposite-1.0.17-1';
  files.set(`${oc}/openvr_api.dll`, 'opencomposite');
  files.set('/data/ghostvr/games/FAKE79010/entry.ini', 'method = openvr\nprofile = fake79010\n');
  files.set('/mnt/usb1/Borderlands2VR/Binaries/Win64/opencomposite.ini', 'haptics = on\n');
  files.set('/data/ghostvr/games/FAKE79011/entry.ini', 'method = uevr\nprofile = fake79011\n');
  const placed = await placeOpenVrRuntime({title: 'FAKE79010', dir: '/mnt/usb1/Borderlands2VR', dlls: ['Binaries/Win64/openvr_api.dll']}, oc);
  const pre = '/data/prospero-win/prefixes/fake79010/drive_c';
  const paths = JSON.parse(files.get(`${pre}/users/prospero/AppData/Local/openvr/openvrpaths.vrpath`) || 'null');
  expect('U9: an OpenVR tile gets OpenComposite as its prefix\'s OpenVR runtime', placed
    && files.get(`${pre}/ghostvr/openvr/bin/vrclient_x64.dll`) === 'opencomposite' && !files.has(`${pre}/ghostvr/openvr/bin/openvr_api.dll`)
    && files.get(`${pre}/ghostvr/openvr/bin/opencomposite.ini`) === 'haptics = on\n'
    && paths?.runtime?.join() === 'C:\\ghostvr\\openvr' && paths.jsonid === 'vrpathreg' && paths.version === 1);
  expect('U9: again over an older copy', await placeOpenVrRuntime({title: 'FAKE79010', dir: '/mnt/usb1/Borderlands2VR', dlls: ['Binaries/Win64/openvr_api.dll']}, oc)
    && files.get(`${pre}/ghostvr/openvr/bin/vrclient_x64.dll`) === 'opencomposite');
  // 536: an installed Unreal 4.10 game (OpenVR 0.9.11) gets the key at the refresh, once
  const ini0911 = '/mnt/usb1/Tatooine/Engine/Binaries/ThirdParty/OpenVR/OpenVRv0.9.11/Win64/opencomposite.ini';
  files.set(ini0911, 'haptics = on');
  expect('536: the 0.9.11 folder is told by its path', OPENVR_0911.test('Engine/Binaries/ThirdParty/OpenVR/OpenVRv0.9.11/Win64')
    && !OPENVR_0911.test('Engine/Binaries/ThirdParty/OpenVR/OpenVRv1.0.10/Win64'));
  expect('536: openvr0911 = on added to an installed game\'s ini, once', markOpenVr0911(ini0911) && !markOpenVr0911(ini0911)
    && files.get(ini0911) === 'haptics = on\nopenvr0911 = on\n');
  const uevr = await placeOpenVrRuntime({title: 'FAKE79011', dir: '/mnt/usb1/Kayak', dlls: ['openvr_api.dll']}, oc);
  expect('U9: a UEVR tile gets no OpenVR runtime (its engine\'s SteamVR plugin would start a second session)', !uevr
    && ![...files.keys()].some(path => path.startsWith('/data/prospero-win/prefixes/fake79011/')));
  expect('U9: the vrpath is SteamVR\'s JSON', OPENVR_PATHS_JSON.endsWith('\n') && JSON.parse(OPENVR_PATHS_JSON).log[0] === 'C:\\ghostvr\\openvr\\logs');
  // 515/394: a 32-bit game's prefix also gets the 32-bit build as bin/vrclient.dll
  const oc32 = '/data/ghostvr/cache/opencomposite32-1.0.21-1';
  files.set(`${oc32}/openvr_api.dll`, 'opencomposite32');
  await placeOpenVrRuntime({title: 'FAKE79010', dir: '/mnt/usb1/Borderlands2VR', dlls: ['Binaries/Win64/openvr_api.dll']}, oc, oc32);
  expect('515: vrclient.dll is the 32-bit build, vrclient_x64.dll stays 64-bit', files.get(`${pre}/ghostvr/openvr/bin/vrclient.dll`) === 'opencomposite32'
    && files.get(`${pre}/ghostvr/openvr/bin/vrclient_x64.dll`) === 'opencomposite' && !files.has(`${pre}/ghostvr/openvr/bin/openvr_api.dll`));
  delete globalThis.__gv.onTool;
}
// 515/394: an OpenVR game an older app installed keeping its own 32-bit openvr_api.dll (no 32-bit OpenComposite
// then): the refresh finds it, keeps it as the original and records it, once
{
  globalThis.__gv.onTool = (name, args) => (name === 'api' ? {machine: files.get(args.path) === '32' ? 0x14c : 0x8664} : undefined);
  const home = '/mnt/usb1/HomeSweetHome';
  const sdk32 = 'Engine/Binaries/ThirdParty/OpenVR/OpenVRv1_0_x/Win32';
  const sdk64 = 'Engine/Binaries/ThirdParty/OpenVR/OpenVRv1_0_x/Win64';
  files.set(`${home}/${sdk32}/openvr_api.dll`, '32');
  files.set(`${home}/${sdk64}/openvr_api.dll`, '64');
  files.set('/data/ghostvr/games/FAKE79020/game.json', JSON.stringify({key: 'steam:9515', dir: home, method: 'openvr', files: [{path: 'x.txt', original: false}]}));
  globalThis.__gv.scan = dir => (dir === home ? {openvr: [sdk32, sdk64]} : {openvr: []});
  const found = await openVr32Left('FAKE79020');
  const record = JSON.parse(files.get('/data/ghostvr/games/FAKE79020/game.json'));
  expect('515: the 32-bit DLL found, the 64-bit one left', found.join() === `${sdk32}/openvr_api.dll`);
  expect('515: the game\'s DLL kept as the original', files.get(`${home}/${sdk32}/openvr_api.dll.ghostvr-orig`) === '32' && !files.has(`${home}/${sdk32}/openvr_api.dll`)
    && files.get(`${home}/${sdk64}/openvr_api.dll`) === '64');
  expect('515: recorded with its opencomposite.ini', record.files.some(file => file.path === `${sdk32}/openvr_api.dll` && file.original)
    && record.files.some(file => file.path === `${sdk32}/opencomposite.ini`) && files.get(`${home}/${sdk32}/opencomposite.ini`) === 'haptics = on\n'
    && record.files[0].path === 'x.txt');
  files.set(`${home}/${sdk32}/openvr_api.dll`, 'opencomposite32');
  expect('515: once', (await openVr32Left('FAKE79020')).length === 0);
  expect('515: the kept original tells the build', await is32Bit(`${home}/${sdk32}/openvr_api.dll.ghostvr-orig`) && !await is32Bit(`${home}/${sdk64}/openvr_api.dll`));
  files.set('/data/ghostvr/games/FAKE79021/game.json', JSON.stringify({key: 'steam:9516', dir: home, method: 'uevr', files: []}));
  expect('515: not for a UEVR game', (await openVr32Left('FAKE79021')).length === 0);
  delete globalThis.__gv.onTool;
  delete globalThis.__gv.scan;
}
// 487: a UEVR game's own graphics settings instead of its highest (the game page's switch); a reinstall keeps it
{
  const record = {dir: '/mnt/usb1/ACR', files: [{path: 'acr/Binaries/Win64/uevr'}, {path: 'acr/Binaries/Win64/version.dll'}]};
  files.set('/data/ghostvr/games/FAKE79020/game.json', JSON.stringify(record));
  dirs.set('/mnt/usb1/ACR/acr/Binaries/Win64/uevr', []);
  const script = '/mnt/usb1/ACR/acr/Binaries/Win64/uevr-profile/user_script.txt';
  files.set(script, 'TOP\nr.theirs 1');
  expect('487: highest is the default', !ownGraphics('FAKE79020'));
  setOwnGraphics('FAKE79020', true);
  expect('487: the game\'s own: the mark, and the script without our block', ownGraphics('FAKE79020') && files.get(script) === 'r.theirs 1');
  files.set(script, 'TOP\nr.theirs 1');   // what install.js's putUevrTopSettings writes on a reinstall
  expect('487: a reinstall keeps the choice', writeUevrScripts('FAKE79020', record) === 1 && files.get(script) === 'r.theirs 1');
  setOwnGraphics('FAKE79020', false);
  expect('487: back to highest', !ownGraphics('FAKE79020') && files.get(script) === 'TOP\nr.theirs 1');
  // after the first start UEVR reads the prefix's copy, which the shell never replaces: the switch writes it too
  files.set('/data/ghostvr/games/FAKE79020/entry.ini', 'method = uevr\nprofile = fake79020\nexe = acr/Binaries/Win64/acr-Win64-Shipping.exe\n');
  const persistent = '/data/prospero-win/prefixes/fake79020/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/acr-Win64-Shipping';
  dirs.set(persistent, []);
  files.set(`${persistent}/user_script.txt`, 'TOP\nr.theirs 1');
  setOwnGraphics('FAKE79020', true);
  expect('487: the copy UEVR reads follows the switch', files.get(`${persistent}/user_script.txt`) === 'r.theirs 1' && files.get(script) === 'r.theirs 1');
  setOwnGraphics('FAKE79020', false);
  // 489: Sense controllers have no thumbrest; the head-gesture d-pad, once, in both config.txt files
  files.set(`${persistent}/config.txt`, 'VR_DPadShiftingMethod=0\nVR_SnapTurn=true\n');
  expect('489: the head-gesture d-pad written once', uevrDpadOnce('FAKE79020') === true
    && files.get(`${persistent}/config.txt`) === 'VR_DPadShiftingMethod=4\nVR_SnapTurn=true\n'
    && files.get('/mnt/usb1/ACR/acr/Binaries/Win64/uevr-profile/config.txt') === `${UEVR_DPAD}\n`);
  files.set(`${persistent}/config.txt`, 'VR_DPadShiftingMethod=1\n');   // the player's own pick later, in UEVR's menu
  expect('489: a later pick in UEVR stays', uevrDpadOnce('FAKE79020') === false && files.get(`${persistent}/config.txt`) === 'VR_DPadShiftingMethod=1\n');
  expect('489: a config.txt with no d-pad line gets one', withHeadDpad('VR_A=1') === 'VR_A=1\nVR_DPadShiftingMethod=4\n' && withHeadDpad('') === 'VR_DPadShiftingMethod=4\n');
  expect('489: a game with no UEVR gets none', uevrDpadOnce('FAKE79010') === false);
  // w20 (Ace Combat 7, Stray): the world shook with the head until r.OneFrameThreadLag 0 in UEVR's CVars tab, which UEVR keeps in
  // cvars_data.txt; once, in the game's profile and in the copy UEVR reads, beside a frozen CVar of the player's own
  files.set(`${persistent}/cvars_data.txt`, 'Engine_r.VolumetricCloud=0');
  expect('w20: r.OneFrameThreadLag 0 written once', uevrFrameLagOnce('FAKE79020') === true
    && files.get(`${persistent}/cvars_data.txt`) === 'Engine_r.VolumetricCloud=0\nEngine_r.OneFrameThreadLag=0\n'
    && files.get('/mnt/usb1/ACR/acr/Binaries/Win64/uevr-profile/cvars_data.txt') === `${UEVR_NO_FRAME_LAG}\n`
    && files.has('/data/ghostvr/games/FAKE79020/.ghostvr-uevr-framelag'));
  files.set(`${persistent}/cvars_data.txt`, 'Engine_r.OneFrameThreadLag=1\n');   // the player's own pick later, in UEVR's CVars tab
  expect('w20: a later pick in UEVR stays', uevrFrameLagOnce('FAKE79020') === false && files.get(`${persistent}/cvars_data.txt`) === 'Engine_r.OneFrameThreadLag=1\n');
  expect('w20: a profile\'s own value stays, a file with none gets ours', withoutFrameLag('Engine_r.OneFrameThreadLag=1\n') === 'Engine_r.OneFrameThreadLag=1\n'
    && withoutFrameLag('Engine_r.OneFrameThreadLag = 1') === 'Engine_r.OneFrameThreadLag = 1' && withoutFrameLag('') === 'Engine_r.OneFrameThreadLag=0\n'
    && withoutFrameLag('Renderer_r.OneFrameThreadLag=1') === 'Renderer_r.OneFrameThreadLag=1\nEngine_r.OneFrameThreadLag=0\n');
  expect('w20: a game with no UEVR gets none', uevrFrameLagOnce('FAKE79010') === false);
}
// Ace Combat 7 (12-16): a reinstall's scripts reach the copy UEVR reads, another mod's profile moves the old one aside
{
  const record = {key: 'steam:502500', dir: '/mnt/usb1/AC7', files: [{path: 'uevr'}, {path: 'uevr-profile'}],
    uevr: {rev: 'first-person-1', files: ['scripts/GhostVR_AC7.lua', 'scripts/GunSight.lua', 'plugins/AC7_OpaqueMenus.dll', 'ac7-uevr-fixes-LICENSE.txt']}};
  const persistent = '/data/prospero-win/prefixes/fake79030/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/Ace7Game';
  dirs.set('/mnt/usb1/AC7/uevr', []);
  files.set('/data/ghostvr/games/FAKE79030/entry.ini', 'method = uevr\nprofile = fake79030\nexe = Ace7Game.exe\n');
  files.set('/mnt/usb1/AC7/uevr-profile/.ghostvr-profile', 'base\n');
  const copies = () => globalThis.__gv.tools.filter(([name]) => name === 'copy').map(([, args]) => `${args.from} > ${args.to}`);
  globalThis.__gv.tools.length = 0;
  expect('AC7: not started yet: the shell copies it all', await syncUevrProfile('FAKE79030', record) === null && !copies().length);
  dirs.set(persistent, []);
  expect('AC7: a 1.0.24 copy has no mark and is the same profile: scripts and plugins replaced, the settings left',
    await syncUevrProfile('FAKE79030', record) === 'updated' && copies().join() ===
    `/mnt/usb1/AC7/uevr-profile/scripts > ${persistent}/scripts,/mnt/usb1/AC7/uevr-profile/plugins > ${persistent}/plugins`);
  files.set('/mnt/usb1/AC7/uevr-profile/.ghostvr-profile', 'UEVR Compatibility Mod\n');
  files.set('/data/ghostvr/games/FAKE79030/.ghostvr-uevr-dpad', 'x');
  files.set('/data/ghostvr/games/FAKE79030/.ghostvr-uevr-framelag', 'x');
  const {rename} = globalThis.__gv.FileSystem;
  const moved = [];
  globalThis.__gv.FileSystem.rename = (from, to) => { moved.push([from, to]); dirs.delete(from); dirs.set(to, []); };
  expect('AC7: the cockpit mod\'s profile: the old one moved aside whole, the shell lays the new one',
    await syncUevrProfile('FAKE79030', record) === 'new' && moved.join() === `${persistent},${persistent}.before` && !files.has('/data/ghostvr/games/FAKE79030/.ghostvr-uevr-dpad')
    && !files.has('/data/ghostvr/games/FAKE79030/.ghostvr-uevr-framelag'));
  globalThis.__gv.FileSystem.rename = rename;
  expect('AC7: a game without such a setup is left alone', await syncUevrProfile('FAKE79030', {...record, uevr: undefined}) === null);
  // an app update lays our script in an older install by itself
  globalThis.__gv.tools.length = 0;
  dirs.set(persistent, []);
  dirs.set('/cache/uevr-scripts/502500', []);
  expect('AC7: our script over an installed copy, in both places', await layUevrScripts('FAKE79030', {...record, uevr: undefined}, '/cache/uevr-scripts') === true
    && copies().join() === `/cache/uevr-scripts/502500 > /mnt/usb1/AC7/uevr-profile/scripts,/cache/uevr-scripts/502500 > ${persistent}/scripts`);
  expect('AC7: no script for another game', await layUevrScripts('FAKE79030', {...record, key: 'steam:1'}, '/cache/uevr-scripts') === false);
}
// A maker's own UEVR profile (1.1): its next version, another maker's, and a download that failed
{
  const laid = '/mnt/usb1/SNOW/uevr-profile';
  const persistent = '/data/prospero-win/prefixes/fake79031/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/Snow';
  const put = (dir, all) => { for (const [name, text] of Object.entries(all)) files.set(`${dir}/${name}`, text); };
  const record = {key: 'steam:77', dir: '/mnt/usb1/SNOW', files: [{path: 'uevr'}, {path: 'uevr-profile'}],
    uevr: {rev: 'two', missing: [], files: ['config.txt', 'cameras.txt', 'scripts/new.lua', 'data/kept.json']}};
  const last = {files: ['config.txt', 'cameras.txt', 'scripts/old.lua', 'data/kept.json'], config: 'OLD', cameras: 'cam 1'};
  dirs.set('/mnt/usb1/SNOW/uevr', []);
  dirs.set(persistent, []);
  files.set('/data/ghostvr/games/FAKE79031/entry.ini', 'method = uevr\nprofile = fake79031\nexe = Snow.exe\n');
  put(laid, {'.ghostvr-profile': 'maker/snow\n', 'config.txt': 'NEXT', 'cameras.txt': 'cam 2', 'scripts/new.lua': 'n', 'data/kept.json': '{}'});
  put(persistent, {'.ghostvr-profile': 'maker/snow\n', 'config.txt': 'MINE', 'cameras.txt': 'cam 1', 'scripts/old.lua': 'o', 'scripts/mine.lua': 'm', 'data/kept.json': '{"mine":1}'});
  globalThis.__gv.prefs.fixesUsed = {'steam:77': {id: 'fix-x', where: 'FAKE79031', set: {uevr: {VR_AimMethod: '2'}}}};
  globalThis.__gv.tools.length = 0;
  expect('a maker\'s next version goes where UEVR reads it', await syncUevrProfile('FAKE79031', record, last) === 'updated'
    && globalThis.__gv.tools.map(([name, args]) => `${name} ${args.to}`).join() === `copy ${persistent}/scripts`);
  expect('a script it no longer has goes, the player\'s own stays', !files.has(`${persistent}/scripts/old.lua`) && files.has(`${persistent}/scripts/mine.lua`));
  expect('its settings are brought up, without the d-pad and a fix in use', files.get(`${persistent}/config.txt`) === 'MINE|OLD|NEXT|VR_DPadShiftingMethod,VR_AimMethod');
  expect('cameras nobody moved follow too, what scripts saved stays', files.get(`${persistent}/cameras.txt`) === 'cam 2' && files.get(`${persistent}/data/kept.json`) === '{"mine":1}');
  files.set(`${persistent}/cameras.txt`, 'moved by hand');
  files.set(`${persistent}/scripts/old.lua`, 'o');
  await syncUevrProfile('FAKE79031', {...record, uevr: {...record.uevr, missing: ['maker/snow']}}, last);
  expect('the player\'s cameras stay, and a failed download takes no script away', files.get(`${persistent}/cameras.txt`) === 'moved by hand' && files.has(`${persistent}/scripts/old.lua`));
  files.delete(`${laid}/.ghostvr-profile`);   // the app's own profile again: no version, no mark
  const {rename} = globalThis.__gv.FileSystem;
  const moved = [];
  globalThis.__gv.FileSystem.rename = (from, to) => { moved.push(`${from} ${to}`); };
  expect('back to the app\'s own profile moves the maker\'s aside', await syncUevrProfile('FAKE79031', {...record, uevr: undefined}) === 'new' && moved[0] === `${persistent} ${persistent}.before`);
  globalThis.__gv.FileSystem.rename = rename;
  delete globalThis.__gv.prefs.fixesUsed;
}
// U12: unpacked kits of earlier fix levels leave the cache; showcase thumbnails and the current level stay
expect('U12: stale unpacked kits go, clips and this level stay',
  staleStages(['clips', 'runtime-fix-1.0.15-1', 'runtime-fix-1.0.16-1', 'opencomposite-1.0.9-2', 'sfpc-0.9.17-3-1.0.14-1', 'sfpc-0.9.17-3-1.0.16-1', 'notes'], '1.0.16-1').join() ===
  'runtime-fix-1.0.15-1,opencomposite-1.0.9-2,sfpc-0.9.17-3-1.0.14-1');
// 605/661: the fix of the app's start and the one before a new tile ran over the same folders at once, and one took the
// other's openvr_api.dll away. 666: Play right after an update closed the app before the fix was through, so the game ran
// on the old runtime. The console here copies a file at a time and takes a moment for each, as a real one does.
{
  files.clear(); dirs.clear();
  const {FileSystem} = globalThis.__gv, old = {...FileSystem};
  const pause = ms => new Promise(done => setTimeout(done, ms));
  const parent = path => path.slice(0, path.lastIndexOf('/'));
  const put = (path, text) => {
    for (let at = path; at.includes('/') && at !== ''; at = parent(at)) {
      const up = parent(at);
      if (!up) break;
      if (!dirs.has(up)) dirs.set(up, []);
      const name = at.slice(up.length + 1);
      if (!dirs.get(up).includes(name)) dirs.get(up).push(name);
    }
    files.set(path, text);
  };
  const gone = path => { files.delete(path); const list = dirs.get(parent(path)); if (list) dirs.set(parent(path), list.filter(name => name !== path.slice(parent(path).length + 1))); };
  FileSystem.writeFile = put;
  FileSystem.remove = gone;
  FileSystem.removeTree = path => { for (const file of [...files.keys()]) if (file.startsWith(`${path}/`)) gone(file); };
  FileSystem.rename = (from, to) => { if (!files.has(from)) throw new Error(`fs.rename ${from} -> ${to}: No such file or directory`); const text = files.get(from); gone(from); put(to, text); };
  const kits = {'/app0/data/kit/runtime-fix.zip': {'win/wineopenxr.prx': 'new runtime'}, '/app0/data/kit/opencomposite.zip': {'openvr_api.dll': 'new opencomposite'}};
  for (const zip of Object.keys(kits)) put(zip, 'zip');
  globalThis.__gv.Archives.extract = ({sources, destination}) => ({done: (async () => { await pause(2); for (const [name, text] of Object.entries(kits[sources[0]] || {})) put(`${destination}/${name}`, text); })()});
  let broken = '';   // a folder nothing can be copied to
  globalThis.__gv.onTool = async (name, args) => {
    if (name !== 'copy') return undefined;
    const list = [...files].filter(([path]) => path.startsWith(`${args.from}/`));
    await pause(3);
    if (broken && args.to.startsWith(broken)) throw new Error(`copy: ${args.from} to ${args.to}: No such file or directory`);
    for (const [path, text] of list) { put(`${args.to}/${path.slice(args.from.length + 1)}`, text); await pause(1); }
    return {};
  };
  const RUNTIME = '/data/ghostvr/runtime/kit020', home = title => `/data/ghostvr/games/${title}`;
  const tiles = ['FAKE79101', 'FAKE79102', 'FAKE79103'];
  const reset = () => {
    files.clear(); dirs.clear();
    for (const zip of Object.keys(kits)) put(zip, 'zip');
    put(`${RUNTIME}/win/wineopenxr.prx`, 'old runtime');
    for (const title of tiles) {
      put(`${home(title)}/entry.ini`, `method = openvr\nprofile = ${title.toLowerCase()}\nruntime = kit020\n`);
      put(`${home(title)}/game.json`, JSON.stringify({key: `steam:${title}`, dir: `/mnt/usb1/${title}`, method: 'openvr', tile: title, files: [{path: 'openvr_api.dll', original: true}]}));
      put(`/mnt/usb1/${title}/openvr_api.dll`, 'old opencomposite');
      put(`/data/homebrew/${title}/eboot.bin`, 'shell');
    }
    globalThis.__gv.notes.length = 0;
  };
  const vr = title => files.get(`/data/prospero-win/prefixes/${title.toLowerCase()}/drive_c/ghostvr/openvr/bin/vrclient_x64.dll`);
  const said = text => globalThis.__gv.notes.filter(line => line.includes(text));

  // The Quest runtime's shim (671: the slow copy of a game's data) reaches a Venture that is already on the console
  reset();
  expect('Venture: no Quest runtime, nothing laid', await freshenVenture() === false);
  kits['/app0/data/kit/quest-fix.zip'] = {'ghostvr_jitmap.dll': 'new shim'};
  put('/app0/data/kit/quest-fix.zip', 'zip');
  const venture = '/data/ghostvr/runtime/venture-0251';
  put(`${venture}/venture-runtime.exe`, 'MZ'); put(`${venture}/ghostvr_jitmap.dll`, 'gv6');
  put('/data/ghostvr/games/FAKE79104/entry.ini', `[game]\nmethod = quest\ndir = ${venture}\n`);
  await applyRuntimeFix();
  expect('Venture: the one on the console gets this app\'s shim', files.get(`${venture}/ghostvr_jitmap.dll`) === 'new shim' && files.get(`${venture}/venture-runtime.exe`) === 'MZ' && said('venture: fix').length === 1);
  expect('Venture: once', await freshenVenture() === false);
  delete kits['/app0/data/kit/quest-fix.zip'];

  reset();
  let waits = 0;
  const start = applyRuntimeFix();
  expect('666: the fix has not reached the runtime yet when Play is pressed', files.get(`${RUNTIME}/win/wineopenxr.prx`) === 'old runtime');
  const waited = await fixBeforeStart(() => { waits += 1; });
  expect('666: a game started right after an update has the new runtime', waited && files.get(`${RUNTIME}/win/wineopenxr.prx`) === 'new runtime'
    && tiles.every(title => files.get(`/mnt/usb1/${title}/openvr_api.dll`) === 'new opencomposite' && vr(title) === 'new opencomposite'));
  await start;
  expect('666: later starts don\'t wait', !(await fixBeforeStart(() => { waits += 1; })) && waits === 0);

  reset();
  const both = await Promise.allSettled([applyRuntimeFix(), applyRuntimeFix()]);
  await applyRuntimeFix();
  expect('605/661: the start\'s fix and a new tile\'s at once', both.every(one => one.status === 'fulfilled') && said('No such file').length === 0
    && said('fix 1.').length === 1 && tiles.every(title => vr(title) === 'new opencomposite'));
  // a tile made while the start's run is under way: its own run comes after
  reset();
  const first = applyRuntimeFix();
  await pause(6);
  put(`${home('FAKE79104')}/entry.ini`, 'method = openvr\nprofile = fake79104\nruntime = kit020\n');
  put(`${home('FAKE79104')}/game.json`, JSON.stringify({key: 'steam:4', dir: '/mnt/usb1/FAKE79104', method: 'openvr', tile: 'FAKE79104', files: [{path: 'openvr_api.dll', original: true}]}));
  put('/mnt/usb1/FAKE79104/openvr_api.dll', 'old opencomposite');
  const second = applyRuntimeFix();
  expect('a tile made meanwhile gets a run of its own', second !== first);
  await second;
  expect('a tile made meanwhile has everything', vr('FAKE79104') === 'new opencomposite' && said('No such file').length === 0);
  // one game's drive is gone: the others still get theirs, and it is tried again
  reset();
  broken = '/mnt/usb1/FAKE79101';
  await applyRuntimeFix();
  expect('one game that fails leaves the others theirs', vr('FAKE79102') === 'new opencomposite' && vr('FAKE79103') === 'new opencomposite'
    && said('not done: FAKE79101: copy').length === 1);
  broken = '';
  await applyRuntimeFix();
  expect('and it gets its own at the next run', vr('FAKE79101') === 'new opencomposite');
  // a step that never comes back: the game starts without it
  reset();
  const kept = globalThis.__gv.onTool;
  globalThis.__gv.onTool = () => new Promise(() => {});
  applyRuntimeFix();
  await pause(2);
  const began = Date.now();
  await fixBeforeStart(() => { waits += 1; }, 600);
  expect('a fix that hangs doesn\'t keep the player out, and they\'re told', Date.now() - began < 2000 && waits === 1 && said('still going after').length === 1);
  globalThis.__gv.onTool = kept;
  Object.assign(FileSystem, old);
  delete globalThis.__gv.onTool;
}
// w10 (12-21): TMNT's save gone after Remove and a new install to move it off a USB drive, Stray's kept. The prefix
// outlived the Remove (freeTitle keeps its number taken), but the new tile got another number and an empty prefix.
{
  const {FileSystem} = globalThis.__gv;
  const P = '/data/prospero-win/prefixes';
  const G = '/data/ghostvr/games';
  const user = 'drive_c/users/prospero';
  const steamSaves = 'drive_c/Program Files (x86)/Steam/userdata/0';
  const old = {rename: FileSystem.rename};
  const add = path => {
    for (let at = path; at.lastIndexOf('/') > 0; at = at.slice(0, at.lastIndexOf('/'))) {
      const parent = at.slice(0, at.lastIndexOf('/')), name = at.slice(at.lastIndexOf('/') + 1);
      if (!dirs.has(parent)) dirs.set(parent, []);
      if (!dirs.get(parent).includes(name)) dirs.get(parent).push(name);
    }
  };
  const put = (path, text = 'x') => { files.set(path, text); add(path); };
  const dir = path => { if (!dirs.has(path)) dirs.set(path, []); add(path); };
  const drop = path => {
    for (const map of [files, dirs]) for (const key of [...map.keys()]) if (key === path || key.startsWith(`${path}/`)) map.delete(key);
    const parent = path.slice(0, path.lastIndexOf('/'));
    if (dirs.has(parent)) dirs.set(parent, dirs.get(parent).filter(name => name !== path.slice(path.lastIndexOf('/') + 1)));
  };
  // a folder's rename takes everything in it, as rename(2) does on one drive
  FileSystem.rename = (from, to) => {
    if (!dirs.has(from)) return old.rename(from, to);
    if (FileSystem.exists(to)) throw new Error(`rename ${to}: File exists`);
    const moves = [];
    for (const map of [files, dirs]) for (const key of [...map.keys()]) if (key === from || key.startsWith(`${from}/`)) moves.push([map, key]);
    for (const [map, key] of moves) { map.set(to + key.slice(from.length), map.get(key)); map.delete(key); }
    const parent = from.slice(0, from.lastIndexOf('/'));
    dirs.set(parent, dirs.get(parent).filter(name => name !== from.slice(from.lastIndexOf('/') + 1)));
    add(to);
  };
  const tile = (title, key, name, profile = title.toLowerCase()) => {
    put(`${G}/${title}/entry.ini`, `[game]\nid = ${title}\nprofile = ${profile}\nname = ${name}\n`);
    put(`${G}/${title}/game.json`, JSON.stringify({key, name, tile: title}));
  };
  const mark = name => { try { return JSON.parse(files.get(`${P}/${name}/${PREFIX_GAME}`)); } catch { return null; } };
  const said = text => globalThis.__gv.notes.filter(line => line.includes(text));
  const kept = globalThis.__gv.onTool;
  globalThis.__gv.onTool = (name, args) => { if (name === 'rmtree') drop(args.path); };
  games = [];
  const TMNT = {k: 'steam:3713650', n: 'Teenage Mutant Ninja Turtles: Empire City'};
  tile('FAKE79004', TMNT.k, TMNT.n);
  put(`${P}/fake79004/${user}/AppData/LocalLow/Cortopia Studios/TMNT/save.dat`, 'slot 1');
  put(`${P}/fake79004/${user}/AppData/Roaming/Microsoft/Crypto/x`);
  put(`${P}/fake79004/${steamSaves}/3713650/remote/cloud.sav`, 'stats');
  put(`${P}/fake79004/user.reg`, '[Software\\\\Cortopia Studios\\\\TMNT] slot=1');
  globalThis.__gv.notes = [];
  await removeTile('FAKE79004');
  expect('w10: Remove leaves the tile\'s prefix and writes which game it was', mark('fake79004')?.key === TMNT.k && mark('fake79004').tile === 'FAKE79004'
    && files.get(`${P}/fake79004/${user}/AppData/LocalLow/Cortopia Studios/TMNT/save.dat`) === 'slot 1' && !dirs.has(`${G}/FAKE79004`));
  expect('w10: app.log says where the game\'s saves can be (not Wine\'s own folders)', said('remove FAKE79004 (Teenage Mutant Ninja Turtles: Empire City): prefix fake79004 kept').length === 1
    && said('AppData/LocalLow/Cortopia Studios, Steam userdata 3713650').length === 1 && !said('Microsoft').length);
  const fresh = await freeTitle();
  expect('w10: the kept prefix\'s number still isn\'t handed out', fresh !== 'FAKE79004');
  // another removed game's prefix, an older one of TMNT's, one a Remove before this version left, a game still installed
  put(`${P}/fake79002/${user}/AppData/LocalLow/Honor Code/Narcosis/Resources/Data/Datas/save`);
  put(`${P}/fake79002/${PREFIX_GAME}`, JSON.stringify({key: 'steam:366870', name: 'Narcosis', tile: 'FAKE79002', removed: '2026-12-22T10:00:00.000Z'}));
  put(`${P}/fake79001/${PREFIX_GAME}`, JSON.stringify({key: TMNT.k, name: TMNT.n, tile: 'FAKE79001', removed: '2026-11-01T10:00:00.000Z'}));
  put(`${P}/fake79001/${user}/AppData/LocalLow/Cortopia Studios/TMNT/save.dat`, 'older');
  dir(`${P}/fake79003/${user}/AppData/Local/Hk_project`);
  // the new tile, as buildTile has it when it takes the prefix: entry.ini written, nothing of ours in a prefix yet
  tile(fresh, TMNT.k, TMNT.n);
  globalThis.__gv.notes = [];
  const took = takeKeptPrefix(fresh, TMNT);
  const own = fresh.toLowerCase();
  expect('w10: the game\'s new tile takes the prefix its newest Remove kept, saves and registry in it', took === 'fake79004'
    && files.get(`${P}/${own}/${user}/AppData/LocalLow/Cortopia Studios/TMNT/save.dat`) === 'slot 1'
    && files.get(`${P}/${own}/${steamSaves}/3713650/remote/cloud.sav`) === 'stats' && files.get(`${P}/${own}/user.reg`)?.includes('slot=1')
    && !FileSystem.exists(`${P}/fake79004`) && mark(own)?.taken_by === fresh && mark(own).tile === 'FAKE79004');
  expect('w10: the older kept prefix of the same game and other games\' stay where they are',
    files.get(`${P}/fake79001/${user}/AppData/LocalLow/Cortopia Studios/TMNT/save.dat`) === 'older' && mark('fake79002')?.key === 'steam:366870' && dirs.has(`${P}/fake79003`));
  expect('w10: app.log says which prefix the tile took and what it holds', said(`saves: ${fresh} (${TMNT.n}) takes prefix fake79004, the game's since its Remove on`).length === 1
    && said('AppData/LocalLow/Cortopia Studios').length === 1);
  expect('w10: a tile that has its prefix (taken, or made by a start) takes no other', takeKeptPrefix(fresh, TMNT) === null && FileSystem.exists(`${P}/fake79001`));
  // a game no kept prefix is of: a new prefix, and the log names the ones that don't say whose they were
  const STRAY = {k: 'steam:1332010', n: 'Stray'};
  tile('FAKE79006', STRAY.k, STRAY.n);
  globalThis.__gv.notes = [];
  expect('w10: another game never gets a removed game\'s prefix', takeKeptPrefix('FAKE79006', STRAY) === null && !FileSystem.exists(`${P}/fake79006`)
    && mark('fake79002')?.key === 'steam:366870' && FileSystem.exists(`${P}/fake79001`));
  expect('w10: a new prefix, with the kept ones that don\'t say which game named', said('saves: FAKE79006 (Stray) starts a new prefix; prefixes of removed games that don\'t say which game: fake79003').length === 1);
  // a kept prefix whose tile is in use again (an older install's folder still naming it) isn't taken from it
  tile('FAKE79001', TMNT.k, TMNT.n);
  tile('FAKE79008', TMNT.k, TMNT.n);
  expect('w10: a prefix whose tile is installed stays with it', takeKeptPrefix('FAKE79008', TMNT) === null && FileSystem.exists(`${P}/fake79001`));
  drop(`${G}/FAKE79001`);
  // the rename refused: the game starts in a new prefix, the kept one stays for next time, and it's said why
  const rename = FileSystem.rename;
  FileSystem.rename = () => { throw new Error('Operation not permitted'); };
  globalThis.__gv.notes = [];
  expect('w10: a prefix that won\'t move stays kept, and app.log says why', takeKeptPrefix('FAKE79008', TMNT) === null && mark('fake79001')?.key === TMNT.k
    && said('saves: FAKE79008 (Teenage Mutant Ninja Turtles: Empire City) starts a new prefix, fake79001 (removed 2026-11-01) didn\'t move: Operation not permitted').length === 1);
  FileSystem.rename = rename;
  // a tile whose build failed after the take (publishTile takes its folders away): the prefix is found again
  drop(`${G}/${fresh}`);
  expect('w10: a prefix taken by a tile that failed to build goes to the game\'s next one', takeKeptPrefix('FAKE79008', TMNT) === own
    && files.get(`${P}/fake79008/${user}/AppData/LocalLow/Cortopia Studios/TMNT/save.dat`) === 'slot 1');
  // a game whose prefix has the game's own name (RE7's re7) keeps it anyway: nothing is written or moved
  tile('FAKE79000', 'steam:418370', 'Resident Evil 7', 're7');
  put(`${P}/re7/${user}/Documents/x`);
  globalThis.__gv.notes = [];
  keepPrefix('FAKE79000');
  expect('w10: a prefix with the game\'s own name gets no mark at Remove', !files.has(`${P}/re7/${PREFIX_GAME}`) && said('prefix re7 is the game\'s by name').length === 1);
  expect('w10: nor is one taken for its new tile', takeKeptPrefix('FAKE79000', {k: 'steam:418370', n: 'Resident Evil 7'}) === null);
  // a tile never started has no prefix: Remove says so
  tile('FAKE79009', 'steam:1', 'Never started');
  globalThis.__gv.notes = [];
  keepPrefix('FAKE79009');
  expect('w10: a tile never started has no prefix to keep', said('remove FAKE79009 (Never started): no prefix (never started)').length === 1 && !FileSystem.exists(`${P}/fake79009`));
  expect('w10: savesIn lists at most 8 and counts the rest', (() => {
    for (let i = 0; i < 11; i++) dir(`${P}/fake79010/${user}/Documents/Game ${i}`);
    const list = savesIn(`${P}/fake79010`);
    return list.length === 9 && list[8] === '3 more';
  })());
  // buildTile takes it for a new tile only, before anything of ours (the UEVR loader, OpenComposite) is put in the prefix
  const src = readFileSync(join(source, 'tiles.js'), 'utf8');
  const build = src.slice(src.indexOf('async function buildTile'), src.indexOf('\n}\n', src.indexOf('async function buildTile')));
  expect('w10: buildTile takes the kept prefix right after entry.ini, for a new tile', build.indexOf('if (!record.tile) takeKeptPrefix(title, game);') > build.indexOf("FileSystem.writeFile(`${home}/entry.ini`")
    && build.indexOf('if (!record.tile) takeKeptPrefix(title, game);') < build.indexOf('placeUevrLoaderInPrefix('));
  for (const name of [...dirs.keys()]) if (name.startsWith(P) || name.startsWith(G)) dirs.delete(name);
  for (const name of [...files.keys()]) if (name.startsWith(P) || name.startsWith(G)) files.delete(name);
  dirs.delete('/data/prospero-win');
  FileSystem.rename = old.rename;
  globalThis.__gv.onTool = kept;
}
console.log(failed ? `${failed} failed` : 'all passed');
process.exit(failed ? 1 : 0);
