// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Graphics settings in the app (app/ghost-vr/src/data/graphics.js) on node's file system: its table is
// core/engine_gfx.h's, a UEVR game gets them as console commands after our own block, an Unreal game with VR of its own
// in its Engine.ini with everything else there as it was, and both go out again without a trace.
import {execFileSync} from 'node:child_process';
import {existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, unlinkSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';

const root = join(dirname(fileURLToPath(import.meta.url)), '../..'), source = join(root, 'app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-graphics-')), games = `${temp}/data/games`;
let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
const text = path => readFileSync(path, 'utf8');
const put = (path, body) => { mkdirSync(dirname(path), {recursive: true}); writeFileSync(path, body); };
const wrote = [];
globalThis.__gv = {
  FileSystem: {exists: existsSync, readFile: text, writeFile: (p, t) => { wrote.push(p); writeFileSync(p, t); }, remove: p => unlinkSync(p), mkdir: p => mkdirSync(p, {recursive: true})},
  DATA_DIR: `${temp}/data`, GAMES: games, note() {}, ASTRO_ID: 'CUSA12392',
  windowsDir: (title, name) => (existsSync(`${temp}/prefix/${title}`) ? `${temp}/prefix/${title}/${name}` : null),
  writeUevrScripts: title => globalThis.__gv.script(title),
  lastRunFacts: title => globalThis.__gv.run?.[title] || null,
  RAN_OUT: new Function(`return ${/export const RAN_OUT = (.*);/.exec(text(join(source, 'reports.js')))[1]}`)(),
};
const module = (name, swap) => writeFileSync(join(temp, `${name}.mjs`), swap.reduce((body, [from, to]) => body.replace(from, to), text(join(source, `${name}.js`))));
const fs = [/import \{FileSystem\} from '@ps5-react\/core';/, 'const {FileSystem} = globalThis.__gv;'], console_ = ["import {ON_CONSOLE} from './console.js';", 'const ON_CONSOLE = true;'];
const from = file => [new RegExp(`import \\{(.*?)\\} from '\\./${file}\\.js';`), 'const {$1} = globalThis.__gv;'];
module('vrset', [fs, console_, from('state')]);
writeFileSync(join(temp, 'uevr.mjs'), text(join(source, 'uevr.js')).replace(/^import .*$/gm, '').replace(/export function uevrPack[\s\S]*?\n}\n/, '').replace(/^export const uevrPicked.*$/m, ''));
module('graphics', [fs, console_, from('state'), from('tiles'), from('titlesettings'), from('reports'), ["'./uevr.js'", "'./uevr.mjs'"], ["'./vrset.js'", "'./vrset.mjs'"]]);
const g = await import(join(temp, 'graphics.mjs')), m = await import(join(temp, 'vrset.mjs')), u = await import(join(temp, 'uevr.mjs'));

