// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A PS4 game's own settings for TGOVR (app/ghost-vr/src/data/titlesettings.js): the page's buttons step
// through the values, each written where TGOVR reads it (/data/tgovr/titles/<TITLEID>/<file>, the values
// payload main.c and astrobot.c understand), and the default takes the file away. Sharpen and Smooth edges are
// in the game's vr.ini now (vrset.js, test_vrset.mjs) and go by their old names here.
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-titlesettings-'));
const files = new Map();
const dirs = new Set();
globalThis.__gv = {FileSystem: {exists: p => files.has(p) || dirs.has(p), readFile: p => files.get(p),
  writeFile: (p, t) => files.set(p, t), remove: p => files.delete(p), mkdir: p => dirs.add(p)}, notes: []};
for (const name of ['titlesettings', 'vrset']) {
  writeFileSync(join(temp, `${name}.mjs`), readFileSync(join(source, `${name}.js`), 'utf8')
    .replace("import {FileSystem} from '@ps5-react/core';", 'const {FileSystem} = globalThis.__gv;')
    .replace("import {ON_CONSOLE} from './console.js';", 'const ON_CONSOLE = true;')
    .replace("import {note} from './state.js';", 'const note = t => globalThis.__gv.notes.push(t);')
    .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = t => globalThis.__gv.notes.push(t);")
    .replace("from './vrset.js'", "from './vrset.mjs'"));
}
const m = await import(join(temp, 'titlesettings.mjs'));

let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
const id = 'CUSA04318';
expect('a game with nothing set: Sharpen off, Smooth edges off', m.settingLabel(m.SHARPEN, m.titleSetting(id, m.SHARPEN)) === 'Sharpen: off'
  && m.settingLabel(m.SMOOTH, m.titleSetting(id, m.SMOOTH)) === 'Smooth edges: off');
const seen = [];
for (let i = 0; i < m.SHARPEN.values.length; i++) seen.push(m.nextTitleSetting(id, m.SHARPEN));
expect('Sharpen steps 25, 50, 75, 100 %, then off', JSON.stringify(seen) === JSON.stringify(['0.25', '0.5', '0.75', '1', null]));
m.nextTitleSetting(id, m.SHARPEN); m.nextTitleSetting(id, m.SHARPEN);
expect('50 %: in /data/tgovr/titles/CUSA04318/vr.ini, as vr_settings reads it',
  files.get('/data/tgovr/titles/CUSA04318/vr.ini') === 'sharpen = 0.5\n');
for (let i = 0; i < 3; i++) m.nextTitleSetting(id, m.SHARPEN);
expect('off again: the file is gone', !files.has('/data/tgovr/titles/CUSA04318/vr.ini'));
m.setTitleSetting(id, m.SMOOTH, '2');
expect('Smooth edges high quality: smooth 2 (FXAA\'s quality form)', files.get('/data/tgovr/titles/CUSA04318/vr.ini') === 'smooth = 2\n'
  && m.settingLabel(m.SMOOTH, '2') === 'Smooth edges: high quality');
expect('Astro Bot extras off until set', m.titleSetting(m.ASTRO_ID, m.ASTRO_EXTRAS) === null);
m.nextTitleSetting(m.ASTRO_ID, m.ASTRO_EXTRAS);
expect('Astro Bot extras on: extras.txt "on" (astrobot.c astro_wanted)', files.get('/data/tgovr/titles/CUSA12392/extras.txt') === 'on\n');
const eyes = m.ASTRO_OPTIONS.find(o => o.file === 'resolution.txt');
expect('Eyes: AstroBotVR2\'s 2400 by default (no file)', m.settingLabel(eyes, m.titleSetting(m.ASTRO_ID, eyes)) === 'Eyes: 2400x2560');
m.nextTitleSetting(m.ASTRO_ID, eyes);
expect('Eyes 2000: resolution.txt 2000', files.get('/data/tgovr/titles/CUSA12392/resolution.txt') === '2000\n');
const buzz = m.ASTRO_OPTIONS.find(o => o.file === 'headbuzz.txt');
m.nextTitleSetting(m.ASTRO_ID, buzz);
expect('Headset vibration off: headbuzz.txt "off" (astrobot.c says_off)', files.get('/data/tgovr/titles/CUSA12392/headbuzz.txt') === 'off\n');
files.set('/data/tgovr/titles/CUSA12392/aniso.txt', '\n12\n');
const aniso = m.ASTRO_OPTIONS.find(o => o.file === 'aniso.txt');
expect('a file with a value the page doesn\'t offer reads as the default', m.titleSetting(m.ASTRO_ID, aniso) === null);
expect('every option names a file astrobot.c reads', m.ASTRO_OPTIONS.every(o => readFileSync(join(here, '../../ps4/payload/astrobot.c'), 'utf8').includes(o.file)));
// the Move hand angle the player sets (Creed 477): handangle.txt in degrees, as the payload's move_settings reads it
expect('Move hand angle: the game\'s own by default', m.settingLabel(m.HAND_ANGLE, m.titleSetting('CUSA12801', m.HAND_ANGLE)) === 'Move hand angle: as the game has it');
m.nextTitleSetting('CUSA12801', m.HAND_ANGLE); m.nextTitleSetting('CUSA12801', m.HAND_ANGLE);
expect('Move hand angle 8 degrees up: handangle.txt 8, read by the payload\'s move_settings',
  files.get('/data/tgovr/titles/CUSA12801/handangle.txt') === '8\n' && m.settingLabel(m.HAND_ANGLE, '8') === 'Move hand angle: 8° up'
  && readFileSync(join(here, '../../ps4/payload/main.c'), 'utf8').includes('"handangle.txt"'));
const before = files.size;
expect('off the console (the preview): kept in memory, no file written', m.titleSetting('PREVIEW1', m.SHARPEN, null) === null
  && m.setTitleSetting('PREVIEW1', m.SHARPEN, '1', null) === '1' && m.titleSetting('PREVIEW1', m.SHARPEN, null) === '1' && files.size === before);
console.log(failed ? `test_titlesettings: ${failed} FAILED` : 'test_titlesettings: all ok');
process.exit(failed ? 1 : 0);
