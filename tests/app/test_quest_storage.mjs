// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A Quest game's own data folders (app/ghost-vr/src/data/queststorage.js): what the player put beside the APK is found
// at the headset's paths Venture looks in. The lookups run through prospero-win's own link table code (kit012's
// pw_wine_cwd.c, quest_link_lookup.c) when its sources are on this Mac. Port0r's Virtua Cop, report 647: Download/vcop.zip.
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync, truncateSync, writeFileSync} from 'node:fs';
import {spawnSync} from 'node:child_process';
import {tmpdir} from 'node:os';
import {dirname, join, resolve} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {remove} from './realremove.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const temp = mkdtempSync(join(tmpdir(), 'gv-quest-storage-'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const data = join(temp, 'data'), prefixes = join(temp, 'prefixes');
globalThis.__gv = {data, notes: [], blind: new Set(), fs: {
  readDir: path => {
    if (globalThis.__gv.blind.has(path)) throw new Error('EACCES');
    return readdirSync(path).map(name => { const at = statSync(join(path, name)); return {name, isDirectory: at.isDirectory(), size: at.size}; });
  },
  exists: existsSync, chmod: chmodSync, mkdir: (path, options) => mkdirSync(path, options), readFile: path => readFileSync(path, 'utf8'),
  remove, removeTree: path => rmSync(path, {recursive: true}), rename: renameSync, writeFile: (path, body) => writeFileSync(path, body),
}};
writeFileSync(join(temp, 'queststorage.mjs'), readFileSync(join(here, '../../app/ghost-vr/src/data/queststorage.js'), 'utf8')
  .replace("import {FileSystem} from '@ps5-react/core';", 'const FileSystem = globalThis.__gv.fs;')
  .replace("import {DATA_DIR, note} from './state.js';", 'const DATA_DIR = globalThis.__gv.data, note = text => globalThis.__gv.notes.push(text);'));
const {refreshQuestStorage, questTile, questFolders, dataLinks, LINK_TABLE, MAX_LINKS, FILE_LINKS, SMALL_FILE} = await import(pathToFileURL(join(temp, 'queststorage.mjs')).href);

