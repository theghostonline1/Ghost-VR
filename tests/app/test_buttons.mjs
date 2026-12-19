// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A game's button map in the app (app/ghost-vr/src/data/buttons.js): the buttons of core/buttons.h, buttons.txt read as
// the runtimes read it (the header compiled, on the same texts, also rubbish), written so that both read back the same,
// and the warnings.
import {execFileSync} from 'node:child_process';
import {mkdtempSync, readFileSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url)), root = join(here, '../..'), temp = mkdtempSync(join(tmpdir(), 'gv-buttons-'));
const files = new Map(), dirs = new Set();
globalThis.__gv = {FileSystem: {exists: p => files.has(p) || dirs.has(p), readFile: p => files.get(p),
  writeFile: (p, t) => files.set(p, t), remove: p => files.delete(p), mkdir: p => dirs.add(p)}, notes: []};
writeFileSync(join(temp, 'buttons.mjs'), readFileSync(join(root, 'app/ghost-vr/src/data/buttons.js'), 'utf8')
  .replace("import {FileSystem} from '@ps5-react/core';", 'const {FileSystem} = globalThis.__gv;')
  .replace("import {ON_CONSOLE} from './console.js';", 'const ON_CONSOLE = true;')
  .replace("import {note} from './state.js';", 'const note = t => globalThis.__gv.notes.push(t);'));
const m = await import(join(temp, 'buttons.mjs'));

let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);

const table = [...readFileSync(join(root, 'core/buttons.h'), 'utf8').matchAll(/X\(\w+, "(\w+)", "(\w+)", 0x[0-9a-f]+, \w+\)/g)].map(([, key, label]) => [key, label]);
expect(`core/buttons.h's ${table.length} buttons, in order, with the same names`, table.length === 17 && same(table, m.BUTTONS.map(b => [b.key, b.label])));

// reading, against the C reader: texts of a hand's own, then many made of the words in any order
const texts = ['', 'cross = circle', ' CROSS=Circle \r\n# l1 = r1\n;l2 = r2\n', 'l1 = l1 stays\nl1 = r1', 'l3 = off stays # on\n', 'shift = l3\nshift+cross = options\nshift + stick = dpad', 'shift+cross = options',
  'shift = l3\nl3 = l3 stays\nshift+l3 = cross\nshift+cross = cross\n', 'shift = off\nshift+stick = dpad', 'cross = circle square', 'cross = circle stays stays', 'shift+stick = dpad now\nshift = cross', 'shift+stick = off\nshift = cross',
  'cross circle', 'cross = ', '= cross', 'l11 = cross\nl1x = cross', 'left = right\nleft = left', 'stick = dpad\nshift+shift = cross\nshift = shift', '\ufeffcross = circle', 'cross\t=\tsquare\tstays\t;x', 'cross = circle# a', 'cross = circlestays', 'dpad = cross\ncross = dpad'];
let seed = 11;
const next = n => (seed = (seed * 1103515245 + 12345) % 2147483648) % n;
const parts = [...m.BUTTONS.map(b => b.key), 'off', 'shift', 'shift+', 'stick', 'dpad', 'stays', '=', '=', '=', ' = ', '#', 'x', ' ', '\t'];
for (let i = 0; i < 400; i++) texts.push(Array.from({length: 6}, () => (next(3) ? `${next(4) ? '' : 'shift+'}${parts[next(17)]} = ${parts[next(18)]}${next(3) ? '' : ' stays'}` : next(2) ? `shift = ${parts[next(18)]}` : Array.from({length: 5}, () => parts[next(parts.length)]).join(next(2) ? ' ' : ''))).join('\n'));
const cli = join(temp, 'buttons_cli');
execFileSync('cc', ['-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', `-I${process.env.GVR_CORE || join(root, 'core')}`, '-o', cli, join(here, 'buttons_cli.c')], {stdio: 'inherit'});
const inC = list => execFileSync(cli, list.map((text, i) => { const p = join(temp, `t${i}.txt`); writeFileSync(p, text); return p; }), {encoding: 'utf8'}).trimEnd().split('\n');
const keys = m.BUTTONS.map(b => b.key);
const inJs = map => [...keys.map(k => map.to[k]), ...keys.map(k => (k === map.shift ? map.to[k] : m.doesOn(map, k, 1))), map.shift, map.dpad ? 1 : 0,
  keys.reduce((bits, k, i) => bits + (map.stays.includes(k) ? 2 ** i : 0), 0).toString(16), m.buttonsChanged(map) ? 1 : 0].join(' ');
