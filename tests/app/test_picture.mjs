// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Picture size per PC and Quest game (app/ghost-vr/src/data/picture.js): the game page's button steps through the
// sizes, each written to the tile's entry.ini as PS5XR's render_scale (PW_PS5XR_RENDER_SCALE in [env]),
// and "auto" takes the line out so PS5XR's size learner decides again.
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-picture-'));
const files = new Map();
globalThis.__gv = {FileSystem: {exists: p => files.has(p), readFile: p => files.get(p), writeFile: (p, t) => files.set(p, t)}, notes: []};
const remote = readFileSync(join(source, 'remote.js'), 'utf8');
const envWith = remote.slice(remote.indexOf('export function envWith('), remote.indexOf('\n}\n', remote.indexOf('export function envWith(')) + 3);
writeFileSync(join(temp, 'picture.mjs'), readFileSync(join(source, 'picture.js'), 'utf8')
  .replace("import {FileSystem} from '@ps5-react/core';", 'const {FileSystem} = globalThis.__gv;')
  .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = t => globalThis.__gv.notes.push(t);")
  .replace("import {envWith} from './remote.js';", envWith));
const {nextPictureSize, pictureScale, pictureSize, pictureWords, PICTURE_SIZES, QUEST_SIZES, withPictureScale} = await import(join(temp, 'picture.mjs'));

let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
const ini = '/data/ghostvr/games/FAKE79012/entry.ini';
files.set(ini, '[game]\nid = FAKE79012\n\n[env]\nMESA_VK_WSI_HEADLESS_SWAPCHAIN=true\n');
expect('a new tile: auto', pictureScale('FAKE79012') === null && pictureWords(null) === 'auto');
const seen = [];
for (let i = 0; i < PICTURE_SIZES.length; i++) seen.push(nextPictureSize('FAKE79012'));
expect('the button steps 100, 85, 72, 59, 50 %, then auto', JSON.stringify(seen) === JSON.stringify([1, 0.85, 0.72, 0.5882, 0.5, null]));
expect('auto again: no line left', !files.get(ini).includes('PW_PS5XR_RENDER_SCALE'));
nextPictureSize('FAKE79012'); nextPictureSize('FAKE79012');
const text = files.get(ini);
expect('85 %: one line in [env]', text.split('\n').filter(l => l.startsWith('PW_PS5XR_RENDER_SCALE=')).length === 1
  && text.slice(text.indexOf('[env]')).includes('PW_PS5XR_RENDER_SCALE=0.85'));
expect('the other [env] lines stay', text.includes('MESA_VK_WSI_HEADLESS_SWAPCHAIN=true'));
expect('85 % is 2890x2948 per eye, as PS5XR works it out', pictureSize(0.85) === '2890x2948');
expect('59 % is the panel, 2000x2040', pictureSize(0.5882) === '2000x2040');
// a Quest game: Venture's own size (VENTURE_RESOLUTION), a share of the Quest 3's 2064x2208 (Eleven Table Tennis 623)
const quest = '/data/ghostvr/games/FAKE79013/entry.ini';
files.set(quest, '[game]\nid = FAKE79013\nmethod = quest\nruntime = kit012\n\n[env]\nPW_VR_AUDIO=tv\n');
expect('a new Quest tile: auto', pictureScale('FAKE79013') === null);
const steps = [];
for (let i = 0; i < QUEST_SIZES.length; i++) steps.push([nextPictureSize('FAKE79013'), /^VENTURE_RESOLUTION=(.*)$/m.exec(files.get(quest))?.[1] || '', pictureScale('FAKE79013')]);
expect('Quest: 125, 85, 72, 60, 50 %, then auto, each read back', steps.map(s => s[0]).join() === '1.25,0.85,0.72,0.6,0.5,' && steps.every(s => s[0] === s[2]));
expect('Quest: sizes of 8 pixels, of the Quest 3\'s eye', steps.map(s => s[1]).join() === '2584x2760,1752x1880,1488x1592,1240x1328,1032x1104,');
expect('Quest: PS5XR\'s own size is never set', !files.get(quest).includes('RENDER_SCALE') && files.get(quest).includes('PW_VR_AUDIO=tv'));
expect('Quest: one step back from auto is the smallest', nextPictureSize('FAKE79013', -1) === 0.5 && files.get(quest).split('VENTURE_RESOLUTION=').length === 2);
expect('Quest: a tile made again keeps it', withPictureScale('[game]\nmethod = quest\n\n[env]\nA=1\n', pictureScale('FAKE79013')).includes('VENTURE_RESOLUTION=1032x1104'));
expect('a PC tile is as before', !text.includes('VENTURE_'));
let threw = false;
try { nextPictureSize('FAKE79099'); } catch { threw = true; }
expect('no tile yet: says so', threw);
console.log(failed ? `${failed} failed` : 'all passed');
process.exit(failed ? 1 : 0);
