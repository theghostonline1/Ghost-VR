// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The logs a problem report sends (app/ghost-vr/src/data/reports.js), over a console's files laid out in
// a temporary folder: the tile's newest run from the session-log ring, without the older run's lines
// that follow it in the same file, TGOVR's log of this game's newest launch, and the kernel's newest
// crash block for the game.
import {mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, utimesSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-reports-'));
const root = join(temp, 'console');
const put = (path, text) => { mkdirSync(dirname(join(root, path)), {recursive: true}); writeFileSync(join(root, path), text); };

globalThis.__gvFs = {
  readFile: path => readFileSync(path.startsWith(root) ? path : join(root, path), 'utf8'),
  readDir: path => readdirSync(join(root, path)).map(name => {
    const info = statSync(join(root, path, name));
    return {name, isDirectory: info.isDirectory(), size: info.size, modified: info.mtimeMs};
  }),
};
globalThis.__gvInstalled = {};
const stubs = join(temp, 'stubs');
mkdirSync(stubs);
writeFileSync(join(stubs, 'core.mjs'), 'export const FileSystem = globalThis.__gvFs, Http = {}, DeviceInfo = {get: () => ({firmware: "13.60", model: "CFI-1216A"})};');
writeFileSync(join(stubs, 'console.mjs'), 'export const ON_CONSOLE = false, installInfo = game => globalThis.__gvInstalled[game.k] || null;');
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = async (verb, args) => globalThis.__gvTool ? globalThis.__gvTool(verb, args) : {};');
writeFileSync(join(stubs, 'state.mjs'), "export const note = text => (globalThis.__gvNotes ||= []).push(text), rotateAppLog = () => {}; export const DATA_DIR = '/data/ghostvr';");
writeFileSync(join(stubs, 'works.mjs'), "export const consoleId = () => '0'.repeat(32);");
const url = name => pathToFileURL(join(stubs, name)).href;
const code = readFileSync(join(source, 'reports.js'), 'utf8')
  .replace("import {fixesVersion} from './fixes.js';", "const fixesVersion = () => 'abc123';")
  .replace("import {VERSION as APP_VERSION} from '../version.js';", "const APP_VERSION = '0.9.0';")
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'./console.js'", `'${url('console.mjs')}'`)
  .replace("'./works.js'", `'${url('works.mjs')}'`)
  .replace("'./engine.js'", `'${url('engine.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./unityvr.js'", `'${url('unityvr.mjs')}'`);
writeFileSync(join(stubs, 'unityvr.mjs'), readFileSync(join(source, 'unityvr.js'), 'utf8'));
writeFileSync(join(stubs, 'reports.mjs'), code.replace("import {tgovrLine} from './tgovr.js';", "const tgovrLine = () => 'tgovr: build dfd53f3d, this app\\'s dfd53f3d';"));
const {collectLogs, withoutMetaAccount, ebootInfo, explainRun, explainQuestRun, lastRun, reportBody, BODY_MAX, lastRunEnd, steamVrBindings, LOG_ABOUT, vrText} = await import(url('reports.mjs'));

const line = (seq, t, text) => `REC seq=${seq} t=${t} ${text}`;
// session-3: The Lab's run at t=200 over the start of an older ELDEN RING run at t=100.
put('data/prospero-win/logs/session-3.log', [
  line(4, 200, 'PW_WINE64 tile start'), line(5, 200.1, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79002/entry.ini'),
  line(6, 201, 'gvr: stats lab'), line(7, 120, 'older run line'), line(8, 121, 'older run line 2'),
].join('\n'));
// session-5: another tile's run at t=300, then lines of a run from before the console last started.
put('data/prospero-win/logs/session-5.log', [
  line(5, 300, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79003/entry.ini'), line(6, 310, 'gvr: stats new'),
  line(7, 88000, 'run from the last boot'),
].join('\n'));
// session-4: an older run of the same tile.
put('data/prospero-win/logs/session-4.log', [
  line(5, 50, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79002/entry.ini'), line(6, 51, 'gvr: stats old'),
].join('\n'));
// The ring's order: next.txt says slot 4 is taken next, so slot 3 is the newest and 4 the oldest.
put('data/prospero-win/logs/next.txt', '4\n');
// FAKE79005 after a reboot: slot 2's run (t=40) is newer than slot 1's (t=5000, the boot before).
put('data/prospero-win/logs/session-2.log', line(5, 40, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79005/entry.ini profile=fake79005 dir=/data/pcvr/Five exe=five.exe launcher=') + '\n' + line(6, 41, 'gvr: after the reboot'));
put('data/prospero-win/logs/session-1.log', line(5, 5000, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79005/entry.ini profile=fake79005 dir=/data/pcvr/Five exe=five.exe launcher=') + '\n' + line(6, 5001, 'gvr: before the reboot'));
put('data/ghostvr/games/FAKE79005/entry.ini', '[game]\nprofile = fake79005\ndir = /data/pcvr/Five\nexe = five.exe\n');
// FAKE79004 reused (report 107): Beat Saber ran there (slot 0), then Synth Riders took the tile; its own
// run is older (slot 7).
put('data/prospero-win/logs/session-0.log', line(5, 60, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79004/entry.ini profile=fake79004 dir=/mnt/usb0/Beat Saber exe=Beat Saber.exe launcher=') + '\n' + line(6, 61, 'gvr: beat saber'));
put('data/prospero-win/logs/session-7.log', line(5, 30, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79004/entry.ini profile=fake79004 dir=/data/homebrew/Synth Riders exe=SynthRiders.exe launcher=') + '\n' + line(6, 31, 'gvr: synth riders'));
put('data/ghostvr/games/FAKE79004/entry.ini', '[game]\nprofile = fake79004\nname = Synth Riders\ndir = /data/homebrew/Synth Riders\nexe = SynthRiders.exe\n');
put('data/ghostvr/games/FAKE79002/entry.ini', '[game]\nprofile = fake79002\ndir = /data/pcvr/Lab\nexe = bin/win64/TheLab.exe\nmethod = uevr\nruntime = kit012\n');
put('data/pcvr/Lab/bin/win64/TheLab.exe', 'MZ');
put('data/pcvr/Lab/bin/win64/dinput8.dll', 'MZ');
put('data/pcvr/Lab/ghostvr.json', '{"key":"steam:450390"}');
put('data/pcvr/Lab/bin/win64/uevr_loader.log', 'waiting for a window');
put('data/pcvr/Lab/bin/win64/re2_framework_log.txt', `found TDB 66\n${'waiting for renderer\n'.repeat(20000)}last line`);
const now = Math.floor(Date.now() / 1000);
put(`data/ghostvr/crashes/FAKE79002_${now - 600}.txt`, 'title FAKE79002\n# exception: 0xa002030a (SYSTEM_ILLEGAL_FUNCTION_CALL)');
put(`data/ghostvr/crashes/FAKE79002_${now - 30 * 86400}.txt`, 'title FAKE79002\nlast month');
put(`data/ghostvr/crashes/FAKE79003_${now - 30 * 86400}.txt`, 'title FAKE79003\nlast month');
put(`data/ghostvr/crashes/CUSA12392_${now - 60}.txt`, 'title CUSA12392\n# reason:  abort is called');
put('data/prospero-win/prefixes/fake79002/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/TheLab/log.txt', 'uevr hooked');
// a UEVR profile's scripts' status files (strayer's Ace Combat 7 fixes write one each), beside a settings file of a script
put('data/prospero-win/prefixes/fake79002/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/TheLab/data/intro_banner_status.json', '{"widget":"MovieSubtitleWidget","in_viewport":"false"}');
put('data/prospero-win/prefixes/fake79002/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/TheLab/data/radio_subtitles_status.json', '{"mod":"none"}');
put('data/prospero-win/prefixes/fake79002/drive_c/users/prospero/AppData/Roaming/UnrealVRMod/TheLab/data/gunsight_settings.json', '{"secret":"not a status"}');
put('data/prospero-win/prefixes/fake79002/drive_c/users/prospero/AppData/Local/Lab/Saved/Logs/Lab.log', 'unreal says hi');
put('data/ghostvr/runtime/kit012/pcvr/ps5xr.ini', 'eye_scale = 1.0');
put('data/ghostvr/runtime/kit012/.ghostvr-runtime', 'v0.9.0-beta');
// How the tile's runs ended (TGOVR's payload, tile_ends.c) and what the runtime learned and was told
put('data/ghostvr/ends/FAKE79002.txt', '== FAKE79002 pid 300 ended 2026-11-30T20:00:00Z\nended: closed by the system (Kill App, no crash)\n');
put('data/prospero-win/ps5xr-probe.txt', 'TheLab 2776x2866 ok');
put('data/ghostvr/dxvk.conf', 'dxgi.maxDeviceMemory = 4096');
put('data/prospero-win/profiles/fake79002.profile', '[debug]\nenv = PW_VR_AUDIO=tv');
put('data/tgovr/agent.log', 'x\ntgovr: firmware 13.60\ntgovr: resident, agent 1 bytes\nPS VR game: ASTRO BOT (CUSA12392, version 01.00)\nframes\nPS VR game: Moss (CUSA09760, version 01.00)\nmore\n');

// Runs over 1 MB go on in a new chunk (report 680): FAKE79011's newest run is in slot 1's two chunks, over an older crash
// in slot 0; FAKE79012's lost its first chunk; FAKE79013's chunks belong to the game that had the tile before.
const chunk = (profile, pid, ...lines) => [`PW_REPORT/1 build=d9c00be-vr profile=${profile} cycle=0 pid=${pid} time=1797785838`, ...lines, ''].join('\n');
const entryLine = (tile, dir) => `PW_WINE64 tile entry: /data/ghostvr/games/${tile}/entry.ini profile=${tile.toLowerCase()} dir=${dir} exe=game.exe launcher=`;
const entryFile = (tile, dir) => put(`data/ghostvr/games/${tile}/entry.ini`, `[game]\nprofile = ${tile.toLowerCase()}\ndir = ${dir}\nexe = game.exe\n`);
const longRuns = () => {
  entryFile('FAKE79011', '/data/pcvr/Long'); entryFile('FAKE79012', '/data/pcvr/Longer'); entryFile('FAKE79013', '/data/pcvr/New');
  put('data/prospero-win/logs/session-0.log', chunk('fake79011', 141, line(5, 600, entryLine('FAKE79011', '/data/pcvr/Long')), line(6, 601, 'the older crash')));
  put('data/prospero-win/logs/session-1.previous.log', chunk('fake79011', 244, line(5, 700, entryLine('FAKE79011', '/data/pcvr/Long')), line(6, 701, 'first chunk')));
  put('data/prospero-win/logs/session-1.log', chunk('fake79011', 244, line(900, 760, 'second chunk'), line(901, 761, 'the end')));
  put('data/prospero-win/logs/session-2.previous.log', chunk('fake79012', 250, line(5000, 900, 'third chunk')));
  put('data/prospero-win/logs/session-2.log', chunk('fake79012', 250, line(9000, 950, 'fourth chunk')));
  put('data/prospero-win/logs/session-3.previous.log', chunk('fake79013', 260, line(5, 960, entryLine('FAKE79013', '/data/pcvr/Old')), line(6, 961, 'the old game')));
  put('data/prospero-win/logs/session-3.log', chunk('fake79013', 260, line(900, 990, 'the old game goes on')));
  for (const slot of [4, 5, 6, 7]) put(`data/prospero-win/logs/session-${slot}.log`, '');
  put('data/prospero-win/logs/next.txt', '4\n');
};

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };

globalThis.__gvInstalled = {'steam:450390': {tile: 'FAKE79002'}, 'ps4:CUSA09760': {id: 'CUSA09760'}, 'ps4:CUSA12392': {id: 'CUSA12392'},
  'ps4:CUSA00001': {id: 'CUSA00001'}};
const lab = collectLogs({k: 'steam:450390', t: 'openvr'});
expect('PC: newest run picked', lab.logs?.['session.log']?.includes('gvr: stats lab'));
expect('PC: the older run after it left out', lab.logs && !lab.logs['session.log'].includes('older run'));
expect('PC: the lines before its entry kept', lab.logs?.['session.log']?.includes('tile start'));
expect('PC: entry.ini sent', lab.logs?.['entry.ini']?.includes('profile = fake79002'));
expect('PC: the VR method\'s log (UEVR) and the game\'s own (Unreal)', lab.logs?.['uevr.log'] === 'uevr hooked' && lab.logs['unreal.log'] === 'unreal says hi');
expect('PC: files in its folder', lab.logs?.['files.txt']?.includes('bin/win64/dinput8.dll') && lab.logs['files.txt'].includes('TheLab.exe'));
expect('PC: ps5xr.ini, install record and context', lab.logs?.['ps5xr.ini'] === 'eye_scale = 1.0' && lab.logs['install.json']?.includes('450390')
  && /fixes abc123[\s\S]*firmware 13.60[\s\S]*runtime release v0.9.0-beta/.test(lab.logs['context.txt'] || ''));
expect('PC: the UEVR loader\'s log', lab.logs?.['uevr_loader.log'] === 'waiting for a window');
// w10: a lost save asks first whether the tile's prefix is the one an earlier Remove of the game kept (tiles.js takeKeptPrefix)
expect('PC: context.txt names the tile\'s prefix', /^prefix fake79002$/m.test(lab.logs?.['context.txt'] || ''));
put('data/prospero-win/prefixes/fake79002/ghostvr-game.json', JSON.stringify({key: 'steam:450390', name: 'The Lab', tile: 'FAKE79004',
  removed: '2026-12-21T17:00:00.000Z', taken_by: 'FAKE79002', taken: '2026-12-22T09:00:00.000Z'}));
expect('w10: and where it came from when the tile took a kept one', collectLogs({k: 'steam:450390', t: 'openvr'}).logs?.['context.txt']?.includes('prefix fake79002, kept from FAKE79004 (removed 2026-12-21)'));
rmSync(join(root, 'data/prospero-win/prefixes/fake79002/ghostvr-game.json'));
const scripts = lab.logs?.['uevr-scripts.txt'] || '';
expect('PC: what the UEVR profile\'s scripts wrote down, each under its name, its other files not',
  scripts === '--- intro_banner_status.json\n{"widget":"MovieSubtitleWidget","in_viewport":"false"}\n--- radio_subtitles_status.json\n{"mod":"none"}'
  && LOG_ABOUT['uevr-scripts.txt']);
const refw = lab.logs?.['reframework.log'] || '';
expect('PC: a long log keeps its start and its end', refw.startsWith('found TDB 66') && refw.endsWith('last line')
  && refw.includes('the middle left out') && refw.length <= 256 * 1024 + 64);
expect('PC: the kernel\'s newest crash for the tile', lab.logs?.['kernel.txt']?.includes('0xa002030a'));
expect('PC: every log name the server takes', Object.keys(lab.logs || {}).every(name => /^[\w.-]{1,40}$/.test(name)));
expect('PC: how the tile\'s last runs ended (ends.txt)', lab.logs?.['ends.txt']?.includes('ended: closed by the system'));
expect('PC: the size learner\'s record, dxvk.conf and the tile\'s profile', lab.logs?.['ps5xr-probe.txt'] === 'TheLab 2776x2866 ok'
  && lab.logs['dxvk.conf']?.includes('maxDeviceMemory') && lab.logs['profile.txt']?.includes('PW_VR_AUDIO'));
// The Thrill of the Fight 2 (Discord 12-16): a Quest game's report was refused and would have had only Wine's log.
// Venture's own log says what stopped it; nothing of the player's Meta account goes with it.
{
  put('data/prospero-win/logs/session-6.log', line(5, 70, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79010/entry.ini profile=fake79010 dir=/data/ghostvr/runtime/venture-0251 exe=venture-runtime.exe launcher=') + '\n' + line(6, 71, 'gvr: quest run') + '\n' + line(7, 72, 'I [accounts] SomePlayer (1234567890123)'));
  put('data/ghostvr/games/FAKE79010/entry.ini', '[game]\nprofile = fake79010\ndir = /data/ghostvr/runtime/venture-0251\nexe = venture-runtime.exe\nmethod = quest\nruntime = kit012\n' +
    'args = --runtime-worker --game "Z:\\mnt\\usb0\\Quest\\Thrill 2" --log "Z:\\mnt\\usb0\\Quest\\Thrill 2\\venture.log"\n');
  const token = `OC${'Ab1'.repeat(20)}`;
  put('data/ghostvr/meta/session.json', JSON.stringify({version: 2, key: 'a1b2c3d4e5f6', accessToken: 'secret-session-token', accountId: '1234567890123', alias: 'SomePlayer', displayName: 'Some Player'}));
  put('mnt/usb0/Quest/Thrill 2/venture.log', `I [accounts] SomePlayer (1234567890123) a1b2c3d4e5f6 ${token} secret-session-token nonce=abcdefghijkl\n` +
    'E [java] uncaught java.lang.NoClassDefFoundError: android/hardware/camera2/CameraManager$AvailabilityCallback');
  put('mnt/usb0/Quest/Thrill 2/plan.json', '{"package":"com.example.fight"}');
  put('mnt/usb0/Quest/Thrill 2/ghostvr.json', '{"key":"quest:1"}');
  put('mnt/usb0/Quest/Thrill 2/base.apk', 'PK');
  put('data/ghostvr/runtime/venture-0251/jitmap.log', 'jitmap: 64 imports patched');
  put('data/ghostvr/runtime/venture-0251/GHOSTVR-BUILD.txt', 'gv5\nVenture 0.2.5.1');
  globalThis.__gvInstalled['quest:1'] = {tile: 'FAKE79010'};
  const quest = collectLogs({k: 'quest:1', t: 'quest'}).logs || {};
  expect('Quest: Venture\'s log with what stopped the game', quest['venture.log']?.includes('CameraManager$AvailabilityCallback'));
  expect('Quest: nothing of the Meta account in it', !/SomePlayer|1234567890123|a1b2c3d4e5f6|Ab1Ab1|secret-session|abcdefghijkl/.test(Object.values(quest).join('\n')));
  expect('Quest: the run, the shim\'s log, the build, the plan and the game\'s own files', quest['session.log']?.includes('gvr: quest run') &&
    quest['jitmap.log'] && quest['venture-build.txt']?.startsWith('gv5') && quest['plan.json']?.includes('com.example.fight') &&
    quest['install.json'] && quest['files.txt']?.includes('base.apk') && !quest['files.txt'].includes('jitmap.log'));
  expect('Quest: every log has a line on the send screen', Object.keys(quest).every(name => LOG_ABOUT[name]));
  expect('Quest: signed out, the rest of the text as it is', withoutMetaAccount('two nonces: none, a token ring', '') === 'two nonces: none, a token ring');
}
{
  // app.log goes with an install that stopped, and up to 1.0.25 it named the account at each sign-in
  put('data/ghostvr/app.log', 'meta: signed in as SomePlayer (account 1234567890123, key a1b2c3d4e5f6)\ninstall of quest:9 stopped\n');
  const failed = collectLogs({k: 'quest:9', t: 'quest'}, {source: 'folder', error: 'no APK'}).logs?.['app.log'] || '';
  expect('Quest: a stopped install\'s app log without the Meta account', failed.includes('quest:9 stopped') && !/SomePlayer|1234567890123|a1b2c3d4e5f6/.test(failed));
}
globalThis.__gvInstalled['steam:2'] = {tile: 'FAKE79003'};
const boot = collectLogs({k: 'steam:2', t: 'openvr'}).logs?.['session.log'] || '';
expect('PC: a run from the last boot left out', boot.includes('stats new') && !boot.includes('last boot'));
expect('PC: a crash older than a week left out', !collectLogs({k: 'steam:2', t: 'openvr'}).logs?.['kernel.txt']);
put('data/prospero-win/prefixes/fake79004/drive_c/users/prospero/AppData/LocalLow/Beat Games/Beat Saber/Player.log', "Mono path[0] = 'Z:/mnt/usb0/Beat Saber/Beat Saber_Data/Managed'\nbeat saber unity");
put('data/prospero-win/prefixes/fake79004/drive_c/users/prospero/AppData/LocalLow/Kluge Interactive/SynthRiders/Player.log', "Mono path[0] = 'Z:/data/homebrew/Synth Riders/SynthRiders_Data/Managed'\nsynth unity");
put('data/homebrew/Synth Riders/SynthRiders_Data/app.info', 'Kluge Interactive\nSynthRiders');
globalThis.__gvInstalled['steam:5'] = {tile: 'FAKE79005'};
const five = collectLogs({k: 'steam:5', t: 'openvr'}).logs?.['session.log'] || '';
expect('PC: the newest slot by next.txt, not by uptime (a reboot restarts t=)', five.includes('after the reboot') && !five.includes('before the reboot'));
globalThis.__gvInstalled['steam:885000'] = {tile: 'FAKE79004'};
const synth = collectLogs({k: 'steam:885000', t: 'openvr'}).logs?.['session.log'] || '';
expect('PC: a reused tile sends this game\'s run, not the game it had before (107)', synth.includes('synth riders') && !synth.includes('beat saber'));
const synthUnity = collectLogs({k: 'steam:885000', t: 'openvr'}).logs?.['Player.log'] || '';
expect('PC: Unity\'s log from the folder app.info names, not the tile\'s earlier game', synthUnity.includes('synth unity'));
// Beat Saber 303/304/346: Unity couldn't load globalgamemanagers; unity.txt now lists the data files with the
// Unity version in each one's header.
put('data/homebrew/Synth Riders/SynthRiders_Data/globalgamemanagers', `\u0000\u0000\u0000\u0016\u0000\u0000\u0000\u0000 2021.3.16f1\u0000 rest`);
put('data/homebrew/Synth Riders/SynthRiders_Data/resources.assets', 'big');
const synthData = collectLogs({k: 'steam:885000', t: 'openvr'}).logs?.['unity.txt'] || '';
expect('PC: unity.txt names the data files and the Unity version globalgamemanagers was built with',
  synthData.includes('data: globalgamemanagers') && synthData.includes('(Unity 2021.3.16f1)') && /data: resources\.assets 3$/m.test(synthData));
expect('PC: no list of VR devices in it: said so', synthData.includes('VR devices: no list found'));
// BeacHouSeX 611 (Unity 5.5, no boot.config): which VR devices it tries, and in which order
put('data/homebrew/Synth Riders/SynthRiders_Data/globalgamemanagers', `\u0000\u0000\u0000\u0011 5.5.0f3\u0000\u0000\u0003\u0000\u0000\u0000\u0006\u0000\u0000\u0000Oculus\u0000\u0000\u0004\u0000\u0000\u0000None\u0006\u0000\u0000\u0000OpenVR\u0000\u0000\u0001`);
const oldUnity = collectLogs({k: 'steam:885000', t: 'openvr'}).logs?.['unity.txt'] || '';
expect('PC: Unity 5: its version and the VR devices it tries', oldUnity.includes('(Unity 5.5.0f3)') && oldUnity.includes('VR devices: Oculus, None, OpenVR'));
put('data/homebrew/Synth Riders/SynthRiders_Data/globalgamemanagers', `\u0000\u0000\u0000\u0016\u0000\u0000\u0000\u0000 2021.3.16f1\u0000 rest`);
// VR Kanojo 636: what the game's own code says about SteamVR goes with the report, read by gv-tool
put('data/ghostvr/games/FAKE79006/entry.ini', '[entry]\nmethod = openxr\ndir = /data/homebrew/Kanojo\nexe = VRK.exe\n');
globalThis.__gvInstalled['steam:6'] = {tile: 'FAKE79006'};
put('data/homebrew/Kanojo/VRK_Data/il2cpp_data/Metadata/global-metadata.dat', 'x');
let nearArgs = null;
globalThis.__gvTool = (verb, args) => { nearArgs = {verb, ...args}; put('data/ghostvr/vr-text.txt', 'OpenXR runtime must be set to SteamVR'); return {hits: 2}; };
const kanojo = await vrText({k: 'steam:6', t: 'openxr'});
expect('PC: vr-text.txt has what the game says about SteamVR', kanojo['vr-text.txt'] === 'global-metadata.dat: 2 places\nOpenXR runtime must be set to SteamVR'
  && nearArgs.verb === 'near' && nearArgs.path === '/data/homebrew/Kanojo/VRK_Data/il2cpp_data/Metadata/global-metadata.dat');
globalThis.__gvTool = () => { throw new Error('gone'); };
expect('PC: the report goes without it when it can\'t be read', Object.keys(await vrText({k: 'steam:6', t: 'openxr'})).length === 0);
expect('not for a PS4 game', Object.keys(await vrText({k: 'steam:6', t: 'psvr'})).length === 0);
globalThis.__gvTool = null;
// VR Kanojo 389 sent no Player.log: app.info named a folder with none. The scan finds this game's log anyway.
put('data/homebrew/Synth Riders/SynthRiders_Data/app.info', 'Kluge Interactive\nSynth Riders VR');
const synthMoved = collectLogs({k: 'steam:885000', t: 'openvr'}).logs?.['Player.log'] || '';
expect('PC: app.info names a folder with no log: this game\'s log from the scan (389)', synthMoved.includes('synth unity'));
rmSync(join(root, 'data/homebrew/Synth Riders/SynthRiders_Data/app.info'));
// Koikatsu 379 (Unity 5.6): the log is <exe>_Data/output_log.txt beside the program
put('data/homebrew/Synth Riders/SynthRiders_Data/output_log.txt', 'Initialize engine version: 5.6.2p4 old unity log');
const synthOld = collectLogs({k: 'steam:885000', t: 'openvr'}).logs?.['Player.log'] || '';
expect('PC: an old Unity game\'s output_log.txt beside the program (379)', synthOld.includes('old unity log'));
rmSync(join(root, 'data/homebrew/Synth Riders/SynthRiders_Data/output_log.txt'));
const synthScan = collectLogs({k: 'steam:885000', t: 'openvr'}).logs?.['Player.log'] || '';
expect('PC: without app.info, only a Unity log of this game\'s folder', synthScan.includes('synth unity'));
// Duck Season 555 (Unity 2017.4): output_log.txt in LocalLow, before Unity named it Player.log
put('data/homebrew/Synth Riders/SynthRiders_Data/app.info', 'Kluge Interactive\nSynth Riders 2017');
put('data/prospero-win/prefixes/fake79004/drive_c/users/prospero/AppData/LocalLow/Kluge Interactive/Synth Riders 2017/output_log.txt', 'unity 2017 log');
const synth2017 = collectLogs({k: 'steam:885000', t: 'openvr'}).logs?.['Player.log'] || '';
expect('PC: Unity 2017\'s output_log.txt under LocalLow (555)', synth2017.includes('unity 2017 log'));
rmSync(join(root, 'data/homebrew/Synth Riders/SynthRiders_Data/app.info'));
rmSync(join(root, 'data/prospero-win/prefixes/fake79004/drive_c/users/prospero/AppData/LocalLow/Kluge Interactive/Synth Riders 2017/output_log.txt'));
// Blade and Sorcery 560/564: Player.log says only "Crash!!!"; the crash folder it names has error.log
put('data/prospero-win/prefixes/fake79004/drive_c/users/prospero/AppData/LocalLow/Kluge Interactive/SynthRiders/Player.log',
  "Mono path[0] = 'Z:/data/homebrew/Synth Riders/SynthRiders_Data/Managed'\nsynth unity\nCrash!!!\nA crash has been intercepted by the crash handler. For call stack and other details, see the latest crash report generated in:\n * C:/users/prospero/AppData/Local/Temp/Kluge Interactive/SynthRiders/Crashes\n");
const crashes = 'data/prospero-win/prefixes/fake79004/drive_c/users/prospero/AppData/Local/Temp/Kluge Interactive/SynthRiders/Crashes';
put(`${crashes}/Crash_2026-12-01_000000000/error.log`, 'old crash');
put(`${crashes}/Crash_2026-12-12_101010101/error.log`, 'SynthRiders.exe caused an Access Violation (0xc0000005) in module UnityPlayer.dll at 0033:6d4c1a2b');
utimesSync(join(root, `${crashes}/Crash_2026-12-01_000000000`), new Date(Date.now() - 86400000), new Date(Date.now() - 86400000));
const synthCrash = collectLogs({k: 'steam:885000', t: 'openvr'}).logs?.['unity-crash.txt'] || '';
expect('PC: Unity\'s newest crash record from the folder Player.log names (560/564)', synthCrash.includes('Access Violation') && !synthCrash.includes('old crash'));
// Moss VR (report 238): Unreal run from its own folder writes Saved/ next to Binaries/, and its crash folder
// has the error an empty "Fatal error!" box leaves out.
put('data/ghostvr/games/FAKE79006/entry.ini', '[game]\nprofile = fake79006\ndir = /mnt/ext1/moss\nexe = Moss/Binaries/Win64/Moss-Win64-Shipping.exe\n');
put('data/prospero-win/logs/session-6.log', line(5, 70, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79006/entry.ini profile=fake79006 dir=/mnt/ext1/moss exe=Moss/Binaries/Win64/Moss-Win64-Shipping.exe launcher=') + '\n' + line(6, 71, 'gvr: moss'));
put('mnt/ext1/moss/Moss/Binaries/Win64/Moss-Win64-Shipping.exe', 'MZ');
put('mnt/ext1/moss/Moss/Saved/Logs/Moss.log', 'LogWindows: Error: Fatal error: [File:D3D12Util.cpp]');
put('mnt/ext1/moss/Moss/Saved/Crashes/UE4CC-Windows-1/CrashContext.runtime-xml', '<ErrorMessage>Assertion failed: Pool</ErrorMessage>');
globalThis.__gvInstalled['steam:846470'] = {tile: 'FAKE79006'};
const mossPc = collectLogs({k: 'steam:846470', t: 'openxr'}).logs || {};
expect('PC: Unreal\'s log and crash record next to Binaries/ (238)', mossPc['unreal.log']?.includes('D3D12Util') && mossPc['unreal-crash.txt']?.includes('Assertion failed'));
// Ziggy 553/559: "Failed to open descriptor file" and nothing else; the paks and the build's manifest now sent
put('mnt/ext1/moss/Moss/Content/Paks/Moss-WindowsNoEditor.pak', 'PAK');
put('mnt/ext1/moss/Engine/Content/Paks/engine.pak', 'E');
put('mnt/ext1/moss/Manifest_NonUFSFiles_Win64.txt', 'Moss/Binaries/Win64/Moss-Win64-Shipping.exe\t2026-12-01');
const mossPaks = collectLogs({k: 'steam:846470', t: 'openxr'}).logs || {};
expect('PC: an Unreal game\'s paks in files.txt and its NonUFS manifest (553/559)',
  /^Moss\/Content\/Paks\/Moss-WindowsNoEditor\.pak 3$/m.test(mossPaks['files.txt'] || '') && !mossPaks['files.txt'].includes('engine.pak')
  && mossPaks['unreal-manifest.txt']?.includes('Moss-Win64-Shipping.exe'));
// The Marvellous Machine 395: TMMSteam/Binaries/Win64/TheMarvellousMachine-Win64-Shipping.exe logs as
// TheMarvellousMachine.log; its report had only an empty crash record. Then the crash folder's copy of the log.
put('data/ghostvr/games/FAKE79007/entry.ini', '[game]\nprofile = fake79007\ndir = /mnt/ext1/tmm\nexe = TMMSteam/Binaries/Win64/TheMarvellousMachine-Win64-Shipping.exe\n');
put('data/prospero-win/logs/session-7.log', line(5, 70, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79007/entry.ini profile=fake79007 dir=/mnt/ext1/tmm exe=TMMSteam/Binaries/Win64/TheMarvellousMachine-Win64-Shipping.exe launcher=') + '\n' + line(6, 71, 'gvr: tmm'));
put('mnt/ext1/tmm/TMMSteam/Binaries/Win64/TheMarvellousMachine-Win64-Shipping.exe', 'MZ');
put('mnt/ext1/tmm/TMMSteam/Saved/Logs/TheMarvellousMachine.log', 'LogOutputDevice: Error: Ensure condition failed: tmm');
put('mnt/ext1/tmm/TMMSteam/Saved/Crashes/UECC-Windows-1/CrashContext.runtime-xml', '<ErrorMessage></ErrorMessage>');
globalThis.__gvInstalled['steam:1000510'] = {tile: 'FAKE79007'};
const tmm = collectLogs({k: 'steam:1000510', t: 'openvr'}).logs || {};
expect('PC: Unreal\'s log by the program\'s project name, not the folder\'s (395)', tmm['unreal.log']?.includes('Ensure condition failed: tmm'));
rmSync(join(root, 'mnt/ext1/tmm/TMMSteam/Saved/Logs'), {recursive: true});
put('mnt/ext1/tmm/TMMSteam/Saved/Crashes/UECC-Windows-1/TheMarvellousMachine.log', 'LogWindows: Error: crash copy tmm');
const tmm2 = collectLogs({k: 'steam:1000510', t: 'openvr'}).logs || {};
expect('PC: no Saved/Logs: the log copy in the crash folder (395)', tmm2['unreal.log']?.includes('crash copy tmm'));
// Borderlands 2 VR 334/431 (Unreal Engine 3): its log is Documents/My Games/<game>/<Name>Game/Logs/Launch.log
put('data/ghostvr/games/FAKE79008/entry.ini', '[game]\nprofile = fake79008\ndir = /mnt/ext1/ghostvr/pc/steam-991260\nexe = Binaries/Win64/Borderlands2VR.exe\n');
// (its run after Moss's in slot 6, a later run of that boot: the slots go 0 to 7)
put('data/prospero-win/logs/session-6.log', line(5, 70, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79006/entry.ini profile=fake79006 dir=/mnt/ext1/moss exe=Moss/Binaries/Win64/Moss-Win64-Shipping.exe launcher=') + '\n' + line(6, 71, 'gvr: moss') + '\n' +
  line(7, 2000, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79008/entry.ini profile=fake79008 dir=/mnt/ext1/ghostvr/pc/steam-991260 exe=Binaries/Win64/Borderlands2VR.exe launcher=') + '\n' + line(8, 2001, 'gvr: bl2'));
put('mnt/ext1/ghostvr/pc/steam-991260/Binaries/Win64/Borderlands2VR.exe', 'MZ');
put('data/prospero-win/prefixes/fake79008/drive_c/users/prospero/Documents/My Games/Borderlands 2 VR/WillowGame/Logs/Launch.log', 'Log: Init: HMD device: none found');
globalThis.__gvInstalled['steam:991260'] = {tile: 'FAKE79008'};
const bl2 = collectLogs({k: 'steam:991260', t: 'openvr'}).logs || {};
expect('PC: Unreal Engine 3\'s Launch.log under Documents/My Games (431)', bl2['unreal.log']?.includes('HMD device: none found'));
// How the tile's newest run ended (tiles.js refreshWinedebug traces exceptions after an unhandled one, DOOM VFR 408)
expect('run end: no exit line yet, nothing said', lastRunEnd('FAKE79007') === null);
put('data/prospero-win/logs/session-7.log', [line(5, 70, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79007/entry.ini profile=fake79007 dir=/mnt/ext1/tmm exe=TMMSteam/Binaries/Win64/TheMarvellousMachine-Win64-Shipping.exe launcher='),
  line(6, 75, 'WINE wine: Unhandled page fault on write access to 0000000000000000 at address 00000001414C8526 (thread 0088), no debugger, ending the process'),
  line(7, 76, 'PW_WINE64 vr shutdown why=wine-exit loaded=1')].join('\n'));
expect('run end: Wine ended it on an unhandled exception', lastRunEnd('FAKE79007') === 'unhandled');
put('data/prospero-win/logs/session-7.log', [line(5, 70, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79007/entry.ini profile=fake79007 dir=/mnt/ext1/tmm exe=TMMSteam/Binaries/Win64/TheMarvellousMachine-Win64-Shipping.exe launcher='),
  line(7, 90, 'PW_WINE64 vr shutdown why=wine-exit loaded=1')].join('\n'));
expect('run end: any other end is clean', lastRunEnd('FAKE79007') === 'clean');
expect('run end: a tile with no run', lastRunEnd('FAKE79099') === null);
// UnLoop 457 (Unreal 5): Wine ended before the game loaded VR, no message box: early (trace on next launch)
put('data/prospero-win/logs/session-7.log', [line(5, 70, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79007/entry.ini profile=fake79007 dir=/mnt/ext1/tmm exe=TMMSteam/Binaries/Win64/TheMarvellousMachine-Win64-Shipping.exe launcher='),
  line(6, 71, 'PW_WINE64 exit sink_calls=216'), line(7, 71, 'PW_WINE64 vr shutdown why=wine-exit loaded=0')].join('\n'));
expect('run end: Wine ended before VR loaded, no message box: early', lastRunEnd('FAKE79007') === 'early');
put('data/prospero-win/logs/session-7.log', [line(5, 70, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79007/entry.ini profile=fake79007 dir=/mnt/ext1/tmm exe=TMMSteam/Binaries/Win64/TheMarvellousMachine-Win64-Shipping.exe launcher='),
  line(6, 71, 'WINE 0024:trace:msgbox:MSGBOX_OnInit L"No VR devices"'), line(7, 72, 'PW_WINE64 vr shutdown why=wine-exit loaded=0')].join('\n'));
expect('run end: a message box said why: clean', lastRunEnd('FAKE79007') === 'clean');
// A native game's folder keeping UEVR's loader log from an older install (Subside 357) doesn't send it;
// a R.E.A.L. VR game sends R.E.A.L. VR's own log (FINAL FANTASY VII REBIRTH 339).
put('mnt/ext1/moss/Moss/Binaries/Win64/uevr_loader.log', 'an old install');
put('mnt/ext1/moss/Moss/Binaries/Win64/RealVR64.log', 'realvr hooked dxgi');
const mossAgain = collectLogs({k: 'steam:846470', t: 'openxr'}).logs || {};
expect('PC: no stale UEVR loader log for a game that isn\'t UEVR\'s (357)', !mossAgain['uevr_loader.log'] && !mossAgain['realvr.log']);
put('data/ghostvr/games/FAKE79006/entry.ini', '[game]\nprofile = fake79006\ndir = /mnt/ext1/moss\nexe = Moss/Binaries/Win64/Moss-Win64-Shipping.exe\nmethod = realvr\n');
expect('PC: R.E.A.L. VR\'s own log for a R.E.A.L. VR game (339)', collectLogs({k: 'steam:846470', t: 'realvr'}).logs?.['realvr.log'] === 'realvr hooked dxgi');
// An RE Engine game sends its own settings file, not the default copy beside it (Resident Evil 2 359);
// a game played another way doesn't.
// (the Moss tile's run, played as an RE Engine game: the session ring's eight slots are taken)
put('data/ghostvr/games/FAKE79006/entry.ini', '[game]\nprofile = fake79006\ndir = /mnt/ext1/moss\nexe = Moss/Binaries/Win64/Moss-Win64-Shipping.exe\nmethod = refw\n');
put('mnt/ext1/moss/Moss/Binaries/Win64/re2_config.ini', '[Render]\nTextureQuality=High (8GB)\nTargetPlatform=DirectX12\n');
put('mnt/ext1/moss/Moss/Binaries/Win64/re2_config_default.ini', 'the defaults');
const re2 = collectLogs({k: 'steam:846470', t: 'refw'}).logs || {};
expect('PC: an RE Engine game\'s own settings file, not its default copy (359)',
  /--- re2_config\.ini\n\[Render\]\nTextureQuality=High \(8GB\)/.test(re2['game-config.txt'] || '') && !re2['game-config.txt'].includes('the defaults'));
expect('PC: no game settings file for a game played another way', !lab.logs?.['game-config.txt'] && !mossPc['game-config.txt']);
const moss = collectLogs({k: 'ps4:CUSA09760', t: 'psvr'}).logs;
expect('PS4: context.txt says which TGOVR ran', moss?.['context.txt']?.includes('tgovr: build dfd53f3d'));
expect('PS4: last game is this one, after TGOVR\'s firmware and build', moss?.['agent.log']?.startsWith('tgovr: firmware 13.60\ntgovr: resident')
  && moss['agent.log'].includes('PS VR game: Moss') && !moss['agent.log'].includes('ASTRO'));
expect('PS4: context', moss?.['context.txt']?.includes('firmware 13.60') && moss['context.txt'].includes('title CUSA09760'));
expect('PS4: no crash, no kernel.txt', moss && !moss['kernel.txt']);
const astro = collectLogs({k: 'ps4:CUSA12392', t: 'psvr'}).logs;
expect('PS4: another game played since, this one\'s run up to it', astro?.['agent.log']?.startsWith('tgovr: firmware 13.60')
  && astro['agent.log'].includes('PS VR game: ASTRO BOT') && astro['agent.log'].includes('frames') && !astro['agent.log'].includes('Moss'));
expect('PS4: the kernel\'s crash for the title', astro?.['kernel.txt']?.includes('abort is called'));
expect('PS4: never played, nothing sent', collectLogs({k: 'ps4:CUSA00001', t: 'psvr'}).missing);
expect('PS4: no eboot kept, no eboot.txt', !('eboot.txt' in moss));
put('data/tgovr/eboot/CUSA09760.txt', 'title CUSA09760\nversion 01.00\nsource /mnt/sandbox/pfsmnt/CUSA09760-app0/eboot.bin 41 1\nformat SELF\nbytes 41943040\nsha256 abababababababababababababababababababababababababababababababab\n');
const kept = collectLogs({k: 'ps4:CUSA09760', t: 'psvr'}).logs;
expect('PS4: the eboot TGOVR kept goes as eboot.txt', kept?.['eboot.txt']?.includes('sha256 abababababababababababababababababababababababababababababababab')
  && JSON.stringify(ebootInfo(kept['eboot.txt'])) === JSON.stringify({title: 'CUSA09760', bytes: 41943040, sha256: 'abababababababababababababababababababababababababababababababab'}));
put('data/tgovr/eboot/CUSA12392.txt', 'title CUSA12392\nbytes 12\n');
expect('PS4: a half-written eboot.txt is left out', !('eboot.txt' in (collectLogs({k: 'ps4:CUSA12392', t: 'psvr'}).logs || {})));
// TGOVR 0.9.5's lines start with the time: a build line from an earlier load is the same line
put('data/tgovr/agent.log', '03:00:00.000 tgovr: firmware 8.40\n03:00:00.002 tgovr: resident, agent 2 bytes\n'
  + '03:02:00.000 tgovr: resident, agent 2 bytes\n03:03:00.000 tgovr: PS VR game: Moss (CUSA09760, version 01.00)\n03:03:01.000 frames\n');
const timed = collectLogs({k: 'ps4:CUSA09760', t: 'psvr'}).logs?.['agent.log'] || '';
expect('PS4: timed lines, firmware and build once each', timed.startsWith('03:00:00.000 tgovr: firmware 8.40\n03:02:00.000 tgovr: resident')
  && timed.includes('PS VR game: Moss') && timed.endsWith('frames\n'));
put('data/tgovr/agent.log', 'tgovr: firmware 8.40\ntgovr: resident, agent 2 bytes\ntgovr: PS VR game: Moss (CUSA09760, version 01.00)\n'
  + 'mem: 320 MB reserved\n' + 'vr2: a long session line\n'.repeat(60000) + 'the end\n');
const long = collectLogs({k: 'ps4:CUSA09760', t: 'psvr'}).logs?.['agent.log'] || '';
expect('PS4: a run longer than 1 MB is still found, with its start and its end', long.includes('PS VR game: Moss')
  && long.includes('mem: 320 MB reserved') && long.includes('the middle left out') && long.endsWith('the end\n')
  && long.length <= 1024 * 1024);
// a PS VR game TGOVR took for a flat one: its run can be reported, and the server's proof is in it
put('data/tgovr/agent.log', '09:00:00.000 tgovr: firmware 13.60\n09:00:00.001 tgovr: resident, agent 2 bytes\n'
  + '09:01:15.000 tgovr: not a PS VR game: Minecraft (CUSA00744, version 03.05), pid 103: no libSceHmd 15 s after it started, so it was left alone\n');
globalThis.__gvInstalled['ps4:CUSA00744'] = {id: 'CUSA00744'};
const flat = collectLogs({k: 'ps4:CUSA00744', t: 'psvr'}).logs?.['agent.log'] || '';
expect('PS4: a game TGOVR left alone can be reported, with why', flat.includes('so it was left alone') && flat.includes('PS VR game:')
  && flat.startsWith('09:00:00.000 tgovr: firmware'));
expect('not installed, nothing sent', collectLogs({k: 'steam:1', t: 'openvr'}).missing);
put('data/ghostvr/app.log', 'job link steam:7: Existing extraction has no matching, valid completion receipt\n');
const stopped = collectLogs({k: 'steam:7', n: 'Racer', t: 'uevr'}, {source: 'link', error: 'Existing extraction'});
expect('stopped install: app log and the error', stopped.install && stopped.logs['app.log'].includes('job link steam:7:')
  && stopped.logs['context.txt'].includes('install link stopped: Existing extraction'));

// A Steam download that stopped (Spin Rhythm XD 542, "No Windows content to install"): steam.log's lines for that app
put('data/ghostvr/steam/steam.log', ['12-10 10:00:00 install app=1058830 step=depots result=rejected detail=1058831:not windows',
  '12-10 10:00:00 install app=1058830 step=depots result=none detail=no depot', '12-10 10:00:01 install app=105883 step=other result=x detail=y',
  '12-10 10:00:02 auth ok'].join('\n'));
{
  const spin = collectLogs({k: 'steam:1058830', n: 'Spin Rhythm XD', t: 'openxr', i: {steam: 1058830}},
    {source: 'steam', error: 'No Windows content to install.', detail: {appid: 1058830}});
  const lines = spin.logs?.['steam.txt']?.split('\n') || [];
  expect('stopped Steam download: steam.log lines for that app only', lines.length === 2 && lines[0].includes('1058831:not windows'));
}

// What ended a PC run, from testers' session logs (their folders cut to Z:\\game): reports 100-125.
const run = n => readFileSync(new URL(`samples/runs/${n}.log`, import.meta.url), 'utf8');
const said = n => explainRun(run(n))?.text || '';
// the samples are testers' logs, kept out of the public repo: these cases run where they are
const samples = (() => { try { readFileSync(new URL('samples/runs/100.log', import.meta.url)); return true; } catch { return false; } })();
if (!samples) console.log('skip report samples (private)');
if (samples) {
expect('report 100: the fault named in the game\'s own vulkan-1.dll', said(100) === 'Wine stopped the game: page fault in vulkan-1.dll+0xb1e1');
expect('report 115: the DLL it needs', said(115) === 'It needs MFReadWrite.dll, which isn’t beside the program');
expect('report 117: a .NET helper picked', said(117).startsWith('The program is a .NET one'));
expect('report 119: graphics memory ran out, then the fault', said(119).startsWith('It ran out of graphics memory, then stopped (page fault in '));
expect('report 102 and 125: closed by itself, no error', /^It closed by itself [0-9.]+ s in/.test(said(102)) && /^It closed by itself/.test(said(125)));
expect('report 47: out of file descriptors, not a missing DLL', said(47).startsWith('The console refused to open another file'));
expect('a program in Steam\'s DRM wrapper that closes by itself says so', /^It closed by itself [0-9.]+ s in: its program is wrapped in Steam's DRM/.test(explainRun(run(125), {steamstub: true})?.text || ''));
}
{
  const stubbed = explainRun(['REC seq=1 t=830.0 PW_WINE64 start', 'REC seq=2 t=840.1 WINE 0024:err:module:import_dll Library winegstreamer.dll (which is needed by L"C:\\\\windows\\\\system32\\\\wmadmod.dll") not found',
    'REC seq=3 t=879.5 WINE wine: Call from 0000008FFFBAD997 to unimplemented function msvcr110.dll.?_NewCollection@_AsyncTaskCollection@details@Concurrency@@SAPEAV123@PEAV_CancellationTokenState@23@@Z, aborting',
    'REC seq=4 t=880.0 PW_WINE64 vr shutdown why=wine-exit loaded=1'].join('\n'));
  expect('a stub that ended the game is the reason, not a missing part before it (Fallout 4 VR 587)', /doesn’t have yet \(msvcr110\.dll\.\?_NewCollection/.test(stubbed?.text || ''));
}
expect('a driver crash on saved shaders is named (Resident Evil 3 648)', /crashed on its saved shaders/.test(explainRun(['REC seq=1 t=28630.3 PW_WINE64 start',
  'REC seq=601 t=28635.0 WINE 0058:err:vulkan:vkCreateComputePipelines Exception 0xc0000005 in Unix call.', 'REC seq=604 t=28635.0 PW_WINE64 tile exit reason=wine-exit'].join('\n'))?.text || ''));
expect('a run still going says nothing', explainRun('REC seq=1 t=5.0 PW_WINE64 alive tick=60') === null);

// Why a Quest game went back to Home, from Venture's log (lines as The Thrill of the Fight 2 673 wrote them).
{
  const start = at => `  ${at.toFixed(3)}    36 I [launch] Process started at 2026-12-20T03:55:50Z`;
  const ask = (at, end) => `  ${at.toFixed(3)}    76 W [ovrplatform] ovr_Entitlement_GetIsViewerEntitled request=2 type=0x186b58b1${end}`;
  const frames = (at, n) => `  ${at.toFixed(3)}   432 I [xr] Frames submitted=${n} xrEndFrame_errors=0 submission_fps=0.00`;
  const exit = at => `  ${at.toFixed(3)}   204 I [thread] guest requested process exit 0`;
  const says = (...lines) => explainQuestRun(lines.join('\n'))?.text || '';
  const refused = [start(222.6), ask(245.7, ''), `  246.336    76 I [ovrplatform] Entitlement from the app's store listing: not owned`, ask(246.3, ' error=-20002'),
    frames(246.9, 1), '       248.640   252 E [Unity] ServicesInitializationException: Singleton is not initialized.', '  at TOTF2.Platform.Provider.OnDestroy () [0x00000]', exit(249.6)];
  expect('Quest: closed on Meta\'s "not owned" says so (The Thrill of the Fight 2 673)', /^Meta says the signed-in account doesn’t own it/.test(says(...refused)));
  expect('Quest: a game that plays on after "not owned" has nothing to say', says(...refused.slice(0, -1), frames(320, 5000), exit(400)) === '');
  expect('Quest: a later check that passed counts', says(start(1), ask(2, ' error=-20002'), ask(3, ' completed'), exit(9)) === '');
  expect('Quest: only the newest run counts', says(...refused, start(300), frames(310, 900), exit(320)) === '');
  expect('Quest: nobody signed in', /^It needs your Meta account/.test(says(start(1), ask(5, ' error=-20001'), exit(6))));
  expect('Quest: proof of a real headset', /proof that it runs on a real Quest/.test(says(start(1),
    '  5.000    76 W [ovrplatform] ovr_DeviceApplicationIntegrity_GetIntegrityToken request=7 type=0x1 error=-1', exit(8))));
  expect('Quest: the game\'s own message', says(start(1), '  5.000    36 W [dialog] Shown without presentation: Warning: Your device does not match the hardware requirements', exit(8))
    === 'It closed after this message: Warning: Your device does not match the hardware requirements');
  const patch = at => `  ${at}    280 W [vfs] Missing expansion file: the game looked for patch.7.com.example.iron.obb, which this install does not have`;
  expect('Quest: an optional patch file nobody misses says nothing', says(start(1), patch('2.000'), frames(9, 3), exit(9)) === '');
  expect('Quest: a missing big file', says(start(1), patch('2.000'), `  3.000   280 E [Unity] Unable to load GUID for '/obb/patch.7.com.example.iron.obb'`, exit(9)) === 'It needs patch.7.com.example.iron.obb next to its APK');
  // and on the game's page: the tile's own log, once the run has ended
  globalThis.__gvInstalled['quest:3'] = {tile: 'FAKE79011', method: 'quest'};
  put('data/ghostvr/games/FAKE79011/entry.ini', '[game]\nprofile = fake79011\ndir = /data/ghostvr/runtime/venture-0251\nexe = venture-runtime.exe\nmethod = quest\n' +
    'args = --runtime-worker --game "Z:\\data\\Fight 2\\com.example.two" --log "Z:\\data\\Fight 2\\com.example.two\\venture.log"\n');
  put('data/Fight 2/com.example.two/venture.log', refused.join('\r\n'));
  const entry = 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79011/entry.ini profile=fake79011 dir=/data/ghostvr/runtime/venture-0251 exe=venture-runtime.exe launcher=';
  put('data/prospero-win/logs/session-6.log', line(5, 90, entry));
  expect('Quest: a game that still runs says nothing on its page', lastRun({k: 'quest:3', t: 'quest'}) === null);
  put('data/prospero-win/logs/session-6.log', `${line(5, 90, entry)}\n${line(6, 119, 'PW_WINE64 tile exit reason=wine-exit')}`);
  expect('Quest: its page says why it closed', /doesn’t own it/.test(lastRun({k: 'quest:3', t: 'quest'})?.text || ''));
}

