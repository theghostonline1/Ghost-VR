// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The updater's version order and SHA256SUMS reading (app/ghost-vr/src/data/update.js).
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const temp = mkdtempSync(join(tmpdir(), 'gv-update-'));
writeFileSync(join(temp, 'update.mjs'), readFileSync(join(here, '../../app/ghost-vr/src/data/update.js'), 'utf8')
  .replace("import {Archives, Downloads, FileSystem, Http, Platform} from '@ps5-react/core';", "const Platform = {OS: 'mac'};")
  .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/x', note = () => {};")
  .replace("import {TGOVR_PAYLOADS} from './tgovr.js';", "const TGOVR_PAYLOADS = [];")
  .replace("import {showToast} from '../app/events.js';", 'const showToast = () => {};')
  .replace("import {needSpace} from './drives.js';", "const needSpace = () => {};")
  .replace("import {tool} from './engine.js';", "const tool = () => {};")
  .replace("import {VERSION} from '../version.js';", "const VERSION = '0.9.0';"));
const {isNewer, parseSums} = await import(join(temp, 'update.mjs'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
expect('the same beta is not newer', !isNewer('v0.9.0-beta', '0.9.0'));
expect('1.0.0 is newer than the last beta', isNewer('v1.0.0', '0.9.10') && !isNewer('v0.9.10-beta', '1.0.0'));
expect('a later beta is newer', isNewer('v0.9.1-beta', '0.9.0') && isNewer('v0.10.0-beta', '0.9.0'));
expect('two-digit patch: 0.9.11-beta after 0.9.10', isNewer('v0.9.11-beta', '0.9.10') && !isNewer('v0.9.11-beta', '0.9.11') && !isNewer('v0.9.10-beta', '0.9.11'));
expect('the full release is newer', isNewer('v1.0.0', '0.9.0'));
expect('an older one is not', !isNewer('v0.8.9', '0.9.0'));
const sums = parseSums(`${'a'.repeat(64)}  Ghost-VR-PPSA99480.zip\n${'B'.repeat(64)} *tgovr.elf\nnot a line\n`);
expect('SHA256SUMS read', sums['Ghost-VR-PPSA99480.zip'] === 'a'.repeat(64) && sums['tgovr.elf'] === 'b'.repeat(64) && Object.keys(sums).length === 2);
console.log(failed ? `update: ${failed} failed` : 'update: all passed');
process.exit(failed ? 1 : 0);
