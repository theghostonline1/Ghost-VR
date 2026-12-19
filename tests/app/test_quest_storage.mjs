// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A Quest game's own data folders (app/ghost-vr/src/data/queststorage.js): what the player put beside the APK is found
// at the headset's paths Venture looks in. The lookups run through prospero-win's own link table code (kit012's
// pw_wine_cwd.c, quest_link_lookup.c) when its sources are on this Mac. Port0r's Virtua Cop, report 647: Download/vcop.zip.
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync} from 'node:fs';
import {spawnSync} from 'node:child_process';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const temp = mkdtempSync(join(tmpdir(), 'gv-quest-storage-'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const data = join(temp, 'data'), prefixes = join(temp, 'prefixes');
globalThis.__gv = {data, notes: [], blind: new Set(), fs: {
  readDir: path => {
    if (globalThis.__gv.blind.has(path)) throw new Error('EACCES');
    return readdirSync(path).map(name => ({name, isDirectory: statSync(join(path, name)).isDirectory()}));
  },
  exists: existsSync, chmod: chmodSync, mkdir: (path, options) => mkdirSync(path, options), readFile: path => readFileSync(path, 'utf8'),
  remove: path => rmSync(path, {recursive: true, force: true}), writeFile: (path, body) => writeFileSync(path, body),
}};
writeFileSync(join(temp, 'queststorage.mjs'), readFileSync(join(here, '../../app/ghost-vr/src/data/queststorage.js'), 'utf8')
  .replace("import {FileSystem} from '@ps5-react/core';", 'const FileSystem = globalThis.__gv.fs;')
  .replace("import {DATA_DIR, note} from './state.js';", 'const DATA_DIR = globalThis.__gv.data, note = text => globalThis.__gv.notes.push(text);'));
const {refreshQuestStorage, questTile, questFolders, LINK_TABLE, MAX_LINKS} = await import(pathToFileURL(join(temp, 'queststorage.mjs')).href);

const refs = process.env.KIT012_SRC || join(here, '../../../pcvr/refs/kit012-src');
const lookup = join(temp, 'lookup');
let real = existsSync(join(refs, 'pw_wine_cwd.c'));
if (real) {
  const cc = spawnSync('cc', ['-o', lookup, '-Dst_mtim=st_mtimespec', '-Dst_ctim=st_ctimespec', `-I${refs}`, join(here, 'quest_link_lookup.c'), join(refs, 'pw_wine_cwd.c')]);
  if (cc.status !== 0) { console.log(String(cc.stderr)); expect('the link table code builds', false); real = false; }
} else console.log('     (no kit012 sources: the links are followed by this test\'s own reader)');
// One process a call, as one start of the game: its tables are read afresh.
const find = path => {
  if (real) return spawnSync(lookup, [path]).stdout.toString().trim();
  const parts = path.split('/').slice(1);
  let at = '';
  for (const part of parts) {
    const row = existsSync(`${at}/${part}`) || !existsSync(`${at}/${LINK_TABLE}`) ? null
      : readFileSync(`${at}/${LINK_TABLE}`, 'utf8').split('\n').map(line => line.split('\t')).find(([name]) => name === part);
    at = row ? row[1] : `${at}/${part}`;
  }
  return existsSync(at) ? at : '-';
};
const put = (path, body = 'x') => { mkdirSync(dirname(path), {recursive: true}); writeFileSync(path, body); };
const tile = (title, home, pkg) => {
  put(`${data}/games/${title}/entry.ini`, `[game]\nid = ${title}\nprofile = ${title.toLowerCase()}\nmethod = quest\nargs = --runtime-worker --game "Z:${home.replace(/\//g, '\\')}" --log "Z:${home.replace(/\//g, '\\')}\\venture.log"\n`);
  put(`${home}/plan.json`, JSON.stringify({source: 'import', package: pkg, files: []}));
};
const storage = (title, account, pkg) => `${prefixes}/${title.toLowerCase()}/drive_c/users/prospero/AppData/Local/Venture/data/users/${account}/${pkg}`;

// 647: the zips the player copied to Download, as the headset names them.
const cop = `${data}/games/Virtua.Cop.Port0rVR`, copPkg = 'com.port0r.copvr';
tile('FAKE79009', cop, copPkg);
put(`${cop}/ghostvr.json`, '{}'); put(`${cop}/Port0r-CopVR.apk`); put(`${cop}/Download/vcop.zip`, 'rom'); put(`${cop}/Download/model1io2.zip`);
mkdirSync(`${cop}/.obb/local`, {recursive: true});
const local = storage('FAKE79009', 'local', copPkg);
expect('before: the game finds no Download/vcop.zip (report 647)', find(`${local}/external/Download/vcop.zip`) === '-');
const shown = refreshQuestStorage(['FAKE79009', 'FAKE79001'], prefixes);
expect('the tile\'s Download folder is shown, and noted', shown.join() === 'FAKE79009 Download' && globalThis.__gv.notes.at(-1) === 'quest storage: FAKE79009 Download');
expect('Download/vcop.zip is the player\'s file', find(`${local}/external/Download/vcop.zip`) === `${cop}/Download/vcop.zip`);
expect('and model1io2.zip', find(`${local}/external/Download/model1io2.zip`) === `${cop}/Download/model1io2.zip`);
put(`${cop}/Download/late.zip`);
expect('a file added later is there without Ghost VR', find(`${local}/external/Download/late.zip`) === `${cop}/Download/late.zip`);
expect('a file that isn\'t there isn\'t', find(`${local}/external/Download/none.zip`) === '-');
expect('our own files are not shown', find(`${local}/external/.obb`) === '-' && find(`${local}/external/plan.json`) === '-');
const table = `${local}/external/${LINK_TABLE}`, made = statSync(table).mtimeMs;
refreshQuestStorage(['FAKE79009'], prefixes);
expect('nothing is written again when nothing changed', statSync(table).mtimeMs === made);

// Venture's folders from a start before (create_directories in its process.cpp) and the game's own empty Download
rmSync(table);
for (const dir of ['files', 'external-data/files', `external/Android/obb/${copPkg}`, 'external/Download/Port0r']) mkdirSync(`${local}/${dir}`, {recursive: true});
refreshQuestStorage(['FAKE79009'], prefixes);
expect('an empty folder the game made gives way', find(`${local}/external/Download/vcop.zip`) === `${cop}/Download/vcop.zip`);
expect('Venture\'s own folders stay', existsSync(`${local}/external/Android/obb/${copPkg}`) && existsSync(`${local}/external-data/files`));

// A folder the game filled: nothing of it is hidden or lost, and what it lacks is added.
rmSync(table);
put(`${local}/external/Download/settings.cfg`, 'mine'); put(`${local}/external/Download/vcop.zip`, 'old');
refreshQuestStorage(['FAKE79009'], prefixes);
expect('a file the game has stays its own', readFileSync(`${local}/external/Download/settings.cfg`, 'utf8') === 'mine' && find(`${local}/external/Download/vcop.zip`) === `${local}/external/Download/vcop.zip`);
expect('what it lacks comes from the player\'s folder', find(`${local}/external/Download/model1io2.zip`) === `${cop}/Download/model1io2.zip`);

// A folder that can't be read is not taken for an empty one.
const locked = `${local}/external/Saves`;
put(`${cop}/Saves/a.sav`); put(`${locked}/game.sav`, 'kept');
globalThis.__gv.blind.add(locked);
refreshQuestStorage(['FAKE79009'], prefixes);
expect('a folder that can\'t be read is left alone', readFileSync(`${locked}/game.sav`, 'utf8') === 'kept');
globalThis.__gv.blind.clear();

// Taken away again: the link goes, the game's files stay.
rmSync(`${cop}/Download`, {recursive: true}); rmSync(`${cop}/Saves`, {recursive: true});
refreshQuestStorage(['FAKE79009'], prefixes);
expect('a folder the player removed is no longer shown', find(`${local}/external/Download/model1io2.zip`) === '-' && readFileSync(`${locked}/game.sav`, 'utf8') === 'kept');

// Signed in to Meta: that account's storage too.
put(`${data}/meta/account`, '0123456789ab\n'); put(`${cop}/Download/vcop.zip`);
refreshQuestStorage(['FAKE79009'], prefixes);
expect('a signed-in account\'s storage has it too', find(`${storage('FAKE79009', '0123456789ab', copPkg)}/external/Download/vcop.zip`) === `${cop}/Download/vcop.zip`);

// Other shapes: the APK moved into its <package> folder, a phone's Android tree, a port's folder, a lower-case download.
const quake = `${data}/games/Port`, pkg = 'com.team.port', home = `${quake}/${pkg}`;
tile('FAKE79010', home, pkg);
put(`${quake}/ghostvr.json`, '{}'); put(`${home}/main.obb`); put(`${quake}/JKXR/base/assets0.pk3`); put(`${quake}/download/a.zip`);
put(`${quake}/Android/data/${pkg}/files/config.txt`); put(`${quake}/Android/media/${pkg}/pic.png`); put(`${quake}/Android/obb/${pkg}/main.obb`);
refreshQuestStorage(['FAKE79010'], prefixes);
const port = storage('FAKE79010', 'local', pkg);
expect('the game\'s top folder is known when the APK is below it', questTile('FAKE79010').homes.join() === [quake, home].join());
expect('a port\'s own folder', find(`${port}/external/JKXR/base/assets0.pk3`) === `${quake}/JKXR/base/assets0.pk3`);
expect('download is Android\'s Download', find(`${port}/external/Download/a.zip`) === `${quake}/download/a.zip`);
expect('Android/data/<package> where Venture keeps it', find(`${port}/external-data/files/config.txt`) === `${quake}/Android/data/${pkg}/files/config.txt`);
expect('Android/media too, and the expansion files left to Venture', find(`${port}/external/Android/media/${pkg}/pic.png`) === `${quake}/Android/media/${pkg}/pic.png` && find(`${port}/external/Android/obb`) === '-');
expect('the package\'s folder is not shown', !questFolders([quake, home], pkg).some(({from}) => from === home));

// Many folders with long names: a table the reader reads whole.
const many = `${data}/games/${'A long game folder name '.repeat(5).trim()}`;
tile('FAKE79011', many, 'com.many');
for (let i = 0; i < 40; i++) put(`${many}/Folder ${String(i).padStart(2, '0')} ${'n'.repeat(40)}/x`);
refreshQuestStorage(['FAKE79011'], prefixes);
const big = readFileSync(`${storage('FAKE79011', 'local', 'com.many')}/external/${LINK_TABLE}`, 'utf8');
expect('a table stays under the 4096 bytes Wine reads, with whole lines', big.length < 4096 && big.endsWith('\n') && big.split('\n').length - 1 <= MAX_LINKS);
put(`${data}/games/FAKE79012/entry.ini`, '[game]\nmethod = openvr\nargs = --game "Z:\\x"\n');
expect('a PC tile is left alone', questTile('FAKE79012') === null && refreshQuestStorage(['FAKE79012'], prefixes).length === 0);
rmSync(temp, {recursive: true, force: true});
console.log(failed ? `${failed} failed` : `quest storage: all passed${real ? ' (through kit012\'s link code)' : ''}`);
process.exit(failed ? 1 : 0);
