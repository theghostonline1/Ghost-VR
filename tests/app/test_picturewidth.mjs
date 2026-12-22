// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Picture width per PC game (app/ghost-vr/src/data/picturewidth.js): the game page's row steps through the shares of the
// headset's width, each written to the tile's entry.ini as PS5XR's view_width (PW_PS5XR_VIEW_WIDTH in [env]); "full" takes
// the line out. Borderlands 2 VR 690 and 699: the crosshair right of where the gun shoots.
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-picturewidth-'));
const files = new Map();
globalThis.__gv = {FileSystem: {exists: p => files.has(p), readFile: p => files.get(p), writeFile: (p, t) => files.set(p, t)}, notes: []};
const remote = readFileSync(join(source, 'remote.js'), 'utf8');
const envWith = remote.slice(remote.indexOf('export function envWith('), remote.indexOf('\n}\n', remote.indexOf('export function envWith(')) + 3);
writeFileSync(join(temp, 'picturewidth.mjs'), readFileSync(join(source, 'picturewidth.js'), 'utf8')
  .replace("import {FileSystem} from '@ps5-react/core';", 'const {FileSystem} = globalThis.__gv;')
  .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = t => globalThis.__gv.notes.push(t);")
  .replace("import {envWith} from './remote.js';", envWith));
const {nextPictureWidth, pictureWidth, pictureWidthWords, pictureWidthIn, withPictureWidth, PICTURE_WIDTHS} = await import(join(temp, 'picturewidth.mjs'));

let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
const ini = '/data/ghostvr/games/FAKE79012/entry.ini';
const plain = '[game]\nid = FAKE79012\n\n[env]\nMESA_VK_WSI_HEADLESS_SWAPCHAIN=true\nPW_PS5XR_RENDER_SCALE=0.85\n';
files.set(ini, plain);
expect('a new tile: full, no line', pictureWidth('FAKE79012') === null && pictureWidthWords(null) === 'full');
const seen = [];
for (let i = 0; i < PICTURE_WIDTHS.length; i++) {
  seen.push(nextPictureWidth('FAKE79012'));
  const text = files.get(ini), lines = text.split('\n').filter(l => l.startsWith('PW_PS5XR_VIEW_WIDTH='));
  const next = PICTURE_WIDTHS[(i + 1) % PICTURE_WIDTHS.length];
  if (seen[i] !== next || pictureWidth('FAKE79012') !== next || lines.length !== (next ? 1 : 0) || (next && lines[0] !== `PW_PS5XR_VIEW_WIDTH=${next}`)) expect(`step ${i + 1}: ${next}`, false);
}
expect('every step writes one line in [env], then full again as it was', files.get(ini) === plain);
expect('one step back from full is the narrowest', nextPictureWidth('FAKE79012', -1) === 0.75 && files.get(ini).includes('PW_PS5XR_RENDER_SCALE=0.85'));
// PS5XR takes only these (xr_instance.c: 0.6 up to 1), so no step may be one it leaves out
const runtime = readFileSync(join(here, '../../pc/ps5xr/runtime/src/xr_instance.c'), 'utf8');
const least = Number(/cfg_float\("view_width", 1\.0f\);\s*inst->view_width = width >= ([\d.]+)f/.exec(runtime)?.[1]);
expect('PS5XR takes every step', least > 0 && PICTURE_WIDTHS.every(w => w === null || (w >= least && w < 1)));
expect('88 % in words and back', pictureWidthWords(0.88) === '88%' && pictureWidthIn(withPictureWidth(plain, 0.88)) === 0.88);
expect('a line that is no share is none', pictureWidthIn('[env]\nPW_PS5XR_VIEW_WIDTH=wide\n') === null && pictureWidthIn('PW_PS5XR_VIEW_WIDTH=1.4') === null);
let threw = false;
try { nextPictureWidth('FAKE79099'); } catch { threw = true; }
expect('no tile yet: says so', threw);
console.log(failed ? `picture width: ${failed} failed` : 'picture width: all passed');
process.exit(failed ? 1 : 0);