// the table, as the C compiler reads core/engine_gfx.h
{
  const cli = join(temp, 'gfx_cli');
  writeFileSync(`${cli}.c`, `#include <stdio.h>
#include "vrset.h"
#include "engine_gfx.h"
int main(void) {
#define X(id, how, name, a, b, c, d, e) { const float v[] = {a, b, c, d, e}; const int h = (how) & ~(GX_EARLY | GX_ONCE); \\
  printf("%s %s %s", vrset_defs[VRSET_##id].key, h == GX_SET ? "set" : h == GX_TIMES ? "times" : h == GX_OVER ? "over" : "minutes", name); \\
  const int n = h == GX_SET ? VRSET_N : 0; for (int i = 0; i < 5 && n; i++) printf(v[i] == GX_KEEP ? " -" : " %g", (double)v[i]); printf("\\n"); }
  GX_UNREAL_TABLE(X)
#undef X
  for (int i = 0; i < VRSET_N; i++) if (vrset_defs[i].page == VRP_GRAPHICS || vrset_defs[i].page == VRP_APP)
    printf("in %s %d %d\\n", vrset_defs[i].key, gx_in(GX_UNREAL, i), gx_in(GX_UNITY, i));
}`);
  execFileSync('cc', ['-std=gnu11', '-O1', '-w', `-I${join(root, 'core')}`, '-o', cli, `${cli}.c`, '-lm'], {stdio: 'inherit'});
  const out = execFileSync(cli, {encoding: 'utf8'}).trimEnd().split('\n'), rows = out.filter(line => !line.startsWith('in '));
  const ours = g.UNREAL.map(([key, how, name, set]) => {
    const n = m.vrRow(key).choices.length - 1;   // the choices after "as it is"
    return [key, how, name, ...(set ? Array.from({length: n}, (_, i) => set[i] ?? null).map(v => (v === null ? '-' : String(v))) : [])].join(' ');
  });
  // a setting with fewer choices than the table is wide: the rest of its row says nothing
  const theirs = rows.map(line => { const part = line.split(' '), n = m.vrRow(part[0]).choices.length - 1; return part[1] === 'set' ? part.slice(0, 3 + n).join(' ') : line; });
  const off = theirs.filter((line, i) => line !== ours[i]);
  off.slice(0, 5).forEach((line, i) => console.log(`     ${line}\n     ${ours[theirs.indexOf(line)]}`));
  expect(`core/engine_gfx.h's ${rows.length} console variables with the same values`, rows.length > 25 && rows.length === ours.length && !off.length);
  const keys = m.vrKeys(m.GRAPHICS_GROUPS), has = engine => keys.filter(key => !g.graphicsWithout(engine).includes(key));
  const inC = which => out.filter(line => line.startsWith('in ')).map(line => line.split(' ')).filter(p => keys.includes(p[1]) && p[which] === '1').map(p => p[1]).sort();
  expect('what Unreal has and what Unity has are the same as there', same(has('unreal').sort(), inC(2)) && same(has('unity').sort(), inC(3)));
  expect('a game not started yet shows them all', g.graphicsWithout(null).length === 0);
}

// a PS4 game's engine, as the payload wrote it
put(`${temp}/ps4/data/tgovr/titles/CUSA04179/engine.txt`, 'unreal\n');
put(`${temp}/ps4/data/tgovr/titles/CUSA00001/engine.txt`, 'something\n');
expect('engine.txt', g.engineOf('CUSA04179', `${temp}/ps4`) === 'unreal' && g.engineOf('CUSA00002', `${temp}/ps4`) === null && g.engineOf('CUSA00001', `${temp}/ps4`) === null
  && g.engineOf('CUSA12392', `${temp}/ps4`) === 'other' && g.engineOf(null) === 'other');

// the lines
const d = m.vrDefaults();
expect('nothing set: no lines', same(g.unrealLines(d), []));
expect('values, times, over and minutes', same(g.unrealLines({...d, shadows: 2, detail: 0.8, cleanup: 5, reflections: 1, lumen: 1}), [
  'r.ShadowQuality 2', 'r.Shadow.MaxResolution 512', 'r.Shadow.MaxCSMResolution 512', 'r.Shadow.CSM.MaxCascades 1', 'r.Shadow.RadiusThreshold 0.06', 'r.SSR.Quality 0',
  'r.DynamicGlobalIlluminationMethod 0', 'r.ReflectionMethod 2', 'r.ViewDistanceScale 0.8', 'foliage.LODDistanceScale 0.8', 'r.StaticMeshLODDistanceScale 1.25', 'gc.TimeBetweenPurgingPendingKillObjects 300']));
expect('what only PS4 has stays out of a PC game', same(g.unrealLines({...d, filtering: 3, drawn: 0.7}), []));
expect('every choice of every PC setting gives lines that name a variable and a number', m.vrKeys(m.GRAPHICS_GROUPS).filter(key => m.vrHas(key, 2)).every(key => m.vrRow(key).choices.slice(1)
  .every(([v]) => { const lines = g.unrealLines({...d, [key]: v}); return lines.length > 0 && lines.every(line => /^[\w.]+ -?\d+(\.\d+)?$/.test(line)); })));