// Discord 11-07 ("Maxbytes", Iron Man): PS5 React refuses a request body over 1 MiB.
const longRun = Array.from({length: 30000}, (_, i) => `12:00:${String(i % 60).padStart(2, '0')}.000 vr: frame ${i} "quoted" \\ é`).join('\n');
const big = reportBody({key: 'ps4:CUSA1', problem: 'start'}, {'agent.log': longRun + longRun, 'context.txt': 'app 0.9.10', 'note.txt': 'no voice'});
const sent = JSON.parse(big);
expect('a long log is cut until the body fits 1 MiB', Buffer.byteLength(big, 'utf8') <= BODY_MAX && Buffer.byteLength(big, 'utf8') > BODY_MAX * 0.6);
expect('it keeps the run\'s start and end, and the other logs whole', sent.logs['agent.log'].startsWith('12:00:00.000 vr: frame 0 ') &&
  sent.logs['agent.log'].endsWith(longRun.slice(-40)) && sent.logs['note.txt'] === 'no voice' && sent.logs['context.txt'] === 'app 0.9.10');
expect('a small report goes as it is', reportBody({key: 'x'}, {'a.log': 'hello'}) === JSON.stringify({key: 'x', logs: {'a.log': 'hello'}}));

// Steam online (G3): the host's own log from the game's bottle, and the second process's Wine log only for a game set
// to online (the title keeps one for every game in its library root).
put('data/prospero-win/prefixes/fake79005/drive_c/ghostvr/steam-host.log', 'start: ghostvr-steam-host pid=40\nlogon: signed in\nready: ok');
put('data/prospero-win/helper-wine.log', 'helper: wine started headless');
const offline = collectLogs({k: 'steam:5', t: 'openvr'}).logs || {};
expect('Steam online: the host\'s log from the bottle', offline['steam-host.log']?.includes('ready: ok'));
expect('Steam online: no shared helper Wine log for a game not set to online', !('helper-wine.log' in offline));
put('data/ghostvr/games/FAKE79005/entry.ini', '[game]\nprofile = fake79005\ndir = /data/pcvr/Five\nexe = five.exe\nsteam = online\n');
const online = collectLogs({k: 'steam:5', t: 'openvr'}).logs || {};
expect('Steam online: the helper\'s Wine log goes with a game set to online', online['helper-wine.log']?.includes('wine started headless'));
expect('Steam online: nothing from another bottle', !('steam-host.log' in (collectLogs({k: 'steam:450390', t: 'openvr'}).logs || {})));