const refs = process.env.KIT012_SRC || join(here, '../../../pcvr/refs/kit012-src');
const lookup = join(temp, 'lookup');
let real = existsSync(join(refs, 'pw_wine_cwd.c'));
if (real) {
  const cc = spawnSync('cc', ['-o', lookup, '-Dst_mtim=st_mtimespec', '-Dst_ctim=st_ctimespec', `-I${refs}`, join(here, 'quest_link_lookup.c'), join(refs, 'pw_wine_cwd.c')]);
  if (cc.status !== 0) { console.log(String(cc.stderr)); expect('the link table code builds', false); real = false; }
} else console.log('     (no kit012 sources: the links are followed by this test\'s own reader)');
// One process a call, as one start of the game: its tables are read afresh.
const find = path => {
  if (real) { const at = spawnSync(lookup, [path]).stdout.toString().trim(); return at === '-' ? at : resolve(at); }
  const parts = path.split('/').slice(1);
  let at = '';
  for (const part of parts) {
    const row = existsSync(`${at}/${part}`) || !existsSync(`${at}/${LINK_TABLE}`) ? null
      : readFileSync(`${at}/${LINK_TABLE}`, 'utf8').split('\n').map(line => line.split('\t')).find(([name]) => name === part);
    at = row ? resolve(at || '/', row[1]) : `${at}/${part}`;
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

// The game's big data files (671 The Thrill of the Fight 2, 634 Batman: Arkham Shadow): Venture copied each one before
// the game could start, behind a black screen, and from the beginning again after every close.
rmSync(`${data}/meta/account`, {force: true});
{
  const fight = `${data}/The Thrill of the Fight 2 -JF/com.fight`, view = `${fight}/.obb/local`;
  tile('FAKE79013', fight, 'com.fight');
  const bytes = (path, size) => { mkdirSync(dirname(path), {recursive: true}); writeFileSync(path, ''); truncateSync(path, size); };
  const plan = files => writeFileSync(`${fight}/plan.json`, JSON.stringify({package: 'com.fight', files: [{kind: 'apk', name: 'game.apk'}, ...files]}));
  const obb = 'main.8722962.com.fight.obb';
  bytes(`${fight}/game.apk`, SMALL_FILE * 2); bytes(`${fight}/${obb}`, SMALL_FILE * 3); bytes(`${fight}/tiny.bundle`, 100); bytes(`${fight}/Audio en.bundle`, SMALL_FILE);
  plan([{kind: 'obb', name: obb}, {kind: 'asset', name: 'tiny.bundle'}, {kind: 'asset', name: 'Audio en.bundle'}, {kind: 'asset', name: 'gone.bundle'}]);
  expect('before: no file where Venture looks, so it copies', find(`${view}/${obb}`) === '-');
  expect('its big files are noted', refreshQuestStorage(['FAKE79013'], prefixes).join() === 'FAKE79013 2 game files');
  expect('671: the expansion file is the player\'s own', find(`${view}/${obb}`) === `${fight}/${obb}`);
  expect('an asset with a space in its name too', find(`${view}/Audio en.bundle`) === `${fight}/Audio en.bundle`);
  expect('small files, missing ones and the APK are left to Venture', ['tiny.bundle', 'gone.bundle', 'game.apk'].every(name => find(`${view}/${name}`) === '-'));
  expect('the game can write there', (statSync(view).mode & 0o777) === 0o777 && (statSync(`${fight}/.obb`).mode & 0o777) === 0o777);
  // what a closed start left: half a copy, removed once the links have been there for a start
  bytes(`${fight}/.obb/.obb-d9623c9b7253`, SMALL_FILE); put(`${fight}/.obb/local.lock`, ''); put(`${fight}/.obb/.obb-mine`, 'x');
  refreshQuestStorage(['FAKE79013'], prefixes);
  expect('half a copy goes, nothing else does', !existsSync(`${fight}/.obb/.obb-d9623c9b7253`) && existsSync(`${fight}/.obb/local.lock`) && existsSync(`${fight}/.obb/.obb-mine`));
  // a copy that was finished gives way to the link (757: Venture copied it again a day later); a game update has another
  // name and another size
  rmSync(`${view}/${LINK_TABLE}`); bytes(`${view}/${obb}`, SMALL_FILE * 3); put(`${fight}/.obb/local.copies.json`, JSON.stringify({[obb]: {source: [1, 2, 3, 4, 5], copy: [1, 2, 3, 4, 5]}}));
  refreshQuestStorage(['FAKE79013'], prefixes);
  expect('757: a finished copy gives way to the player\'s own file', find(`${view}/${obb}`) === `${fight}/${obb}`);
  bytes(`${fight}/${obb}`, SMALL_FILE * 4);
  refreshQuestStorage(['FAKE79013'], prefixes);
  expect('an older version\'s copy gives way to the new file', find(`${view}/${obb}`) === `${fight}/${obb}`);
  rmSync(`${view}/${LINK_TABLE}`); bytes(`${view}/${obb}`, 50); put(`${fight}/.obb/local.copies.json`, JSON.stringify({[obb]: {source: [1], copy: [1, 2], written: true}}));
  refreshQuestStorage(['FAKE79013'], prefixes);
  expect('a file the game wrote to stays its own', statSync(`${view}/${obb}`).size === 50 && find(`${view}/${obb}`) === `${view}/${obb}`);
  // signing in to Meta: the same data for the new account, and back, with what the game has written
  put(`${data}/meta/account`, 'abcdef012345\n'); put(`${view}/bank.awb`, 'unpacked');
  refreshQuestStorage(['FAKE79013'], prefixes);
  expect('a sign-in takes the data along', !existsSync(view) && readFileSync(`${fight}/.obb/abcdef012345/bank.awb`, 'utf8') === 'unpacked'
    && statSync(`${fight}/.obb/abcdef012345/${obb}`).size === 50 && existsSync(`${fight}/.obb/abcdef012345.copies.json`) && !existsSync(`${fight}/.obb/local.copies.json`));
  expect('and links what it lacks', find(`${fight}/.obb/abcdef012345/Audio en.bundle`) === `${fight}/Audio en.bundle`);
  rmSync(`${data}/meta/account`);
  refreshQuestStorage(['FAKE79013'], prefixes);
  expect('signing out too', existsSync(`${view}/bank.awb`) && !existsSync(`${fight}/.obb/abcdef012345`) && find(`${view}/Audio en.bundle`) === `${fight}/Audio en.bundle`);
  // Batman: 88 asset files, more than Wine keeps links for: the biggest
  const many = Array.from({length: 88}, (_, i) => `scene_${String(i).padStart(2, '0')}_assets_all.bundle`);
  many.forEach((name, i) => bytes(`${fight}/${name}`, SMALL_FILE + i));
  plan(many.map(name => ({kind: 'asset', name})));
  rmSync(`${fight}/.obb`, {recursive: true});
  refreshQuestStorage(['FAKE79013'], prefixes);
  const lines = readFileSync(`${view}/${LINK_TABLE}`, 'utf8').trim().split('\n');
  expect('634: the biggest files get the links Wine can keep, with those its data folders leave', dataLinks(`${prefixes}/fake79013`, 'com.fight') === 0 &&
    lines.length === FILE_LINKS + MAX_LINKS && lines[0].startsWith('scene_87_') && readFileSync(`${view}/${LINK_TABLE}`).length < 4096);
  expect('634: and the last of them is found', find(`${view}/${many[88 - FILE_LINKS - MAX_LINKS]}`) === `${fight}/${many[88 - FILE_LINKS - MAX_LINKS]}`);
  // a game with data folders: theirs first, the files get the rest
  ['Download', 'Mods', 'Saves'].forEach(name => put(`${fight}/${name}/a.txt`));
  refreshQuestStorage(['FAKE79013'], prefixes);
  expect('data folders take theirs out of the files\' share', dataLinks(`${prefixes}/fake79013`, 'com.fight') === 3 &&
    readFileSync(`${view}/${LINK_TABLE}`, 'utf8').trim().split('\n').length === FILE_LINKS + MAX_LINKS - 3);
  ['Download', 'Mods', 'Saves'].forEach(name => rmSync(`${fight}/${name}`, {recursive: true}));
  plan([]);
  refreshQuestStorage(['FAKE79013'], prefixes);
  expect('no data files: no links', !existsSync(`${view}/${LINK_TABLE}`));
}
// 757 Puzzling Places: 38 expansion files (9.9 GB) beside the APK. Its first starts had no links (the app laid them at its
// next start), so Venture copied them in name order; a day later the links left out the 3 copies it had finished and the
// 5 smallest (30 links), and Venture copied all 8 again, 47 s of black screen until the player closed it at the 8th.
{
  const places = `${data}/Puzzling Places v786+2.4.1 -NIF/com.RealitiesIO.puzzlingPlaces`, view = `${places}/.obb/local`, pkg = 'com.RealitiesIO.puzzlingPlaces';
  const sizes = {'1932 Certo camera': 121631833, 'A Sunny Stroll in Barcelos': 315966806, 'A lively Christmas on Fell Street': 413001397,
    'Biarritz Lighthouse': 210920479, 'Blue Temple': 159006577, 'Cherry Blossom': 395304269, 'Christmas on Fell Street': 412948952,
    'Coast of Basques': 192007797, 'Cozy Corner': 347715321, 'Dance of the Damned': 413947710, 'Draculas Dinner': 158559767,
    'Driving Home for Christmas': 367652161, 'Fortress of Amberd': 169431122, 'Garni Temple': 157378540, 'Geghard Monastery': 172342181,
    'Holiday Special 2021': 429303552, 'Karashibori Furisode Kimono': 144514127, 'Khor Virap Monastery': 163008442,
    'Kushi Yaki Restaurant': 144871547, 'Le Mont-Saint-Michel': 217178562, 'Lunar New Year Special 2023': 146099217,
    'Pedley Street Arch': 187285040, 'Persian Garden': 329544863, 'Port Vieux Neighbourhood': 203785253, 'Return to Hrad Valdstejn': 359483049,
    'Tatev Monastery': 162109687, 'The Billiards Room': 161074031, 'The Drawing Room': 159753877, 'The Football Night': 365511380,
    'The Haunted House': 176521219, 'The Royal Wedding': 418264937, 'The Stables': 159502712, 'The Upper Vestibule': 158463313,
    'The Wave': 176627497, 'Tiny Glade - Summer to Winter': 358203278, 'Union Pacific Railroad Car': 159350291, 'Visiting Wat Arun': 463974347,
    'Wazir Khan Day and Night': 361362642};
  const names = Object.keys(sizes).map(name => `${name}_Motif.obb`);
  // the same order by size, a thousandth of each (truncate makes them sparse anyway)
  const bytes = (path, size) => { mkdirSync(dirname(path), {recursive: true}); writeFileSync(path, ''); truncateSync(path, size); };
  tile('FAKE79007', places, pkg);
  bytes(`${places}/${pkg}.apk`, SMALL_FILE);
  names.forEach(name => bytes(`${places}/${name}`, SMALL_FILE + Math.round(sizes[name.replace('_Motif.obb', '')] / 1000)));
  writeFileSync(`${places}/plan.json`, JSON.stringify({source: 'import', package: pkg, files: [{kind: 'apk', name: `${pkg}.apk`}, ...names.map(name => ({kind: 'asset', name}))]}));
  // what the first starts left: three whole copies in Venture's record, and half of a fourth
  const done = ['1932 Certo camera_Motif.obb', 'A Sunny Stroll in Barcelos_Motif.obb', 'A lively Christmas on Fell Street_Motif.obb'];
  done.forEach(name => bytes(`${view}/${name}`, statSync(`${places}/${name}`).size));
  bytes(`${view}/Biarritz Lighthouse_Motif.obb`, 1000);
  put(`${places}/.obb/local.copies.json`, JSON.stringify(Object.fromEntries(done.map(name => [name, {source: [1, 2, 3, 4, 5], copy: [1, 6, 3, 4, 5]}]))));
  expect('757: its files are noted', refreshQuestStorage(['FAKE79007'], prefixes).join() === `FAKE79007 ${names.length} game files`);
  const table = readFileSync(`${view}/${LINK_TABLE}`, 'utf8');
  expect('757: every one of the 38 has its link, in a table Wine reads whole', table.trim().split('\n').length === 38 && Buffer.byteLength(table) < 4000);
  expect('757: Venture finds each one the player\'s own, so it copies none', names.every(name => find(`${view}/${name}`) === `${places}/${name}`));
  expect('757: the copies are gone, Venture\'s record stays', done.every(name => !existsSync(`${view}/${name}`)) && existsSync(`${places}/.obb/local.copies.json`));
}
rmSync(temp, {recursive: true, force: true});
console.log(failed ? `${failed} failed` : `quest storage: all passed${real ? ' (through kit012\'s link code)' : ''}`);
process.exit(failed ? 1 : 0);
