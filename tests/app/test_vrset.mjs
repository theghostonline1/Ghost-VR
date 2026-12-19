// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A game's picture settings in the app (app/ghost-vr/src/data/vrset.js): its table is core/vrset.h's, it reads
// vr.ini as the runtimes do (core/vrset.h compiled, on the same texts), it writes only what isn't default, takes
// over a PS4 game's older sharpen.txt and fxaa.txt, and clears the bad-launch guard when the player changes one.
import {execFileSync} from 'node:child_process';
import {mkdtempSync, readFileSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const root = join(here, '../..');
const temp = mkdtempSync(join(tmpdir(), 'gv-vrset-'));
const files = new Map(), dirs = new Set();
globalThis.__gv = {FileSystem: {exists: p => files.has(p) || dirs.has(p), readFile: p => files.get(p),
  writeFile: (p, t) => files.set(p, t), remove: p => files.delete(p), mkdir: p => dirs.add(p)}, notes: []};
writeFileSync(join(temp, 'vrset.mjs'), readFileSync(join(root, 'app/ghost-vr/src/data/vrset.js'), 'utf8')
  .replace("import {FileSystem} from '@ps5-react/core';", 'const {FileSystem} = globalThis.__gv;')
  .replace("import {ON_CONSOLE} from './console.js';", 'const ON_CONSOLE = true;')
  .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = t => globalThis.__gv.notes.push(t);"));
const m = await import(join(temp, 'vrset.mjs'));

let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);

// the table
const header = readFileSync(join(root, 'core/vrset.h'), 'utf8');
const SIDES = {VRSET_PS4: 1, VRSET_PC: 2, VRSET_BOTH: 3};
const table = [...header.matchAll(/^    X\((\w+), "(\w+)", (\w+), ([-\d.]+), ([-\d.]+), ([-\d.]+), (\w+), "\*?([^"]*)", \\\n +"([^"]*)"\)/gm)].map(([, , key, sides, lo, hi, def, , label, choices]) => ({
  key, sides: SIDES[sides], lo: Number(lo), hi: Number(hi), def: Number(def), label,
  choices: choices.split('|').map(c => [Number(c.slice(0, c.indexOf(':'))), c.slice(c.indexOf(':') + 1)])}));
expect(`core/vrset.h's ${table.length} settings, in order, with the same range, default, name, choices and words`,
  table.length >= 14 && same(table, m.VRSET.map(({key, sides, lo, hi, def, label, choices}) => ({key, sides, lo, hi, def, label, choices}))));
expect('every setting has a short name', m.VRSET.every(r => r.label && r.label.length <= 16));
expect('every choice is in its range and the first is the default', m.VRSET.every(r => r.choices[0][0] === r.def && r.choices.every(([v]) => v >= r.lo && v <= r.hi)));
const shown = [...m.vrKeys(m.VR_GROUPS), ...m.vrKeys(m.COMFORT_GROUPS), ...m.vrKeys(m.BUTTON_GROUPS), ...m.vrKeys(m.FEEL_GROUPS), ...m.vrKeys(m.FRAME_GROUPS), ...m.vrKeys(m.UPSCALE_GROUPS), ...m.vrKeys(m.GRAPHICS_GROUPS)];
expect('the seven panels show every setting once (Compare is a button; the menu and the performance view are lines on the page)', same([...shown, 'compare', 'menu', 'perf'].sort(), m.VRSET.map(r => r.key).sort()));

// the presets, through the C compiler's own reading of them
const presetsCli = join(temp, 'presets_cli');
writeFileSync(`${presetsCli}.c`, `#include <stdio.h>
#include "vrset.h"
int main(void) {
  const int pages[] = {VRP_COMFORT, VRP_GRAPHICS};
  for (int k = 0; k < 2; k++) {
    const vrset_preset_list *l = vrset_presets_of(pages[k]);
    for (int p = 0; p < VRSET_PRESET_N; p++) {
      printf("%d|%s", k, l->of[p].name);
      for (int i = 0; i < l->sets; i++) printf("|%s=%g", vrset_defs[l->ids[i]].key, (double)l->of[p].v[i]);
      printf("\\n");
    }
  }
}`);
execFileSync('cc', ['-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', `-I${join(root, 'core')}`, '-o', presetsCli, `${presetsCli}.c`], {stdio: 'inherit'});
const inC = execFileSync(presetsCli, {encoding: 'utf8'}).trimEnd().split('\n');
const inApp = [m.VR_PRESETS, m.GRAPHICS_PRESETS].flatMap((list, k) => list.map(([name, values]) => `${k}|${name}|${Object.entries(values).map(([key, value]) => `${key}=${value}`).join('|')}`));
expect(`core/vrset.h's ${inC.length} presets, with the same settings`, inC.length === 8 && same(inC, inApp));
expect('every preset is made of choices on the panel, and the first of them is everything as it is', [m.VR_PRESETS, m.GRAPHICS_PRESETS].every(list => list.every(([, values], i) => Object.entries(values)
  .every(([key, value]) => m.vrRow(key).choices.some(([v]) => v === value) && (i > 0 || value === m.vrRow(key).def)))));
{
  const d = m.vrDefaults(), mix = {...d, turnstep: 15, sharpen: 1};
  expect('the first is the defaults; stepping goes round and leaves the other settings', m.vrPreset(d) === 0 && m.vrPreset(m.vrPresetStep(d)) === 1 && m.vrPreset(m.vrPresetStep(d, -1)) === 3
    && m.vrPreset(m.vrPresetStep({...d, ...m.VR_PRESETS[3][1]})) === 0 && m.vrPreset(mix) === -1 && m.vrPreset(m.vrPresetStep(mix)) === 0 && m.vrPresetStep(mix).sharpen === 1);
  const fast = m.vrPresetStep(mix, 1, m.GRAPHICS_PRESETS);
  expect('the Graphics ones leave Comfort alone', fast.shadows === 2 && fast.turnstep === 15 && m.vrPreset(fast, m.GRAPHICS_PRESETS) === 1 && m.vrPreset(fast) === -1);
}

// reading, against the C reader
const texts = ['', 'sharpen = 0.5\n', 'sharpen=0.5', '  sharpen\t=\t.5 \r\nsmooth = 2\r\n', '\ufeffgamma = 1.1\n', '# sharpen = 1\n; smooth = 1\n',
  'sharpen = 5\nbrightness = -900\n', 'sharpen = half\nsmooth = 1 x\ncontrast = 20 # more\n', 'Sharpen = 1\nsharp = 1\nsharpens = 1\n', 'tenbit = 1\ndither = 1\nhighlights = 1\nwarmth = -25\n',
  'sharpen = 0.25\nsharpen = 0.75\n', 'black = 2.\nsaturation = +15\n', 'sharpen = \n= 1\nsharpen\n', 'gamma = 1e1\ncontrast = 9999999\nblack = .\n', 'smooth == 1\nupscale = 4', 'contrast = --5\ndarklift = - 5\n',
  'sharpen = 1\n\n\n   \nblack = 3\n', 'sha rpen = 1\nsharpen = 0 .5\n', 'smooth = 1\tx\nsmooth = 0.5\t\n'];
const names = texts.map((text, i) => { const p = join(temp, `t${i}.ini`); writeFileSync(p, text); return p; });
const cli = join(temp, 'vrset_cli');
execFileSync('cc', ['-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', `-I${join(root, 'core')}`, '-o', cli, join(here, 'vrset_cli.c')], {stdio: 'inherit'});
for (const [side, what] of [[1, 'a PS4 game'], [2, 'a PC game']]) {
  const c = execFileSync(cli, [String(side), ...names], {encoding: 'utf8'}).trimEnd().split('\n').map(line => line.split(' ').map(Number));
  const off = texts.flatMap((text, i) => {
    const js = m.VRSET.map(r => m.parseVr(text, side)[r.key]);
    return js.every((v, k) => Math.abs(v - c[i][k]) < 1e-4) ? [] : [`${JSON.stringify(text)}: ${js} / ${c[i]}`];
  });
  off.forEach(line => console.log(`     ${line}`));
  expect(`${what}: ${texts.length} texts read as the runtime reads them`, c.length === texts.length && !off.length);
}

// where, and what's written
const pc = m.vrPlace({t: 'pcvr'}, {tile: 'FAKE79001'}), ps4 = m.vrPlace({t: 'psvr'}, {id: 'CUSA04318'});
expect('a PC game\'s file is in its tile\'s folder, a PS4 game\'s in TGOVR\'s', pc.dir === '/data/ghostvr/games/FAKE79001' && ps4.dir === '/data/tgovr/titles/CUSA04318');
expect('none for a game not installed, a PS5 game\'s mod or another app\'s game', !m.vrPlace({t: 'pcvr'}, null) && !m.vrPlace({t: 'ps5vr'}, {tile: 'x'}) && !m.vrPlace({t: 'other'}, {tile: 'x'}) && !m.vrPlace({t: 'psvr'}, {}));
expect('xr_set.c and main.c read those folders', readFileSync(join(root, 'pc/ps5xr/runtime/src/xr_set.c'), 'utf8').includes('/data/ghostvr/games')
  && readFileSync(join(root, 'ps4/payload/main.c'), 'utf8').includes('/titles'));
expect('nothing set: the defaults, nothing counted', same(m.vrValues(pc), m.vrDefaults()) && m.vrCount(m.vrValues(pc)) === 0);
let v = m.setVrValues(pc, {...m.vrValues(pc), sharpen: 0.5, gamma: 1.1, compare: 1});
expect('only what differs is written, and reads back', files.get(`${pc.dir}/vr.ini`) === 'sharpen = 0.5\ngamma = 1.1\ncompare = 1\n' && v.sharpen === 0.5 && v.gamma === 1.1 && m.vrCount(v) === 2);
v = m.setVrValues(pc, {...v, triggers: 2});
expect('each panel counts its own', m.vrCount(v) === 2 && m.vrCount(v, m.FEEL_GROUPS) === 1);
expect('and resets its own', same(m.vrReset(v, m.FEEL_GROUPS), {...v, triggers: 0, compare: 0}) && same(m.vrReset(v, m.VR_GROUPS), {...m.vrDefaults(), triggers: 2}));
files.set(`${pc.dir}/vr-trial.txt`, '0123abcd b\n');
expect('settings the runtime left off after a crash are seen', m.vrLeftOff(pc));
v = m.setVrValues(pc, {...v, sharpen: 0.25});
expect('a change clears that', !m.vrLeftOff(pc) && !files.has(`${pc.dir}/vr-trial.txt`));
m.setVrValues(pc, m.vrDefaults());
expect('all back at the defaults: no file', !files.has(`${pc.dir}/vr.ini`));
files.set(`${ps4.dir}/sharpen.txt`, '0.75\n'); files.set(`${ps4.dir}/fxaa.txt`, '2\n');
v = m.vrValues(ps4);
expect('a PS4 game\'s older files count while there\'s no vr.ini', v.sharpen === 0.75 && v.smooth === 2);
v = m.setVrValues(ps4, {...v, warmth: 25});
expect('and move into vr.ini with the first change', files.get(`${ps4.dir}/vr.ini`) === 'sharpen = 0.75\nsmooth = 2\nwarmth = 25\n' && !files.has(`${ps4.dir}/sharpen.txt`) && !files.has(`${ps4.dir}/fxaa.txt`));
m.setVrValues(ps4, m.vrDefaults());
expect('reset takes them all away', m.vrCount(m.vrValues(ps4)) === 0 && ![...files.keys()].some(p => p.startsWith(ps4.dir)));

// stepping
const round = key => { let x = m.vrRow(key).def; const seen = [x]; for (let i = 1; i < m.vrRow(key).choices.length; i++) seen.push(x = m.vrStep(key, x)); return m.vrStep(key, x) === seen[0] && new Set(seen).size === seen.length; };
expect('Cross goes through every choice and comes round', m.VRSET.every(r => round(r.key)));
expect('L1 is R1 undone', m.VRSET.every(r => r.choices.every(([x]) => m.vrStep(r.key, m.vrStep(r.key, x, 1), -1) === x)));
expect('a value of the player\'s own steps to the nearest choice', m.vrStep('sharpen', 0.6) === 0.5 && m.vrWords('sharpen', 0.6) === '0.6');
expect('the preview keeps them in memory', m.setVrValues(pc, {...m.vrDefaults(), sharpen: 1}, false).sharpen === 1 && m.vrValues(pc, false).sharpen === 1 && !files.has(`${pc.dir}/vr.ini`));
console.log(failed ? `test_vrset: ${failed} FAILED` : 'test_vrset: all ok');
process.exit(failed ? 1 : 0);
