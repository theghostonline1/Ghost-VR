// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// "First person" (app/ghost-vr/src/data/firstperson.js) on node's file system: a REFramework game with the first-person mode
// (Resident Evil 2 and 3) starts in it as before; with the setting off, the tile's [settings] line its shell
// writes into re2_fw_config.txt says false, and on again true. Other tiles and games without the mode are left alone.
import {existsSync, mkdirSync, mkdtempSync, readFileSync, unlinkSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';
const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-firstperson-')), games = `${temp}/data/games`;
let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
const text = path => readFileSync(path, 'utf8');
const put = (path, body) => { mkdirSync(dirname(path), {recursive: true}); writeFileSync(path, body); };
const notes = [];
globalThis.__gv = {
  FileSystem: {exists: existsSync, readFile: text, writeFile: (p, t) => writeFileSync(p, t), remove: p => unlinkSync(p), mkdir: p => mkdirSync(p, {recursive: true})},
  DATA_DIR: `${temp}/data`, GAMES: games, note: t => notes.push(t),
};
const module = (name, swap) => writeFileSync(join(temp, `${name}.mjs`), swap.reduce((body, [from, to]) => body.replace(from, to), text(join(source, `${name}.js`))));
const fs = [/import \{FileSystem\} from '@ps5-react\/core';/, 'const {FileSystem} = globalThis.__gv;'];
const state = [/import \{(.*?)\} from '\.\/state\.js';/, 'const {$1} = globalThis.__gv;'];
module('vrset', [fs, state, ["import {ON_CONSOLE} from './console.js';", 'const ON_CONSOLE = true;']]);
module('firstperson', [fs, state, [/import \{(.*?)\} from '\.\/tiles\.js';/, 'const {$1} = globalThis.__gv;'], ["'./vrset.js'", "'./vrset.mjs'"]]);
const {syncFirstPerson, hasFirstPerson, withFirstPerson} = await import(join(temp, 'firstperson.mjs'));
const vr = await import(join(temp, 'vrset.mjs'));
const line = title => /^re2_fw_config\.txt FirstPerson_Enabled=(.*)$/m.exec(text(`${games}/${title}/entry.ini`))?.[1] ?? null;
const setting = (title, value) => put(`${games}/${title}/vr.ini`, value === null ? '' : `firstperson = ${value}\n`);

// which games show it: Resident Evil 2 and 3 with REFramework, not RE7, DMC5 or a UEVR game
expect('RE2 and RE3 have the mode', hasFirstPerson('steam:883710', 'refw') && hasFirstPerson('steam:952060', 'refw'));
expect('RE7 and DMC5 do not', !hasFirstPerson('steam:418370', 'refw') && !hasFirstPerson('steam:601150', 'refw'));
expect('RE2 by another way than REFramework does not', !hasFirstPerson('steam:883710', 'uevr'));
expect('the setting is on by default, in the Comfort panel\'s VIEW', vr.vrRow('firstperson').def === 1 &&
  vr.COMFORT_GROUPS.flat().some(([head, keys]) => head === 'VIEW' && keys.includes('firstperson')));

// RE2 as a tile has it since 11-08: the class's line and its own AFR line
const ini = '[game]\nexe = re2.exe\nmethod = refw\nsteam_appid = 883710\n[settings]\nre2_fw_config.txt FirstPerson_Enabled=true\nre2_fw_config.txt VR_AlternateFrameRendering=true\n';
put(`${games}/FAKE79010/entry.ini`, ini);
setting('FAKE79010', null);
expect('on (no vr.ini line): nothing written', !syncFirstPerson('FAKE79010') && text(`${games}/FAKE79010/entry.ini`) === ini);
setting('FAKE79010', 0);
expect('off: written', syncFirstPerson('FAKE79010') && line('FAKE79010') === 'false');
expect('off: the other lines stay', text(`${games}/FAKE79010/entry.ini`).includes('VR_AlternateFrameRendering=true\n') &&
  text(`${games}/FAKE79010/entry.ini`).split('\n').filter(l => l.includes('FirstPerson_Enabled')).length === 1);
expect('off again: nothing more', !syncFirstPerson('FAKE79010') && line('FAKE79010') === 'false');
expect('the app said so', notes.some(n => n === 'first person: FAKE79010 off, the game\u2019s own third-person view'));
setting('FAKE79010', 1);
expect('on again: true, the file as it was', syncFirstPerson('FAKE79010') && text(`${games}/FAKE79010/entry.ini`) === ini);

// a tile made before 11-08 without the line: off puts it in after [settings]; on leaves it to refreshSettings
put(`${games}/FAKE79011/entry.ini`, '[game]\nexe = re3.exe\nmethod = refw\n[settings]\nre2_fw_config.txt VR_ForceAntiAliasing=false\n');
setting('FAKE79011', null);
expect('no line, on: nothing written', !syncFirstPerson('FAKE79011') && line('FAKE79011') === null);
setting('FAKE79011', 0);
expect('no line, off: false after [settings]', syncFirstPerson('FAKE79011') &&
  text(`${games}/FAKE79011/entry.ini`).includes('[settings]\nre2_fw_config.txt FirstPerson_Enabled=false\nre2_fw_config.txt VR_ForceAntiAliasing=false\n'));
expect('a tile with no [settings] gets one', withFirstPerson('exe = a.exe\nmethod = refw\n', false) ===
  'exe = a.exe\nmethod = refw\n\n[settings]\nre2_fw_config.txt FirstPerson_Enabled=false\n');

// a UEVR tile with the setting off by some old file: untouched
const uevr = 'exe = a.exe\nmethod = uevr\n';
put(`${games}/FAKE79012/entry.ini`, uevr);
setting('FAKE79012', 0);
expect('not REFramework: untouched', !syncFirstPerson('FAKE79012') && text(`${games}/FAKE79012/entry.ini`) === uevr);

console.log(failed ? `test_firstperson: ${failed} failed` : 'test_firstperson: all ok');
process.exit(failed ? 1 : 0);