// An eboot.bin a report began sending carries on at the app's next start (resumeEboot): from 11-24 players closed
// the app seconds after reporting and most eboots stopped part way (435-477). A copy of the module with a native side.
Object.assign(globalThis.__gvFs, {
  writeFile: (path, text) => put(path, text),
  exists: path => { try { statSync(join(root, path)); return true; } catch { return false; } },
  remove: path => rmSync(join(root, path), {force: true}),
});
const calls = [];
let pollDone = false;
globalThis.__ghostvr = {tail: () => '', call: (name, args) => {
  calls.push([name, JSON.parse(args)]);
  return name === 'eboot.upload.poll' ? JSON.stringify(pollDone ? {done: true} : {done: false, sent: 0, total: 1}) : '{}';
}};
const live = await import(url('reports.mjs') + '?engine');
const pendingPath = 'data/ghostvr/eboot-pending.json';
const pending = {id: 468, title: 'CUSA09760', bytes: 41943040, sha256: 'ab'.repeat(32), url: 'https://x/gvr/v1/eboots/abab/data', token: 't0k', chunk: 2097152};
put(pendingPath, JSON.stringify(pending));
live.resumeEboot();
const start = calls.find(([name]) => name === 'eboot.upload.start')?.[1];
expect('resume: the kept build carries on from 0 with the saved token', start && start.offset === 0 && start.token === 't0k'
  && start.path === '/data/tgovr/eboot/CUSA09760.bin' && start.bytes === 41943040 && live.ebootSendingNow());
