// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Where a Nexus download's files go (app/ghost-vr/src/data/nexuslayout.js): made-up archives in the shapes mod makers use, in a
// game of each kind. Every line is [what it shows, game, paths, what should come out].
import {cleanPaths, fomodDefaults, fomodPlan, overrideOf, planFiles} from '../../app/ghost-vr/src/data/nexuslayout.js';
import {readFileSync} from 'node:fs';

let failed = 0, passed = 0;
const expect = (name, ok, seen) => { if (ok) passed += 1; else { failed += 1; console.log(`FAIL ${name}: ${JSON.stringify(seen)?.slice(0, 700)}`); } };
const unity = (data, more = {}) => ({home: '', data, project: null, dirs: [data, `${data}/Managed`, `${data}/StreamingAssets`], ...more});
const unreal = (project, dirs = []) => ({home: `${project}/Binaries/Win64`, data: null, project, dirs: [project, `${project}/Content`, `${project}/Content/Paks`, `${project}/Binaries`, `${project}/Binaries/Win64`, 'Engine', ...dirs]});
const GAMES = {
  blade: [unity('BladeAndSorcery_Data'), {mark: '^manifest\\.json$', to: '{data}/StreamingAssets/Mods'}],
  unity: [unity('Game_Data'), {}], il2cpp: [unity('Game_Data', {il2cpp: true}), {}], melonready: [unity('Game_Data', {il2cpp: true, dirs: ['Game_Data', 'MelonLoader/Il2CppAssemblies']}), {}],
  umm: [unity('Game_Data', {umm: true}), {umm: 'Game'}], unreal: [unreal('Zed', ['Zed/Content/Movies']), {}], uevr: [{...unreal('Zed'), uevr: true}, {vr: true}],
  re: [{home: '', data: null, project: null, dirs: ['dinput8.dll', 'reframework']}, {vr: true, kind: 're'}],
  skyrim: [{home: '', data: null, project: null, dirs: ['Data', 'Data/Meshes']}, {kind: 'bethesda'}],
  nms: [{home: 'Binaries', data: null, project: null, dirs: ['GAMEDATA', 'Binaries']}, {kind: 'nms'}],
  payday: [{home: '', data: null, project: null, dirs: ['assets']}, {kind: 'payday'}], payday_blt: [{home: '', data: null, project: null, dirs: ['assets', 'mods', 'mods/base']}, {kind: 'payday'}],
  alyx: [{home: 'game/bin/win64', data: null, project: null, dirs: ['game', 'game/bin', 'game/hlvr', 'game/hlvr/scripts', 'game/hlvr/cfg', 'game/hlvr/cfg/skill.cfg']}, {bases: ['game/hlvr', 'game/hlvr/cfg']}],
  trains: [unity('RollingLine_Data'), {kind: 'folders', to: 'Mods'}], cars: [{home: '', data: null, project: null, dirs: ['content', 'content/cars', 'apps', 'system']}, {mark: '^collider\\.kn5$', to: 'content/cars', bases: ['content']}],
  notstarted: [unity('BONELAB_Data'), {mark: '^pallet\\.json$', to: '{locallow}/Stress Level Zero/BONELAB/Mods'}],
};
function plan(kind, paths, words = null, name = 'A Mod 1.2') {
  const [facts, rule] = GAMES[kind];
  const set = new Set(facts.dirs.map(one => one.toLowerCase()));
  return planFiles({paths, name, rule, facts: {...facts, words, has: path => path === '' || set.has(path.toLowerCase()), spelled: path => facts.dirs.find(one => one.toLowerCase() === path.toLowerCase()) || path,
    place: text => (text.startsWith('{locallow}') ? null : text.replace('{data}', facts.data))}});
}
const to = (kind, paths, words) => { const made = plan(kind, paths, words); return made.files ? made.files.map(file => file.to).sort() : made; };
const goes = (name, kind, paths, want, words) => { const got = to(kind, paths, words); expect(name, JSON.stringify(got) === JSON.stringify([...want].sort()), got); };
const refuses = (name, kind, paths, why, words) => { const got = plan(kind, paths, words); expect(name, why.test(got.refuse || ''), got); };

