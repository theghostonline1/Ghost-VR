// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The free-space guard before big writes (app/ghost-vr/src/data/drives.js needSpace): kit036's runtime (~515 MB of zips,
// unpacked beside its place) and the app update say how much they need and how much is free, instead of failing half
// written. Unknown free space passes (the call can't be answered on every drive).
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const temp = mkdtempSync(join(tmpdir(), 'gv-space-'));
let free = 0;
globalThis.__space = {FileSystem: {diskUsage: path => { if (free < 0) throw new Error('no'); return {free, total: 825 * 1024 ** 3}; }, exists: () => false}};
writeFileSync(join(temp, 'drives.mjs'), readFileSync(join(here, '../../app/ghost-vr/src/data/drives.js'), 'utf8')
  .replace("import {FileSystem} from '@ps5-react/core';", 'const {FileSystem} = globalThis.__space;')
  .replace("import {ON_CONSOLE} from './console.js';", 'const ON_CONSOLE = true;')
  .replace("import {DATA_DIR, prefs, setPref} from './state.js';", "const DATA_DIR = '/data/ghostvr', prefs = {}, setPref = () => {};"));
const {needSpace} = await import(join(temp, 'drives.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const said = fn => { try { fn(); return ''; } catch (error) { return error.message; } };
const MB = 1024 * 1024;
free = 300 * MB;
const words = said(() => needSpace('/data/ghostvr', 515 * MB * 3, 'Ghost VR’s PC runtime'));
expect('kit036 runtime with 300 MB free: the player is told what it needs and what is free',
  words === 'Not enough free space for Ghost VR’s PC runtime: it needs about 1545 MB and 300 MB is free. Free some space and try again.');
free = 4096 * MB;
expect('enough space: no error', said(() => needSpace('/data/ghostvr', 1545 * MB, 'x')) === '');
free = -1;
expect('free space unknown: no error', said(() => needSpace('/data/ghostvr', 1545 * MB, 'x')) === '');
console.log(failed ? `${failed} failed` : 'all passed');
process.exit(failed ? 1 : 0);