pollDone = true;
await new Promise(resolve => setTimeout(resolve, 2300));
expect('resume: once sent, nothing is left to carry on', !globalThis.__gvFs.exists(pendingPath) && !live.ebootSendingNow());
calls.length = 0;
put(pendingPath, JSON.stringify({...pending, sha256: 'cd'.repeat(32)}));
live.resumeEboot();
expect('resume: TGOVR keeps another build of the game now: not sent, forgotten',
  !calls.some(([name]) => name === 'eboot.upload.start') && !globalThis.__gvFs.exists(pendingPath));
put(pendingPath, JSON.stringify({...pending, title: 'CUSA00001'}));
live.resumeEboot();
expect('resume: its copy taken out (TGOVR keeps the newest 4): forgotten', !calls.length && !globalThis.__gvFs.exists(pendingPath));

// A SteamVR Input game's bindings (Vertigo Remastered 504): the manifest OpenComposite read and its Touch binding file
put('mnt/usb0/vrpc/Vertigo/vertigo_Data/StreamingAssets/SteamVR/actions.json', JSON.stringify({default_bindings: [
  {controller_type: 'vive_controller', binding_url: 'bindings_vive.json'}, {controller_type: 'oculus_touch', binding_url: 'bindings_oculus_touch.json'}]}));
