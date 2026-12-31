// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// entry.ini and param.json for each VR class, against COMPAT.md's class defaults.
import {existsSync, readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

// entry.js imports gamedata.json bare, which the app's bundler resolves: give node the same.
const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-entry-'));
const data = readFileSync(join(source, 'gamedata.json'), 'utf8');
const code = readFileSync(join(source, 'entry.js'), 'utf8').replace("import {liveFix} from './fixes.js';", 'const liveFix = () => undefined;')
  .replace("import GAME_DATA from './gamedata.json';", `const GAME_DATA = ${data};`)
  .replace("import RELEASE from './runtimes.json';", "const RELEASE = {current: 'kit020'};");
writeFileSync(join(temp, 'entry.mjs'), code);
const {makeEntry, entryIni, paramJson} = await import(join(temp, 'entry.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const has = (ini, line) => ini.split('\n').includes(line);
const entry = (game, method, exe) => makeEntry(game, {dir: '/data/pcvr/Game', exe, method, tile: 'FAKE79003'});
// the player's own launch arguments go after Ghost VR's (Discord suggestion 1572174627155873842)
{
  const own = makeEntry({k: 'steam:1', n: 'Game', i: {}}, {dir: '/data/pcvr/Game', exe: 'Game.exe', method: 'openvr', tile: 'FAKE79003', args: '-vr', custom_args: '-dx11'});
  const none = makeEntry({k: 'steam:1', n: 'Game', i: {}}, {dir: '/data/pcvr/Game', exe: 'Game.exe', method: 'openvr', tile: 'FAKE79003', custom_args: '-dx11'});
  if (own.args !== '-vr -dx11' || none.args !== '-dx11') { console.log(`FAIL custom args: [${own.args}] [${none.args}]`); process.exitCode = 1; }
  else console.log('ok   the player\'s launch arguments after Ghost VR\'s');
}

const re7 = entry({k: 'steam:418370', n: 'Resident Evil 7 Biohazard', i: {steam: 418370}}, 'refw', 're7.exe');
const ini7 = entryIni(re7);
expect('every game: headless swapchain', has(ini7, 'MESA_VK_WSI_HEADLESS_SWAPCHAIN=true'));
expect('every game: DXVK options from dxvk.conf', has(ini7, 'DXVK_CONFIG_FILE=Z:/data/ghostvr/dxvk.conf'));
expect('the env value is one a profile takes (no ; or backslash)', !/[;\\ ]/.test('DXVK_CONFIG_FILE=Z:/data/ghostvr/dxvk.conf'.split('=').slice(1).join('=')));
expect('REFramework: TAA setting', has(ini7, 're2_fw_config.txt VR_ForceAntiAliasing=false'));
expect('REFramework: first person on (user 11-08)', has(ini7, 're2_fw_config.txt FirstPerson_Enabled=true'));
expect('REFramework: starts at 2000x2040 per eye (RE7 had no memory above)', has(ini7, 'PW_PS5XR_RENDER_CAP=1'));
expect('REFramework: no DXVK_NO_VR', !ini7.includes('DXVK_NO_VR'));
expect('REFramework: dinput8 override', ini7.includes('dinput8=n,b'));
expect('RE7 keeps its prefix and saves', has(ini7, 'profile = re7'));
expect('RE7 add-on is data', has(ini7, 'kit = re7-reloaded') && has(ini7, 'mark = reframework/autorun/re7_vr_reload.lua'));
// Report 364: RE7 VR Reloaded is made for the current build and the nightly; on the stable release's TDB49 build its
// hooks crashed the game, so a legacy install has no [addon] (the shell then takes its files out)
const re7legacy = makeEntry({k: 'steam:418370', n: 'Resident Evil 7 Biohazard', i: {steam: 418370}},
  {dir: '/mnt/usb1/RE7', exe: 're7.exe', method: 'refw', tile: 'FAKE79000', version: 'v1.5.9.1 RE7_TDB49.zip'});
expect('RE7 on REFramework\'s TDB49 build: no add-on (364)', !entryIni(re7legacy).includes('[addon]') && re7legacy.addon === null);
const re7nightly = makeEntry({k: 'steam:418370', n: 'Resident Evil 7 Biohazard', i: {steam: 418370}},
  {dir: '/mnt/usb1/RE7', exe: 're7.exe', method: 'refw', tile: 'FAKE79000', version: 'nightly-01143'});
expect('RE7 on the nightly keeps its add-on', has(entryIni(re7nightly), 'kit = re7-reloaded'));
expect('REFramework: movies override (class)', ini7.includes('mfreadwrite=n'));
const newest = 'kit020'; // the stand-in for runtimes.json above
// Requiem has no per-game data: everything it needs comes from the class
const re9 = entryIni(entry({k: 'steam:3764200', n: 'Resident Evil Requiem', i: {steam: 3764200}}, 'refw', 're9.exe'));
expect('Requiem: class only', re9.includes('dinput8=n,b;mfreadwrite=n') && has(re9, `runtime = ${newest}`) &&
  has(re9, 're2_fw_config.txt VR_ForceAntiAliasing=false') && has(re9, 'profile = fake79003'));
expect('Requiem: the size cap comes from the class too', has(re9, 'PW_PS5XR_RENDER_CAP=1'));
expect('RE7 DLC prefix', has(ini7, 'dlc_prefix = re_dlc_stm_'));
expect('REFramework games are on the newest runtime (12-28)', has(ini7, `runtime = ${newest}`));

// 742 Devil May Cry 5: REFramework gives it no motion controls, so the gamepad is all it has, and it reads XInput only
// after it found a DirectInput controller. The kits after pw020 have that device (Wine's gamepad driver).
expect('Devil May Cry 5: the newest runtime, which has a gamepad device (742)',
  has(entryIni(entry({k: 'steam:601150', n: 'Devil May Cry 5', i: {steam: 601150}}, 'refw', 'DevilMayCry5.exe')), `runtime = ${newest}`));

const hla = entry({k: 'steam:546560', n: 'Half-Life: Alyx', i: {steam: 546560}}, 'openvr', 'game/bin/win64/hlvr.exe');
const iniH = entryIni(hla);
expect('OpenComposite: DXVK_NO_VR', has(iniH, 'DXVK_NO_VR=1'));
expect('OpenComposite: override', iniH.includes('openvr_api=n'));
expect('HL:A options are data', iniH.includes('args = -vr -novid'));
expect('HL:A Steam folder', has(iniH, 'steam_dir = game/bin/win64'));
expect('HL:A on the current runtime', has(iniH, 'runtime = kit020'));
// Source 2 joins its own server over a Steam socket pair: the emulator keeps its networking for HL:A only
expect('HL:A Steam emulator networking', has(iniH, 'steam_net = on'));

const plain = entry({k: 'steam:450390', n: 'The Lab\nInjected = x', i: {steam: 450390}}, 'openvr', 'TheLab.exe');
const iniP = entryIni(plain);
expect('a new game gets its own prefix', has(iniP, 'profile = fake79003'));
expect('no line breaks reach the file', !iniP.includes('\nInjected'));
expect('no add-on section', !iniP.includes('[addon]'));
expect('other games keep the emulator offline', !iniP.includes('steam_net'));
expect('xr class has no OpenComposite env', !entryIni(entry({k: 'x', n: 'X', i: {}}, 'openxr', 'x.exe')).includes('DXVK_NO_VR'));
const iniR = entryIni(entry({k: 'steam:1245620', n: 'ELDEN RING', i: {steam: 1245620}}, 'realvr', 'Game/eldenring.exe'));
expect('R.E.A.L. VR: its OpenVR to OpenComposite', has(iniR, 'DXVK_NO_VR=1') && iniR.includes('openvr_api=n'));
expect('R.E.A.L. VR: its dxgi.dll loads (dxgi=n)', iniR.includes('dxgi=n'));
expect('uevr loader override', entryIni(entry({k: 'x', n: 'X', i: {}}, 'uevr', 'x.exe')).includes('version=n,b'));

const param = JSON.parse(paramJson({n: 'Half-Life: Alyx'}, 'FAKE79003'));
expect('param title', param.titleId === 'FAKE79003' && param.conceptId === '79003');
expect('param PS VR2 attributes', param.attribute === 0x62000000 && param.attribute3 === 0x4080c40);
expect('param content id shape', /^UP9000-FAKE79003_00-[0-9A-Z]{16}$/.test(param.contentId));
expect('param name', param.localizedParameters['en-US'].titleName === 'Half-Life: Alyx');

// A community mod: its recipe's overrides and arguments come with the install record.
const modEntry = makeEntry({k: 'steam:681280', n: 'Descenders', i: {steam: 681280}},
  {dir: '/data/pcvr/Descenders', exe: 'Descenders.exe', method: 'mod', tile: 'FAKE79004', overrides: 'winhttp=n,b', args: '-vrmode OpenVR'});
expect('mod: OpenComposite and the recipe overrides', modEntry.overrides.endsWith(';openvr_api=n;winhttp=n,b'));
expect('mod: recipe arguments', modEntry.args === '-vrmode OpenVR' && entryIni(modEntry).includes('method = mod'));
// A Quest game: Venture from the shared runtime folder, the game's folder (spaces and all) in its arguments.
const quest = makeEntry({k: 'quest:open-brush', n: 'Open Brush', i: {steam: 1634870}},
  {dir: '/mnt/ext1/Quest Games/Open Brush', exe: 'OpenBrush_Quest_2.32.0.apk', method: 'quest', tile: 'FAKE79005'},
  '/data/ghostvr/runtime');
const questIni = entryIni(quest);
expect('quest: Venture from its runtime folder', quest.dir === '/data/ghostvr/runtime/venture-0341' &&
  quest.exe === 'venture-runtime.exe');
expect('quest: worker, game folder and log', quest.args ===
  '--runtime-worker --game "Z:\\mnt\\ext1\\Quest Games\\Open Brush" --log "Z:\\mnt\\ext1\\Quest Games\\Open Brush\\venture.log"');
expect('quest: no Steam emulator', quest.steam_appid === '' && has(questIni, 'steam_appid = '));
expect('quest: on the default Wine', quest.runtime === 'kit012' && has(questIni, 'method = quest'));
const nested = makeEntry({k: 'quest:x', n: 'X', i: {}}, {dir: '/data/q', exe: 'com.x/base.apk', method: 'quest', tile: 'FAKE79006'});
expect('quest: an APK in a subfolder is the game folder', nested.args.startsWith('--runtime-worker --game "Z:\\data\\q\\com.x"'));
// RE2 313 / RE3 314: the program a level down started in the folder above (re2_config.ini written there, no sound, no
// camera): an RE Engine tile names the program's own folder, gbe_fork beside it; other methods keep the top folder.
const deep = makeEntry({k: 'steam:883710', n: 'Resident Evil 2', i: {steam: 883710}},
  {dir: '/mnt/usb0/pcvr/RE2', exe: 'RESIDENT EVIL 2 DX12/re2.exe', steam_dir: 'RESIDENT EVIL 2 DX12', method: 'refw', tile: 'FAKE79004'});
expect('RE Engine a level down: dir is the program\'s folder', deep.dir === '/mnt/usb0/pcvr/RE2/RESIDENT EVIL 2 DX12' && deep.exe === 're2.exe' && deep.steam_dir === '');
const top = makeEntry({k: 'steam:883710', n: 'Resident Evil 2', i: {steam: 883710}},
  {dir: '/data/ghostvr/pc/steam-883710/RESIDENT EVIL 2 DX12', exe: 're2.exe', steam_dir: '', method: 'refw', tile: 'FAKE79000'});
expect('RE Engine at the top: as before', top.dir === '/data/ghostvr/pc/steam-883710/RESIDENT EVIL 2 DX12' && top.exe === 're2.exe');
const hlaDeep = makeEntry({k: 'steam:546560', n: 'Half-Life: Alyx', i: {steam: 546560}},
  {dir: '/data/pcvr/HLA', exe: 'game/bin/win64/hlvr.exe', steam_dir: 'game/bin/win64', method: 'openvr', tile: 'FAKE79001'});
expect('other methods keep the top folder (HL:A)', hlaDeep.dir === '/data/pcvr/HLA' && hlaDeep.exe === 'game/bin/win64/hlvr.exe');
const outside = makeEntry({k: 'steam:952060', n: 'Resident Evil 3', i: {steam: 952060}},
  {dir: '/mnt/usb0/pcvr/RE3', exe: 'Resident Evil 3/re3.exe', steam_dir: 'other', method: 'refw', tile: 'FAKE79005'});
expect('gbe_fork outside the program\'s folder: the top folder stays', outside.dir === '/mnt/usb0/pcvr/RE3');
// Titanfall 2 (Ghost-VR issue 27): EA's copy has no Steam DLL, its folder and language go in the registry, the overrides of both
const fall = (found, dir = '/data/playden-games/ea-1039093') => entryIni(makeEntry({k: 'steam:1237970', n: 'Titanfall 2', i: {steam: 1237970}},
  {dir, exe: 'Titanfall2.exe', method: 'mod', tile: 'FAKE79006', args: '-northstar', overrides: 'wsock32=n,b', publisher_overrides: 'wintrust=n,b', ...found}));
const ea = fall({locale: 'fr_FR'});
expect('EA copy: no Steam emulator', has(ea, 'steam_appid = '));
expect('Steam copy: Steam emulator', has(fall({steam_dir: 'bin/x64_retail'}), 'steam_appid = 1237970'));
expect('both overrides', /^overrides = .*wsock32=n,b;.*wintrust=n,b/m.test(ea));
expect('registry: the folder as EA writes it', has(ea, 'HKLM\\Software\\Respawn\\Titanfall2\\Install Dir = Z:\\data\\playden-games\\ea-1039093\\') && has(ea, 'HKCU\\Environment\\TF2VR_OPENXR = 1'));
expect('registry: the language, or no line', has(ea, 'HKLM\\Software\\Respawn\\Titanfall2\\Locale = fr_FR') && !fall({}).includes('Locale'));
expect('no registry for other games', !ini7.includes('[registry]'));
expect('within the shell\'s limits', ea.split('\n').every(line => line.length < 512) && /^overrides = (.*)$/m.exec(ea)[1].length < 256 && /^args = (.*)$/m.exec(ea)[1].length < 500);
console.log(failed ? `${failed} failed` : 'entry: all passed');
process.exit(failed ? 1 : 0);