goes('a folder a mod', 'blade', ['Sword/manifest.json', 'Sword/a/b.bundle'], ['BladeAndSorcery_Data/StreamingAssets/Mods/Sword/manifest.json', 'BladeAndSorcery_Data/StreamingAssets/Mods/Sword/a/b.bundle']);
goes('one with the game’s own path around it', 'blade', ['StreamingAssets\\Mods\\Sword\\manifest.json'], ['BladeAndSorcery_Data/StreamingAssets/Mods/Sword/manifest.json']);
goes('one with no folder gets its name', 'blade', ['manifest.json', 'x.json'], ['BladeAndSorcery_Data/StreamingAssets/Mods/A Mod 1.2/manifest.json', 'BladeAndSorcery_Data/StreamingAssets/Mods/A Mod 1.2/x.json']);
refuses('a mod folder that isn’t there before the first start', 'notstarted', ['A/pallet.json'], /Start the game once/);
goes('a BepInEx tree', 'unity', ['BepInEx/plugins/A/A.dll', 'README.md'], ['BepInEx/plugins/A/A.dll']);
expect('it needs the loader', plan('unity', ['BepInEx/plugins/A/A.dll']).loader === 'bepinex');
expect('one with BepInEx in doesn’t', plan('unity', ['BepInEx/core/BepInEx.dll', 'BepInEx/plugins/A.dll', 'winhttp.dll']).loader === undefined && plan('unity', ['BepInEx/core/BepInEx.dll', 'winhttp.dll']).overrides[0] === 'winhttp=n,b');
goes('a plugins folder', 'unity', ['plugins/A/A.dll'], ['BepInEx/plugins/A/A.dll']);
expect('a lone library is told by what it names', plan('unity', ['A.dll']).unsure === true);
goes('a BepInEx one', 'unity', ['A.dll'], ['BepInEx/plugins/A Mod 1.2/A.dll'], ['BepInEx']);
goes('a MelonLoader one', 'unity', ['A.dll'], ['Mods/A.dll'], ['MelonLoader']);
goes('MelonLoader folders', 'unity', ['Mods/A.dll', 'UserData/a.cfg', 'UserLibs/b.dll'], ['Mods/A.dll', 'UserData/a.cfg', 'UserLibs/b.dll']);
refuses('MelonLoader in a C++ game, which needs a PC once', 'il2cpp', ['Mods/A.dll'], /Copy the game’s MelonLoader folder/);
goes('with that folder it goes in', 'melonready', ['Mods/A.dll'], ['Mods/A.dll']);
refuses('a library that names no loader', 'unity', ['A.dll'], /can’t tell/, []);
goes('a Unity Mod Manager mod', 'umm', ['W/Info.json', 'W/W.dll'], ['Mods/W/Info.json', 'Mods/W/W.dll']);
goes('paks', 'unreal', ['Better_P.pak', 'Better_P.ucas', 'Better_P.utoc', 'Read me.txt'], ['pak', 'ucas', 'utoc'].map(kind => `Zed/Content/Paks/~mods/Better_P.${kind}`));
goes('a blueprint mod', 'unreal', ['Zed/Content/Paks/LogicMods/B.pak'], ['Zed/Content/Paks/LogicMods/B.pak']);
expect('versions to pick from', JSON.stringify(plan('unreal', ['Big/Size50_P.pak', 'Bigger/Size75_P.pak']).choose?.map(one => one.name)) === '["Big","Bigger"]', plan('unreal', ['Big/Size50_P.pak', 'Bigger/Size75_P.pak']));
goes('a UE4SS script', 'unreal', ['Hands/Scripts/main.lua'], ['Zed/Binaries/Win64/ue4ss/Mods/Hands/Scripts/main.lua', 'Zed/Binaries/Win64/ue4ss/Mods/Hands/enabled.txt']);
goes('a movie in the game’s own folder', 'unreal', ['Content/Movies/intro.mp4', 'Content/Movies/b.bk2'], ['Zed/Content/Movies/intro.mp4', 'Zed/Content/Movies/b.bk2']);
goes('a UEVR profile', 'uevr', ['Zed-Win64-Shipping/config.txt', 'Zed-Win64-Shipping/scripts/a.lua'], ['config.txt', 'scripts/a.lua']);
expect('is told apart from the game’s files', plan('uevr', ['config.txt', 'cameras.txt']).uevr === true && !plan('uevr', ['x_P.pak']).uevr);
goes('an RE Engine mod', 're', ['M/natives/stm/a.mesh', 'M/reframework/autorun/a.lua', 'M/modinfo.ini', 'M/dinput8.dll'], ['natives/stm/a.mesh', 'reframework/autorun/a.lua']);
expect('switches REFramework’s loose files on', plan('re', ['natives/a']).settings?.[0] === 're2_fw_config.txt LooseFileLoader_Enabled=true' && !plan('re', ['reframework/autorun/a.lua']).settings);
goes('a loose script', 're', ['a.lua', 'readme.txt'], ['reframework/autorun/a.lua']);
goes('a Data folder', 'skyrim', ['Data/a.esp', 'Data/meshes/x.nif', 'sksevr_1_4_15.dll'], ['Data/a.esp', 'Data/meshes/x.nif', 'sksevr_1_4_15.dll']);
goes('what belongs in it, in a folder of its own', 'skyrim', ['Mod/meshes/x.nif', 'Mod/a.esp', 'Mod/readme.txt'], ['Data/meshes/x.nif', 'Data/a.esp']);
expect('its plugins are named', JSON.stringify(plan('skyrim', ['a.esp', 'textures/x.dds']).plugins) === '["a.esp"]');
expect('an install script is asked for', plan('skyrim', ['x/fomod/ModuleConfig.xml', 'x/a.esp']).fomod === 'x/fomod/ModuleConfig.xml');
goes('No Man’s Sky, without its texts', 'nms', ['Better/METADATA/a.exml', 'Better/note.txt'], ['GAMEDATA/MODS/Better/METADATA/a.exml']);
refuses('its old .pak mods', 'nms', ['_a.pak'], /older No Man’s Sky/);
goes('PAYDAY 2 assets', 'payday', ['Guns/units/a.texture'], ['assets/mod_overrides/Guns/units/a.texture']);
refuses('its Lua mods without SuperBLT', 'payday', ['Hud/mod.txt', 'Hud/a.lua'], /SuperBLT/);
goes('and with it', 'payday_blt', ['Hud/mod.txt', 'Hud/a.lua'], ['mods/Hud/mod.txt', 'mods/Hud/a.lua']);
goes('a settings file in place of the game’s', 'alyx', ['skill.cfg'], ['game/hlvr/cfg/skill.cfg']);
goes('Half-Life: Alyx scripts', 'alyx', ['Mod/scripts/vscripts/a.lua'], ['game/hlvr/scripts/vscripts/a.lua']);
goes('a car', 'cars', ['cars/fast/collider.kn5', 'cars/fast/data.acd'], ['content/cars/fast/collider.kn5', 'content/cars/fast/data.acd']);
goes('trains in folders', 'trains', ['Engine 9/a.png', 'Engine 9/b.obj'], ['Mods/Engine 9/a.png', 'Mods/Engine 9/b.obj']);