put('mnt/usb0/vrpc/Vertigo/vertigo_Data/StreamingAssets/SteamVR/bindings_oculus_touch.json', '{"bindings":{"/actions/default":{"sources":[{"path":"/user/hand/left/input/x"}]}}}');
{
  const said = steamVrBindings("[x] SetActionManifestPath:380\t- Loading manifest file 'Z:" + root + "/mnt/usb0/vrpc/Vertigo/vertigo_Data/StreamingAssets\\SteamVR\\actions.json'");
  expect('SteamVR bindings: the manifest and its Touch file', said?.includes('bindings_oculus_touch.json') && said.includes('/user/hand/left/input/x'));
  expect('SteamVR bindings: none without the OpenComposite line', steamVrBindings('nothing') === null);
}

// Serious Sam VR 516: the game's own Log folder (how Serious Engine read the driver version)
put('data/pcvr/Lab/Log/SamTSE_VR.log', 'Driver version: unknown (required: 30600)');
{
  const lab2 = collectLogs({k: 'steam:450390', t: 'openvr'});
  expect('PC: the game\'s own Log folder', lab2.logs?.['game-log.txt']?.includes('Driver version'));
}

// Time Crisis VR 540/541: no Log folder, its timecris.log beside the program (not our own logs there)
put('data/pcvr/Five/timecris.log', 'OpenXR: XR_KHR_opengl_enable not supported by the runtime');
put('data/pcvr/Five/opencomposite.log', 'ours');
{
  const five = collectLogs({k: 'steam:5', t: 'openvr'});
  expect('PC: a log beside the program, not ours', five.logs?.['game-log.txt']?.includes('XR_KHR_opengl_enable'));
}

