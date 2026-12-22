// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The console scan (app/ghost-vr/src/data/console.js) against the real catalog: PS4 games by title ID,
// and one the catalog has no ID for (The Last Guardian VR Demo, 11-03) by the name in its param.sfo,
// which gv-tool reads once per ID; a game that isn't a VR game stays out.
import {mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync, existsSync, unlinkSync, readdirSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const app = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src');
const temp = mkdtempSync(join(tmpdir(), 'gv-console-'));
const root = join(temp, 'console');
const stubs = join(temp, 'stubs');
mkdirSync(stubs);
const at = path => join(root, path);
for (const id of ['CUSA12392', 'CUSA77777', 'CUSA88888', 'PPSA99480']) mkdirSync(at(`/user/app/${id}`), {recursive: true});
const catalog = JSON.parse(readFileSync(join(app, 'catalog/catalog.json'), 'utf8'));
const versions = catalog.games.flatMap(game => [game, ...(game.v || [])]);
const byPs4 = new Map(versions.flatMap(game => (game.i?.ps4 || []).map(id => [id, game])));
globalThis.__gv = {
  versions, byPs4, calls: [],
  fs: {
    readDir: path => readdirSync(at(path), {withFileTypes: true}).map(entry => ({name: entry.name, isDirectory: entry.isDirectory()})),
    readFile: path => readFileSync(at(path), 'utf8'),
    writeFile: (path, text) => { mkdirSync(dirname(at(path)), {recursive: true}); writeFileSync(at(path), text); },
    remove: path => unlinkSync(at(path)),
    exists: path => existsSync(at(path)),
  },
  // gv-tool titles: the names in the two unknown games' param.sfo
  tool: async (verb, args) => {
    globalThis.__gv.calls.push([verb, args.ids]);
    globalThis.__gv.fs.writeFile(args.out, JSON.stringify({CUSA77777: 'The Last Guardian™ VR Demo', CUSA88888: 'Some Flat Game'}));
    return {count: 2};
  },
};
const files = {
  'core.mjs': "export const FileSystem = globalThis.__gv.fs, Platform = {OS: 'ps5'};",
  'catalog.mjs': `export const VERSIONS = globalThis.__gv.versions, isPs4 = game => game.t === 'psvr',
    gameByPs4 = id => globalThis.__gv.byPs4.get(id) || null, gameByPs5 = id => globalThis.__gv.versions.find(game => game.i?.ps5?.includes(id)) || null,
    gameByKey = key => globalThis.__gv.versions.find(game => game.k === key) || null,
    familyOf = game => [game], hasFlag = () => false, isConsoleGame = () => true;`,
  'engine.mjs': 'export const tool = (...args) => globalThis.__gv.tool(...args);',
  'state.mjs': "export const DATA_DIR = '/data/ghostvr', note = () => {};",
};
for (const [name, text] of Object.entries(files)) writeFileSync(join(stubs, name), text);
const url = name => pathToFileURL(join(stubs, name)).href;
const code = readFileSync(join(app, 'data/console.js'), 'utf8')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'../catalog/index.js'", `'${url('catalog.mjs')}'`)
  .replace("'./engine.js'", `'${url('engine.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("import APPS from './apps.json';", `import APPS from '${pathToFileURL(join(app, 'data/apps.json')).href}' with {type: 'json'};`);
writeFileSync(join(stubs, 'console.mjs'), code);
const {refreshInstalled} = await import(url('console.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };

const first = refreshInstalled();
expect('a PS4 game by its title ID', first.get('ps4:CUSA12431')?.id === 'CUSA12392');
expect('the unknown IDs go to gv-tool once', globalThis.__gv.calls.length === 1 && globalThis.__gv.calls[0][1] === 'CUSA77777 CUSA88888');
await new Promise(resolve => setTimeout(resolve, 10));
const second = refreshInstalled();
expect('a game the catalog has no ID for, by its name', second.get('ps4:thelastguardianvrdemo')?.id === 'CUSA77777');
expect('a game that isn\'t in the catalog stays out', ![...second.values()].some(info => info.id === 'CUSA88888'));
expect('names are kept, so gv-tool isn\'t asked again', globalThis.__gv.calls.length === 1
  && JSON.parse(readFileSync(at('/data/ghostvr/titles.json'), 'utf8')).CUSA88888 === 'Some Flat Game');

rmSync(temp, {recursive: true, force: true});

// A mod's own app (data/apps.js) put in just now: in /data/homebrew and not on Home yet, as ShadowMount adds it once Ghost VR closes.
mkdirSync(at('/data/homebrew/PPSA73642/sce_sys'), {recursive: true});
writeFileSync(at('/data/homebrew/PPSA73642/sce_sys/param.json'), '{"titleId": "PPSA73642"}');
const fresh = refreshInstalled().get('ps5:PPSA73642');
expect('an app Ghost VR just put in counts as here, waiting for Home', fresh?.id === 'PPSA73642' && fresh.kind === 'ps5' && fresh.fresh === true);
mkdirSync(at('/user/app/PPSA73642'), {recursive: true});
expect('and once Home has it, as any PS5 game', refreshInstalled().get('ps5:PPSA73642')?.fresh === undefined);
console.log(failed ? `console: ${failed} failed` : 'console: all passed');
process.exit(failed ? 1 : 0);
