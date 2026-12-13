// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Games the player adds by name (Settings > Add a game that isn't listed): their keys, names, the type an
// install gives them, and the catalog finding them like its own games.
import {mkdirSync, mkdtempSync, readFileSync, writeFileSync, existsSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const src = join(here, '../../app/ghost-vr/src');
const temp = mkdtempSync(join(tmpdir(), 'gv-custom-'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const url = name => pathToFileURL(join(temp, name)).href;
globalThis.__fs = {readFile: p => readFileSync(p, 'utf8'), writeFile: (p, t) => { mkdirSync(dirname(p), {recursive: true}); writeFileSync(p, t); },
  exists: existsSync, mkdir: (p, o) => mkdirSync(p, o), dataDir: temp};
writeFileSync(join(temp, 'core.mjs'), 'export const FileSystem = globalThis.__fs, Platform = {OS: "test"};');
writeFileSync(join(temp, 'state.mjs'), readFileSync(join(src, 'data/state.js'), 'utf8').replace("'@ps5-react/core'", `'${url('core.mjs')}'`));
writeFileSync(join(temp, 'works.mjs'), 'export const playersSayWorks = () => false, worksVersion = () => 0;');
writeFileSync(join(temp, 'theme.mjs'), "export const TYPE_ORDER = ['openvr'], LIST_TYPES = {};");
writeFileSync(join(temp, 'catalog.json'), JSON.stringify({games: [{k: 'steam:1', n: 'Listed', t: 'openvr', i: {steam: 1}}], built: 'x'}));
writeFileSync(join(temp, 'index.mjs'), readFileSync(join(src, 'catalog/index.js'), 'utf8')
  .replace("import data from './catalog.json';", `import data from '${url('catalog.json')}' with {type: 'json'};`)
  .replace("'../theme.js'", `'${url('theme.mjs')}'`).replace("'../data/works.js'", `'${url('works.mjs')}'`)
  .replace("'../data/state.js'", `'${url('state.mjs')}'`));
const state = await import(url('state.mjs'));
const catalog = await import(url('index.mjs'));

const a = state.addCustomGame('  My Cool VR Game!  ');
expect('a key from the name, under pc:', a.k === 'pc:my-cool-vr-game' && a.n === 'My Cool VR Game!' && a.t === 'other');
const b = state.addCustomGame('My Cool VR Game');
expect('the same name again gets its own key', b.k === 'pc:my-cool-vr-game-2');
expect('no name, no game', state.addCustomGame('   ') === null);
expect('the catalog finds it by key', catalog.gameByKey(a.k)?.n === 'My Cool VR Game!' && catalog.gameByKey('steam:1')?.n === 'Listed');
state.setCustomType(a.k, 'uevr');
expect('an install gives it its VR method', catalog.gameByKey(a.k).t === 'uevr' && catalog.gameByKey(b.k).t === 'other');
state.setCustomType('steam:1', 'openxr');
expect('a catalog game is left as it is', catalog.gameByKey('steam:1').t === 'openvr');
expect('the key fits the report server\'s pattern', /^(steam|ps4|ps5|vive|meta|quest|mod|pc):[\w.-]{1,80}$/.test(a.k));
console.log(failed ? `custom: ${failed} failed` : 'custom: all passed');
process.exit(failed ? 1 : 0);