// A run longer than the first 1 MB read (xmeus 12-08: "No log to send yet" until prospero-win/logs was deleted): its
// entry line is at the start of its slot, so the slot is read again up to 4 MB. Over 4 MB, app.log says what was seen.
{
  const long = n => Array.from({length: n}, (_, i) => line(10 + i, (1000 + i * 0.05).toFixed(2), `PW_WINE64 memory flexible_free=308224K dmem=${4000000 + i}K runs=${i}`));
  put('data/ghostvr/games/FAKE79009/entry.ini', '[game]\nprofile = fake79009\ndir = /data/pcvr/Long\nexe = long.exe\n');
  put('data/ghostvr/games/FAKE79010/entry.ini', '[game]\nprofile = fake79010\ndir = /data/pcvr/Longer\nexe = longer.exe\n');
  put('data/prospero-win/logs/session-6.log', [line(5, 999, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79009/entry.ini profile=fake79009 dir=/data/pcvr/Long exe=long.exe launcher='),
    ...long(20000), line(99999, 2001, 'gvr: long run ends')].join('\n'));
  globalThis.__gvInstalled['steam:9'] = {tile: 'FAKE79009'};
  const run = collectLogs({k: 'steam:9', t: 'openvr'}).logs?.['session.log'] || '';
  expect('a 1.5 MB run: found from its start', run.includes('tile entry: /data/ghostvr/games/FAKE79009') && run.includes('gvr: long run ends'));
  put('data/prospero-win/logs/session-6.log', [line(5, 999, 'PW_WINE64 tile entry: /data/ghostvr/games/FAKE79010/entry.ini profile=fake79010 dir=/data/pcvr/Longer exe=longer.exe launcher='),
    ...long(60000)].join('\n'));
  globalThis.__gvInstalled['steam:10'] = {tile: 'FAKE79010'};
  globalThis.__gvNotes = [];
  const lost = collectLogs({k: 'steam:10', t: 'openvr'});
  expect('a run over 4 MB: no start to find, app.log says what each slot held',
    lost.missing && globalThis.__gvNotes.some(text => /no run of FAKE79010 .*6: 40\d\d KB \(more than read, no start found\)/.test(text)));
}

// The title's own 1 MB chunks (680: Wine's exception trace filled one, and the report sent a crash from four runs before)
{
  longRuns();
  const sent = n => { globalThis.__gvInstalled[`steam:${n}`] = {tile: `FAKE790${n}`}; return collectLogs({k: `steam:${n}`, t: 'openvr'}); };
  const two = sent(11).logs?.['session.log'] || '';
  expect('a run in two chunks: the newest, from its start to its end', two.includes('pid=244') && /tile entry[\s\S]*first chunk\n[\s\S]*second chunk[\s\S]*the end/.test(two) && !two.includes('older crash'));
  const lost = sent(12).logs?.['session.log'] || '';
  expect('a run whose start is gone: known by its profile', lost.includes('third chunk') && lost.includes('fourth chunk') && lost.includes('profile=fake79012'));
  expect('the long run of a game that had the tile before: not this one\'s', Boolean(sent(13).missing));
}

// VRChat 705 ("eac isnt the issue, different openxr dll so fails"): the tile started Steam's entry launch.exe, a .NET
// program that stopped at "Wine Mono is not installed", and nothing in the report named an OpenXR or OpenVR DLL:
// unity.txt looked for launch_Data, files.txt stops above VRChat_Data/Plugins/x86_64, and context.txt said nothing.
{
  const home = '/data/ghostvr/pc/steam-438100';
  put('data/ghostvr/games/FAKE79031/entry.ini', `[game]\nid = FAKE79031\nprofile = fake79031\nname = VRChat\ndir = ${home}\nexe = launch.exe\nmethod = openvr\nruntime = kit048\n`);
  globalThis.__gvInstalled['steam:438100'] = {tile: 'FAKE79031'};
  for (const name of ['launch.exe', 'VRChat.exe', 'start_protected_game.exe', 'UnityCrashHandler64.exe']) put(`${home.slice(1)}/${name}`, 'MZ');
  put(`${home.slice(1)}/VRChat_Data/app.info`, 'VRChat\nVRChat');
  put(`${home.slice(1)}/VRChat_Data/boot.config`, 'gfx-enable-gfx-jobs=1');
  put(`${home.slice(1)}/VRChat_Data/Plugins/x86_64/openvr_api.dll`, 'oc');
  put(`${home.slice(1)}/VRChat_Data/Plugins/x86_64/openvr_api.dll.ghostvr-orig`, 'valve');
  put(`${home.slice(1)}/VRChat_Data/Plugins/x86_64/steam_api64.dll`, 'emu');
  const entry = line(5, 70, `PW_WINE64 tile entry: /data/ghostvr/games/FAKE79031/entry.ini profile=fake79031 dir=${home} exe=launch.exe launcher=`);
  put('data/prospero-win/logs/session-6.log', [entry, line(6, 71, 'PW_WINE64 process name=launch.exe'),
    line(7, 72, String.raw`WINE 0024:trace:loaddll:build_module Loaded L"Z:\\data\\ghostvr\\pc\\steam-438100\\launch.exe" at 0000000000400000: native`),
    line(8, 73, String.raw`WINE 0024:trace:loaddll:build_module Loaded L"C:\\windows\\system32\\mscoree.dll" at 0000008DFF640000: builtin`),
    line(9, 74, 'WINE 0024:err:mscoree:CLRRuntimeInfo_GetRuntimeHost Wine Mono is not installed'), line(10, 75, 'PW_WINE64 tile exit reason=wine-exit')].join('\n'));
  const net = collectLogs({k: 'steam:438100', t: 'openvr'}).logs || {};
  expect('705: unity.txt from the Unity player beside the launcher, with its plugin DLLs', net['unity.txt']?.includes('the Unity player beside launch.exe: VRChat_Data')
    && net['unity.txt'].includes('Plugins/x86_64/openvr_api.dll 2') && net['unity.txt'].includes('Plugins/x86_64/openvr_api.dll.ghostvr-orig 5'));
  expect('705: context.txt says the run loaded no VR DLL, and which program ran', net['context.txt']?.includes('vr dlls: none loaded in this run (its program: launch.exe)'));
  expect('705: and why it ended', net['context.txt']?.includes('The program is a .NET one'));
  // the same tile on VRChat.exe: the DLLs it loaded, where from, and one it couldn't; VRChat's own dated log
  put('data/ghostvr/games/FAKE79031/entry.ini', `[game]\nid = FAKE79031\nprofile = fake79031\nname = VRChat\ndir = ${home}\nexe = VRChat.exe\nmethod = openvr\nruntime = kit048\n`);
  put('data/prospero-win/logs/session-6.log', [entry.replace('exe=launch.exe', 'exe=VRChat.exe'), line(6, 71, 'PW_WINE64 process name=VRChat.exe'),
    line(7, 72, String.raw`WINE 0024:trace:loaddll:build_module Loaded L"Z:\\data\\ghostvr\\pc\\steam-438100\\VRChat_Data\\Plugins\\x86_64\\openvr_api.dll" at 00006FFFF0000000: native`),
    line(8, 73, String.raw`WINE 0024:trace:loaddll:build_module Loaded L"Z:\\data\\ghostvr\\pc\\steam-438100\\VRChat_Data\\Plugins\\x86_64\\openvr_api.dll" at 00006FFFF0000000: native`),
    line(9, 74, String.raw`WINE 0024:trace:loaddll:build_module Loaded L"C:\\windows\\system32\\wineopenxr.dll" at 00006FFFE0000000: builtin`),
    line(10, 75, String.raw`WINE 0024:warn:module:load_dll Failed to load module L"Z:\\data\\ghostvr\\pc\\steam-438100\\VRChat_Data\\Plugins\\x86_64\\openxr_loader.dll"; status=c0000135`),
    line(11, 76, String.raw`WINE 0024:err:module:import_dll Library EOSSDK-Win64-Shipping.dll (which is needed by L"Z:\\data\\ghostvr\\pc\\steam-438100\\VRChat_Data\\Plugins\\x86_64\\EOSSDKLoader.dll") not found`)].join('\n'));
  put('data/prospero-win/prefixes/fake79031/drive_c/users/prospero/AppData/LocalLow/VRChat/VRChat/output_log_2026-12-20_10-00-00.txt', 'older start');
  put('data/prospero-win/prefixes/fake79031/drive_c/users/prospero/AppData/LocalLow/VRChat/VRChat/output_log_2026-12-21_22-16-00.txt', 'XR: newest start');
  const own = collectLogs({k: 'steam:438100', t: 'openvr'}).logs || {};
  expect('705: the VR DLLs it loaded, each once, with where from', own['context.txt']?.includes('vr dlls loaded: openvr_api.dll (native, VRChat_Data/Plugins/x86_64), wineopenxr.dll (builtin, C:/windows/system32)'));
  expect('705: and those it couldn\'t', own['context.txt']?.includes('vr dlls not loaded: openxr_loader.dll (status c0000135), EOSSDK-Win64-Shipping.dll (needed by EOSSDKLoader.dll, not found)'));
  expect('705: VRChat\'s newest output_log_<date>.txt as Player.log', own['Player.log'] === 'XR: newest start');
  expect('705: unity.txt from its own data folder, no line about a launcher', own['unity.txt']?.includes('Plugins/x86_64/openvr_api.dll') && !own['unity.txt'].includes('beside'));
}

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `reports: ${failed} failed` : 'reports: all passed');
process.exit(failed ? 1 : 0);