expect('the page’s words', g.graphicsWords(d, 2) === '' && g.graphicsWords({...d, ...m.GRAPHICS_PRESETS[1][1]}, 2) === 'faster' && g.graphicsWords({...d, ...m.GRAPHICS_PRESETS[1][1], lumen: 1}, 2) === '9 set'
  && g.graphicsWords({...d, shadows: 3}, 1, g.graphicsWithout('unity')) === '1 set' && g.graphicsWords({...d, bloom: 1}, 1, g.graphicsWithout('unity')) === '');

// a UEVR game: after our block's own lines, inside it
{
  const theirs = 'r.Profile 1\n', lines = ['r.ShadowQuality 0'], top = u.withTopSettings(theirs, '', false, lines);
  expect('after the highest settings, before the profile’s own', top.indexOf('r.ShadowQuality 0') > top.indexOf('sg.ShadowQuality 3') && top.indexOf('r.ShadowQuality 0') < top.indexOf('r.Profile 1'));
  const alone = u.withTopSettings(top, '', true, lines, true);
  expect('"set in the game": only them', alone.includes('r.ShadowQuality 0') && !alone.includes('sg.') && alone.endsWith(theirs) && u.withoutTopSettings(alone) === u.withoutTopSettings(theirs));
  const t = 'FAKE79001', ini = `${games}/${t}/vr.ini`;
  const calls = [];
  globalThis.__gv.script = title => calls.push(g.unrealLinesOf(title));
  put(`${games}/${t}/game.json`, JSON.stringify({method: 'uevr', dir: `${temp}/g1`, exe: 'A/Binaries/Win64/A.exe'}));
  expect('nothing set, nothing written', g.syncGraphics(t) === false && !calls.length);
  put(ini, 'shadows = 1\n');
  expect('set: its scripts are written once', g.syncGraphics(t) && g.syncGraphics(t) === false && calls.length === 1 && same(calls[0], ['r.ShadowQuality 0', 'r.CapsuleShadows 0']));
  put(`${games}/${t}/vr-trial.txt`, '01234567 b\n');
  expect('off after a crash', g.syncGraphics(t) && calls.length === 2 && !calls[1].length && g.syncGraphics(t) === false);
  rmSync(`${games}/${t}/vr-trial.txt`);
  expect('on again', g.syncGraphics(t) && calls[2].length === 2);
  put(ini, 'sharpen = 0.5\n');
  expect('and gone with the setting, mark and all', g.syncGraphics(t) && !calls[3].length && !existsSync(`${games}/${t}/.ghostvr-graphics`) && g.syncGraphics(t) === false);
}

