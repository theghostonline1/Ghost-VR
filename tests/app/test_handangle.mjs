// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Hand angle per PC game (app/ghost-vr/src/data/handangle.js): the game page's button steps through the angles, each
// written to the tile's entry.ini as PS5XR's grip and aim pitch (PW_PS5XR_GRIP_PITCH / PW_PS5XR_AIM_PITCH in [env],
// PS5XR's own 32 plus the offset); "as it is" takes both lines out. Ancient Dungeon 453/503: the laser too high.
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-handangle-'));
const files = new Map();
globalThis.__gv = {FileSystem: {exists: p => files.has(p), readFile: p => files.get(p), writeFile: (p, t) => files.set(p, t)}, notes: []};
const remote = readFileSync(join(source, 'remote.js'), 'utf8');
const envWith = remote.slice(remote.indexOf('export function envWith('), remote.indexOf('\n}\n', remote.indexOf('export function envWith(')) + 3);
writeFileSync(join(temp, 'handangle.mjs'), readFileSync(join(source, 'handangle.js'), 'utf8')
  .replace("import {FileSystem} from '@ps5-react/core';", 'const {FileSystem} = globalThis.__gv;')
  .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = t => globalThis.__gv.notes.push(t);")
  .replace("import {envWith} from './remote.js';", envWith));
const {nextHandOffset, handOffset, handOffsetLabel, HAND_OFFSETS, BASE_PITCH} = await import(join(temp, 'handangle.mjs'));
// what PS5XR's cfg_float reads: the value of PW_PS5XR_<KEY> in the tile's [env]
const envValue = (text, key) => Number((String(text).split('\n').find(l => l.startsWith(`PW_PS5XR_${key}=`)) || '=NaN').split('=')[1]);

let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
const ini = '/data/ghostvr/games/FAKE79012/entry.ini';
files.set(ini, '[game]\nid = FAKE79012\n\n[env]\nMESA_VK_WSI_HEADLESS_SWAPCHAIN=true\nPW_PS5XR_RENDER_SCALE=0.85\n');
expect('a new tile: as it is, no lines', handOffset('FAKE79012') === null && handOffsetLabel(null) === 'Hand angle: as it is');
const first = nextHandOffset('FAKE79012');
let text = files.get(ini);
expect('4° down: grip and aim at 28 (PS5XR\'s 32 - 4)', first === -4 && envValue(text, 'GRIP_PITCH') === 28 &&
  envValue(text, 'AIM_PITCH') === 28 && handOffsetLabel(first) === 'Hand angle: 4° down');
expect('the lines are in [env], the others stay', text.slice(text.indexOf('[env]')).includes('PW_PS5XR_AIM_PITCH=28') &&
  text.includes('MESA_VK_WSI_HEADLESS_SWAPCHAIN=true') && text.includes('PW_PS5XR_RENDER_SCALE=0.85'));
const seen = [first];
for (let i = 1; i < HAND_OFFSETS.length; i++) seen.push(nextHandOffset('FAKE79012'));
expect('the button goes down to 16°, then up to 12°, then back', JSON.stringify(seen) === JSON.stringify([-4, -8, -12, -16, 4, 8, 12, null]));
text = files.get(ini);
expect('as it is again: no pitch lines left', !text.includes('PITCH') && text.includes('PW_PS5XR_RENDER_SCALE=0.85'));
nextHandOffset('FAKE79012'); nextHandOffset('FAKE79012');
text = files.get(ini);
expect('one line each, 8° down = 24', text.split('\n').filter(l => l.startsWith('PW_PS5XR_AIM_PITCH=')).length === 1 &&
  envValue(text, 'AIM_PITCH') === BASE_PITCH - 8 && handOffset('FAKE79012') === -8);
expect('12 env lines at most in a tile (kit028 PW_GAME_DEBUG_ENV_MAX): 4 here', text.slice(text.indexOf('[env]')).split('\n').filter(l => l.includes('=')).length === 4);
let threw = false;
try { nextHandOffset('FAKE79099'); } catch { threw = true; }
expect('no tile yet: says so', threw);
console.log(failed ? `hand angle: ${failed} failed` : 'hand angle: all passed');
process.exit(failed ? 1 : 0);
