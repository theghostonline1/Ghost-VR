// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Picture size per PC game (app/ghost-vr/src/data/picture.js): the game page's button steps through the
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
const {nextPictureSize, pictureScale, pictureSize, pictureLabel, PICTURE_SIZES} = await import(join(temp, 'picture.mjs'));

let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
const ini = '/data/ghostvr/games/FAKE79012/entry.ini';
files.set(ini, '[game]\nid = FAKE79012\n\n[env]\nMESA_VK_WSI_HEADLESS_SWAPCHAIN=true\n');
expect('a new tile: auto', pictureScale('FAKE79012') === null && pictureLabel(null) === 'Picture size: auto');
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
let threw = false;
try { nextPictureSize('FAKE79099'); } catch { threw = true; }
expect('no tile yet: says so', threw);
console.log(failed ? `${failed} failed` : 'all passed');
process.exit(failed ? 1 : 0);