const held = list => { const c = inC(list); return list.flatMap((text, i) => {
  // the switch's own line on the second set is kept by C, where the button never gets that far
  const map = m.parseButtons(text), js = inJs(map), cut = line => { const w = line.split(' '); if (map.shift !== 'off') w[17 + keys.indexOf(map.shift)] = '-'; return w.join(' '); };
  return cut(js) === cut(c[i]) ? [] : [`${JSON.stringify(text)}\n       js ${js}\n       c  ${c[i]}`];
}); };
const off = held(texts);
off.slice(0, 3).forEach(line => console.log(`     ${line}`));
expect(`${texts.length} texts read as the runtimes read them`, !off.length);

// writing
const back = texts.map(text => m.parseButtons(text)).filter(map => !same(m.parseButtons(m.buttonsText(map)), map));
expect('whatever is read is written so that it reads the same', !back.length);
const plain = m.plainMap();
expect('as they come: no file, nothing counted', m.buttonsText(plain) === '' && m.buttonsChanged(plain) === 0);
const pc = {side: 2, dir: '/data/ghostvr/games/FAKE79001'}, path = `${pc.dir}/buttons.txt`;
let map = m.setGameButtons(pc, m.stepButton(plain, 'cross', 0, 2));
expect('a change is in the game\'s folder', files.get(path) === 'cross = circle\n' && map.to.cross === 'circle' && same(m.gameButtons(pc), map));
map = m.setGameButtons(pc, m.toggleStays(m.toggleDpad(m.stepButton(m.toggleShift(map, 'l3'), 'square', 1, 1)), 'r1'));
expect('with a second set, the D-pad and a button that stays on', files.get(path) === 'cross = circle\nr1 = r1 stays\nshift = l3\nshift+square = off\nshift+stick = dpad\n' && m.buttonsChanged(map) === 4);
map = m.setGameButtons(pc, m.toggleShift(map, 'l3'));
expect('no switch, no second set', files.get(path) === 'cross = circle\nr1 = r1 stays\n');
m.setGameButtons(pc, plain);
expect('as they come again: the file goes', !files.has(path));
expect('a press goes through every target once, L1 back', keys.every(k => { let x = plain; const seen = new Set(); for (let i = 0; i < 18; i++) { seen.add(x.to[k]); const y = m.stepButton(x, k); if (!same(m.stepButton(y, k, 0, -1), x)) return false; x = y; } return seen.size === 18 && x.to[k] === k; }));

// the warnings
const warn = (text, values, pad) => m.buttonConflicts(m.parseButtons(text), values, pad).join(' | ');
expect('none as they come', warn('') === '' && warn('cross = circle\ncircle = cross') === '');
expect('a button nothing presses, one two press', warn('cross = circle') === 'Nothing presses Cross | Cross and Circle both press Circle');
expect('three', warn('cross = circle\nsquare = circle\n').endsWith('Cross, Circle and Square all press Circle'));
expect('given back on the second set', warn('cross = options\nshift = l3\nshift+cross = cross\nshift+square = l3') === 'Cross and Options both press Options');
expect('the switch itself is lost unless it is somewhere', warn('shift = l3') === 'Nothing presses L3');
expect('crouching takes its button', warn('', {crouch: 1}) === 'Nothing presses L3' && warn('shift = r3', {crouch: 2}).startsWith('R3 crouches and switches'));
expect('a Sense pair has no D-pad to lose', warn('up = off', {}, false) === '' && warn('up = off') === 'Nothing presses Up');
console.log(failed ? `test_buttons: ${failed} FAILED` : 'test_buttons: all ok');
process.exit(failed ? 1 : 0);