refuses('a PC program', 'unity', ['Editor.exe', 'readme.txt'], /Windows program/);
refuses('a save', 'unity', ['slot1.sav'], /save file/);
refuses('a Cheat Engine table', 'unity', ['ammo.ct'], /Cheat Engine/);
refuses('a ReShade preset', 'unreal', ['ReShade.ini', 'dxgi.dll', 'reshade-shaders/a.fx'], /ReShade/);
refuses('only words', 'unity', ['a.txt', 'b.png'], /only texts and pictures/);
refuses('nothing', 'unity', [], /empty/);
refuses('what fits nowhere', 'unreal', ['mystery/thing.dat'], /can’t tell/);

// nothing gets out of the game, over Ghost VR's own parts, or in as a program
const ways = ['../../a.dll', 'x/../../a.dll', '/etc/a.dll', 'C:\\a.dll', 'BepInEx/plugins/../../../a.dll', '..\\a.dll', 'BepInEx/plugins/ok.dll'];
goes('a path that leaves the game is left out', 'unity', ways, ['BepInEx/plugins/ok.dll']);
expect('whatever its slashes', JSON.stringify(cleanPaths(['a\\b.txt', './c', 'd/', '__MACOSX/x', '.git/config'])) === '["a/b.txt","c"]', cleanPaths(['a\\b.txt', './c', 'd/', '__MACOSX/x', '.git/config']));
for (const kind of Object.keys(GAMES)) {
  for (const list of [ways, ['openvr_api.dll', 'openxr_loader.dll', 'run.exe', 'setup.bat', 'BepInEx/plugins/a.dll', 'reframework/autorun/a.lua', 'Data/a.esp', 'A_P.pak', 'M/manifest.json', 'M/openvr_api.dll']]) {
    const bad = (plan(kind, list, ['BepInEx']).files || []).filter(file => /(^|\/)\.\.(\/|$)|^\/|\.(exe|bat)$|openvr_api|openxr_loader/i.test(file.to));
    expect(`${kind} takes none of them`, !bad.length, bad);
  }
}
expect('a Windows DLL’s stand-in is told to Wine', overrideOf('a/WINHTTP.dll') === 'winhttp=n,b' && overrideOf('a/other.dll') === null);