// Engine.ini
{
  const ini = '[Core.System]\r\nPaths=../../../Engine/Content\r\n\r\n[SystemSettings]\r\nr.SSR.Quality=2\r\n; mine\r\nr.Mine=1\r\n\r\n[/Script/Other]\r\nr.SSR.Quality=9\r\n';
  const on = g.withSystemSettings(ini, {'r.SSR.Quality': '0', 'r.BloomQuality': '0'});
  expect('in [SystemSettings] only: one changed, one added, the rest and its line ends as they were', on === ini.replace('[SystemSettings]\r\nr.SSR.Quality=2', '[SystemSettings]\r\nr.BloomQuality=0\r\nr.SSR.Quality=0')
    && g.systemSetting(on, 'r.ssr.quality') === '0' && g.systemSetting(ini, 'r.BloomQuality') === null);
  expect('and back, byte for byte', g.withSystemSettings(on, {'r.SSR.Quality': '2', 'r.BloomQuality': null}) === ini);
  expect('no such section, no file', g.withSystemSettings('[A]\nb=1\n', {x: '1'}) === '[A]\nb=1\n\n[SystemSettings]\nx=1\n' && g.withSystemSettings('', {x: '1'}) === '[SystemSettings]\nx=1\n');
  expect('two of them, two sections: one is left, as Unreal reads the last', g.withSystemSettings('[SystemSettings]\nx=1\nx=2\n[B]\n[systemsettings]\nx=3\n', {x: '4'}) === '[SystemSettings]\nx=4\n[B]\n[systemsettings]\n'
    && g.systemSetting('[SystemSettings]\nx=1\n[systemsettings]\nx=3\n', 'x') === '3');
}
// an Unreal game with VR of its own
{
  const t = 'FAKE79002', dir = `${temp}/g2`, vr = `${games}/${t}/vr.ini`, info = {method: 'openvr', dir, exe: 'Top\\Pav\\Binaries\\Win64\\Pav-Win64-Shipping.exe'};
  put(`${games}/${t}/game.json`, JSON.stringify(info));
  expect('no Unreal content beside it: not one', g.unrealProject(info) === null && g.graphicsWay({tile: t, ...info}) === null);
  put(`${dir}/Top/Pav/Content/Paks/a.pak`, '');
  expect('its project, from its program', g.unrealProject(info) === 'Pav' && g.graphicsWay({tile: t, ...info}) === 'ini' && g.unrealProject({...info, method: 'refw'}) === null && g.unrealProject({...info, exe: 'Pav.exe'}) === null);
  put(vr, 'shadows = 1\nbloom = 1\n');
  expect('before its first start there’s nowhere to write', g.syncGraphics(t) === false);
  const config = `${temp}/prefix/${t}/local/Pav/Saved/Config`, file = `${config}/WindowsNoEditor/Engine.ini`;
  put(`${temp}/prefix/${t}/x`, '');
  expect('its engine not known: Unreal 4’s folder and 5’s', g.syncGraphics(t) && text(file) === '[SystemSettings]\nr.ShadowQuality=0\nr.CapsuleShadows=0\nr.BloomQuality=0\n' && text(`${config}/Windows/Engine.ini`) === text(file));
  rmSync(config, {recursive: true});
  const was = '[Core.System]\nPaths=x\n\n[SystemSettings]\nr.BloomQuality=3\nr.Mine=1\n';
  put(file, was);
  rmSync(`${games}/${t}/.ghostvr-graphics`);
  expect('a game that ran: in its own file', g.syncGraphics(t) && g.systemSetting(text(file), 'r.BloomQuality') === '0' && !existsSync(`${config}/Windows`) && g.syncGraphics(t) === false);
  put(vr, 'bloom = 2\n');
  expect('changed: one goes, the other is the new one', g.syncGraphics(t) && g.systemSetting(text(file), 'r.ShadowQuality') === null && g.systemSetting(text(file), 'r.BloomQuality') === '2');
  put(file, text(file).replace('r.Mine=1', 'r.Mine=7'));
  rmSync(vr);
  expect('reset: the player’s own value is back, their other change stays', g.syncGraphics(t) && text(file) === was.replace('r.Mine=1', 'r.Mine=7') && !existsSync(`${games}/${t}/.ghostvr-graphics`) && g.syncGraphics(t) === false);
  put(vr, 'bloom = 1\n');
  g.syncGraphics(t);
  put(file, text(file).replace('r.BloomQuality=0', 'r.BloomQuality=5'));
  rmSync(vr);
  expect('a value the player wrote over ours since is theirs', g.syncGraphics(t) && g.systemSetting(text(file), 'r.BloomQuality') === '5');
}
// a game that used the console's memory up gets less of it for Unreal's textures at its next start, once per run
{
  const line = free => `REC seq=1 t=9.1 PW_WINE64 memory flexible_free=315392K dmem=1057664K dmem_failures=0 fds=737 dmem_free=${free}K of 12582912K threads=107\n`;
  expect('a run with room left', !g.ranLow(line(8405568) + line(2405568)) && !g.ranLow('') && !g.ranLow(null));
  expect('338 MB left at one point (Into the Radius 2 601), or an allocation refused', g.ranLow(line(8405568) + line(346112) + line(1093632)) &&
    g.ranLow('WINESERVER wine-ps5: direct memory allocate refused: address 0') && g.ranLow('err: DxvkMemoryAllocator: Memory allocation failed'));
  expect('PS5XR saw it run out between two of those lines (Medal of Honor 813)', g.ranLow(line(2099328) +
    'REC seq=3452 t=8498.102360777 WINESERVER [ps5xr] render: "OpenComposite_Mohab-Win64-Shipping" ran the console\'s direct memory out at 2608x2660 (largest free block 60 MB; graphics heap 9194 of 8192 MB; frame 1): the next launch tries smaller\n'));
  const t = 'FAKE79060', dir = `${games}/${t}`, file = `${temp}/prefix/${t}/local/IntoTheRadius2/Saved/Config/Windows/Engine.ini`;
  put(`${dir}/game.json`, JSON.stringify({dir: `${temp}/itr2`, exe: 'IntoTheRadius2/Binaries/Win64/IntoTheRadius2-Win64-Shipping.exe', method: 'openxr'}));
  put(`${temp}/itr2/IntoTheRadius2/Content/Paks/a.pak`, '');
  put(file, '[Core.System]\nPaths=x\n');
  const run = globalThis.__gv.run = {};
  expect('never started, or a run with room: nothing', g.syncGraphics(t) === false && (run[t] = {text: line(4405568), end: 'clean', mark: '1'}, g.syncGraphics(t) === false));
  run[t] = {text: line(346112), end: null, mark: '2'};
  expect('memory used up: a smaller pool', g.syncGraphics(t) && g.systemSetting(text(file), 'r.Streaming.PoolSize') === '800' && text(file).startsWith('[Core.System]\nPaths=x'));
  expect('the same run counts once', g.syncGraphics(t) === false && g.systemSetting(text(file), 'r.Streaming.PoolSize') === '800');
  run[t] = {text: line(3346112), end: 'clean', mark: '3'};
  expect('a run with room after that: it stays', g.syncGraphics(t) === false && g.systemSetting(text(file), 'r.Streaming.PoolSize') === '800');
  run[t] = {text: line(100000), end: 'unhandled', mark: '4'};
  expect('used up again: a step further', g.syncGraphics(t) && g.systemSetting(text(file), 'r.Streaming.PoolSize') === '500' && g.systemSetting(text(file), 'r.Streaming.MipBias') === '1');
  run[t] = {text: line(100000), end: 'unhandled', mark: '5'};
  expect('and no further', g.syncGraphics(t) === false);
  put(`${games}/FAKE79061/game.json`, JSON.stringify({dir: `${temp}/unity`, exe: 'Game.exe', method: 'openxr'}));
  run.FAKE79061 = {text: line(100000), end: 'unhandled', mark: '1'};
  expect('a game that isn’t Unreal: nothing written', g.syncGraphics('FAKE79061') === false && !existsSync(`${games}/FAKE79061/memory.ini`));
}
// the app's start does every tile through its own line in tiles.js: forEach(syncGraphics) gave the tile's number in the
// list as `facts`, and the step stopped at the first Unreal game ("graphics: not a function", console 12-24)
{
  const step = /\['graphics', (\(\) => .*?)\], \['first person'/.exec(text(join(source, 'tiles.js')))[1], seen = [];
  const each = new Function('gameTitles', 'syncGraphics', `(${step})()`);
  try {
    each(() => ['FAKE79060', 'FAKE79061'], (title, facts) => { seen.push([title, facts]); g.syncGraphics(title, facts); });
  } catch (error) { seen.push(String(error)); }
  expect('every tile at the app’s start', same(seen, [['FAKE79060', undefined], ['FAKE79061', undefined]]));
}
rmSync(temp, {recursive: true, force: true});
console.log(failed ? `test_graphics: ${failed} FAILED` : 'test_graphics: all ok');
process.exit(failed ? 1 : 0);