// the script Bethesda mods bring
const xml = `<config><!-- <file source="no" destination="no"/> --><requiredInstallFiles><folder source="core" destination=""/></requiredInstallFiles><installSteps>
<installStep name="1"><optionalFileGroups><group name="a" type="SelectExactlyOne"><plugins><plugin name="One"><conditionFlags><flag name="f">1</flag></conditionFlags><files><file source="one.esp" destination="pick.esp" priority="1"/></files><typeDescriptor><type name="Optional"/></typeDescriptor></plugin>
<plugin name="Two"><files><file source="two.esp" destination="pick.esp"/></files><typeDescriptor><type name="Optional"/></typeDescriptor></plugin></plugins></group>
<group name="b" type="SelectAny"><plugins><plugin name="Extra"><files><file source="extra.esp"/></files><typeDescriptor><type name="Optional"/></typeDescriptor></plugin><plugin name="Good"><files><file source="good.esp"/></files><typeDescriptor><type name="Recommended"/></typeDescriptor></plugin></plugins></group></optionalFileGroups></installStep>
<installStep name="2"><visible><flagDependency flag="f" value="2"/></visible><optionalFileGroups><group name="c" type="SelectAll"><plugins><plugin name="Never"><files><file source="never.esp"/></files></plugin></plugins></group></optionalFileGroups></installStep></installSteps>
<conditionalFileInstalls><patterns><pattern><dependencies operator="And"><flagDependency flag="f" value="1"/></dependencies><files><file source="then.esp" destination="then.esp"/></files></pattern></patterns></conditionalFileInstalls></config>`;
expect('its maker’s own choices are taken', JSON.stringify(fomodDefaults(xml).picked) === '["One","Good"]', fomodDefaults(xml));
const made = fomodPlan(['M/fomod/ModuleConfig.xml', 'M/Core/meshes/a.nif', 'M/one.esp', 'M/two.esp', 'M/extra.esp', 'M/good.esp', 'M/never.esp', 'M/then.esp', 'M/no'], 'M/fomod/ModuleConfig.xml', xml);
expect('and only their files go in', JSON.stringify(made.files?.map(file => file.to).sort()) === '["Data/good.esp","Data/meshes/a.nif","Data/pick.esp","Data/then.esp"]' && made.files.find(file => file.to === 'Data/pick.esp').from === 'M/one.esp', made);

// the games' lines: each rule is one the planner knows, each pattern one it can read
const list = JSON.parse(readFileSync(new URL('../../app/ghost-vr/src/data/nexusgames.json', import.meta.url)));
const odd = Object.entries(list).filter(([key, rule]) => !/^steam:\d+$/.test(key) || !/^[A-Za-z0-9]+$/.test(rule.domain) || !(rule.gid > 0) || (rule.mark && !new RegExp(rule.mark)) || (rule.mark && !rule.to)
  || Object.keys(rule).some(name => !['domain', 'gid', 'vr', 'tags', 'kind', 'mark', 'to', 'bases', 'umm', 'loose', 'why'].includes(name)));
expect(`the ${Object.keys(list).length} games of the list`, !odd.length, odd);

console.log(failed ? `${failed} failed, ${passed} passed` : `ok  nexus layout: ${passed} passed`);
process.exit(failed ? 1 : 0);
