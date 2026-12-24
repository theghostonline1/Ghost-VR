// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The updater (app/ghost-vr/src/data/update.js): its version order and SHA256SUMS reading, and a whole update run
// against stand-in drives. /data and /user are folders of the Mac's disk, /mnt/usb0 is a real exFAT disk image
// (hdiutil, when there is one), so a rename from one to the other fails in the Mac's own kernel with EXDEV as it
// does on the console. The stand-in FileSystem also refuses a rename between two of its mounts, as FreeBSD does
// between two mounts of one filesystem (nullfs), and words its errors as ps5-react's host_api.cpp does.
// GV_UPDATE_JS=<file> runs the same checks on another update.js (an older one, to see them fail).
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, statSync, unlinkSync, writeFileSync, cpSync} from 'node:fs';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(process.env.GV_UPDATE_JS || join(here, '../../app/ghost-vr/src/data/update.js'), 'utf8');
const temp = mkdtempSync(join(tmpdir(), 'gv-update-'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };

// ---- the stand-in console -------------------------------------------------------------------------------------
const disk = join(temp, 'disk');
const mounts = {'/data': join(disk, 'data'), '/user': join(disk, 'user'), '/mnt/usb0': join(disk, 'usb0'), '/mnt/usb1': join(disk, 'usb1')};
for (const dir of Object.values(mounts)) mkdirSync(dir, {recursive: true});
let image = null;
try {
  execFileSync('hdiutil', ['create', '-size', '48m', '-fs', 'ExFAT', '-volname', 'GVRUSB', '-o', join(temp, 'usb.dmg'), '-quiet']);
  execFileSync('hdiutil', ['attach', '-nobrowse', '-mountpoint', mounts['/mnt/usb0'], join(temp, 'usb.dmg'), '-quiet']);
  image = mounts['/mnt/usb0'];
} catch {
  // no hdiutil: the stand-in's own mount rule says EXDEV
}
console.log(image ? 'usb0: a real exFAT image' : 'usb0: a folder (no hdiutil), the stand-in says EXDEV');

const mountOf = path => Object.keys(mounts).filter(root => path === root || path.startsWith(`${root}/`)).sort((a, b) => b.length - a.length)[0];
const real = path => {
  const root = mountOf(path);
  return root ? mounts[root] + path.slice(root.length) : join(disk, 'nowhere', path);
};
const strerror = {EXDEV: 'Cross-device link', ENOENT: 'No such file or directory', EROFS: 'Read-only file system', EPERM: 'Operation not permitted', ENOTEMPTY: 'Directory not empty', EEXIST: 'File exists'};
const fail = (verb, what, code) => { throw new Error(`fs.${verb} ${what}: ${strerror[code] || code}`); };
const readOnly = new Set(), noModes = new Set();
const guard = (verb, path, what = path) => { if (readOnly.has(mountOf(path))) fail(verb, what, 'EROFS'); };
const call = (verb, what, run) => { try { return run(); } catch (error) { if (error.code) fail(verb, what, error.code); throw error; } };
const FileSystem = {
  exists: path => existsSync(real(path)),
  readFile: path => call('readFile', path, () => readFileSync(real(path), 'utf8')),
  writeFile: (path, text) => { guard('writeFile', path); call('writeFile', path, () => writeFileSync(real(path), text)); },
  mkdir: (path, options) => { guard('mkdir', path); call('mkdir', path, () => mkdirSync(real(path), options)); },
  readDir: path => call('readDir', path, () => readdirSync(real(path), {withFileTypes: true}).map(entry => ({name: entry.name, isDirectory: entry.isDirectory(), isFile: entry.isFile()}))),
  remove: path => { guard('remove', path); call('remove', path, () => unlinkSync(real(path))); },
  removeTree: path => { guard('removeTree', path); call('removeTree', path, () => rmSync(real(path), {recursive: true, force: true})); },
  rename: (from, to) => {
    const what = `${from} -> ${to}`;
    guard('rename', from, what);
    guard('rename', to, what);
    // with the exFAT image the Mac's kernel says it for /mnt/usb0
    const kernel = image && [from, to].some(path => mountOf(path) === '/mnt/usb0');
    if (mountOf(from) !== mountOf(to) && !kernel) fail('rename', what, 'EXDEV');
    call('rename', what, () => renameSync(real(from), real(to)));
  },
  chmod: (path, mode) => {
    guard('chmod', path);
    if (noModes.has(mountOf(path))) fail('chmod', path, 'EPERM');
    call('chmod', path, () => chmodSync(real(path), mode));
  },
  diskUsage: () => ({free: 1e12, total: 2e12}),
};

// The release: a zip of the new app, its SHA256SUMS and the release list.
const release = join(temp, 'release');
mkdirSync(join(release, 'sce_sys'), {recursive: true});
mkdirSync(join(release, 'assets'), {recursive: true});
writeFileSync(join(release, 'eboot.bin'), 'eboot 1.4.11');
writeFileSync(join(release, 'sce_sys/param.json'), '{"contentVersion": "1.4.11"}');
writeFileSync(join(release, 'assets/new.txt'), 'new');
const zipBytes = Buffer.from('a stand-in zip: Archives.extract below lays the release folder out');
const zipSum = createHash('sha256').update(zipBytes).digest('hex');
const FEED = 'https://theghostonline.dev/api/v1/repos/theghostonline/Ghost-VR/releases?limit=10';
const feed = [{tag_name: 'v1.4.11', draft: false, assets: [
  {name: 'Ghost-VR-PPSA99480.zip', browser_download_url: 'https://example/zip', size: zipBytes.length},
  {name: 'SHA256SUMS', browser_download_url: 'https://example/sums', size: 100},
]}];
const response = (body, ok = true) => ({ok, status: ok ? 200 : 500, json: async () => JSON.parse(body), text: async () => body});
const Http = {request: async url => {
  if (url === FEED) return response(JSON.stringify(feed));
  if (url === 'https://example/sums') return response(`${zipSum}  Ghost-VR-PPSA99480.zip\n`);
  throw new Error(`no stand-in for ${url}`);
}};
let downloads = 0;
const Downloads = {enqueue: ({url, destination, sha256}) => ({done: (async () => {
  if (url !== 'https://example/zip' || sha256 !== zipSum) throw new Error(`unexpected download ${url}`);
  downloads += 1;
  writeFileSync(real(destination), zipBytes);
})()})};
// As ps5-react's archives.cpp: unpacks beside the destination (<destination>.extracting) and renames it in, with its
// receipt, files at 0666.
const Archives = {extract: ({sources, destination}) => ({done: (async () => {
  if (!existsSync(real(sources[0]))) throw new Error(`archives: ${sources[0]}: No such file or directory`);
  if (existsSync(real(destination))) throw new Error(`archives: ${destination}: File exists`);
  guard('extract', destination);
  const staging = `${destination}.extracting`;
  cpSync(release, real(staging), {recursive: true});
  writeFileSync(join(real(staging), '.ps5-react-receipt'), 'receipt');
  FileSystem.rename(staging, destination);
})()})};

const notes = [], toasts = [];
const core = join(temp, 'core.mjs');
globalThis.__gv = {FileSystem, Http, Downloads, Archives, note: line => notes.push(line), toast: text => toasts.push(text)};
writeFileSync(core, 'export const {FileSystem, Http, Downloads, Archives} = globalThis.__gv; export const Platform = {OS: "ps5"};');
let loads = 0;
async function load(version) {
  const file = join(temp, `update-${loads += 1}.mjs`);
  writeFileSync(file, source
    .replace(/import \{[^}]*\} from '@ps5-react\/core';/, `import {Archives, Downloads, FileSystem, Http, Platform} from '${pathToFileURL(core).href}';`)
    .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = line => globalThis.__gv.note(line);")
    .replace("import {TGOVR_PAYLOADS} from './tgovr.js';", 'const TGOVR_PAYLOADS = [];')
    .replace("import {showToast} from '../app/events.js';", 'const showToast = text => globalThis.__gv.toast(text);')
    .replace("import {needSpace} from './drives.js';", 'const needSpace = () => {};')
    .replace("import {tool} from './engine.js';", 'const tool = async () => {};')
    .replace("import {VERSION} from '../version.js';", `const VERSION = '${version}';`));
  return import(pathToFileURL(file).href);
}

const APP = 'PPSA99480';
function installApp(folder) {
  for (const root of ['/data/homebrew', '/mnt/usb0/homebrew', '/mnt/usb0/games', '/mnt/usb1/homebrew']) rmSync(real(root), {recursive: true, force: true});
  rmSync(real('/data/ghostvr'), {recursive: true, force: true});
  rmSync(real(`/user/app/${APP}`), {recursive: true, force: true});
  mkdirSync(real('/data/ghostvr'), {recursive: true});
  mkdirSync(real(`${folder}/sce_sys`), {recursive: true});
  mkdirSync(real(`${folder}/assets`), {recursive: true});
  writeFileSync(real(`${folder}/eboot.bin`), 'eboot 1.4.10');
  writeFileSync(real(`${folder}/sce_sys/param.json`), '{"contentVersion": "1.4.10"}');
  writeFileSync(real(`${folder}/assets/old.txt`), 'old');
  readOnly.clear();
  noModes.clear();
  notes.length = 0;
  toasts.length = 0;
  downloads = 0;
}
const linkTo = folder => { mkdirSync(real(`/user/app/${APP}`), {recursive: true}); writeFileSync(real(`/user/app/${APP}/mount.lnk`), `${folder}\n`); };
const text = path => (existsSync(real(path)) ? readFileSync(real(path), 'utf8') : null);
const leftover = folder => readdirSync(real(folder)).filter(name => name.startsWith('.'));

try {
  const {isNewer, parseSums, updateInBackground} = await load('0.9.0');
  expect('the same beta is not newer', !isNewer('v0.9.0-beta', '0.9.0'));
  expect('1.0.0 is newer than the last beta', isNewer('v1.0.0', '0.9.10') && !isNewer('v0.9.10-beta', '1.0.0'));
  expect('a later beta is newer', isNewer('v0.9.1-beta', '0.9.0') && isNewer('v0.10.0-beta', '0.9.0'));
  expect('two-digit patch: 0.9.11-beta after 0.9.10', isNewer('v0.9.11-beta', '0.9.10') && !isNewer('v0.9.11-beta', '0.9.11') && !isNewer('v0.9.10-beta', '0.9.11'));
  expect('the full release is newer', isNewer('v1.0.0', '0.9.0'));
  expect('an older one is not', !isNewer('v0.8.9', '0.9.0'));
  const sums = parseSums(`${'a'.repeat(64)}  Ghost-VR-PPSA99480.zip\n${'B'.repeat(64)} *tgovr.elf\nnot a line\n`);
  expect('SHA256SUMS read', sums['Ghost-VR-PPSA99480.zip'] === 'a'.repeat(64) && sums['tgovr.elf'] === 'b'.repeat(64) && Object.keys(sums).length === 2);
  void updateInBackground;

  // w11: the app on an exFAT USB drive, mounted by ShadowMount (mount.lnk).
  let usb = '/mnt/usb0/homebrew/PPSA99480';
  installApp(usb);
  linkTo(usb);
  let run = await load('1.4.10');
  await run.updateInBackground();
  console.log(`     notes: ${notes.join(' | ')}`);
  expect('USB copy: the new version is in its folder', text(`${usb}/eboot.bin`) === 'eboot 1.4.11' && text(`${usb}/assets/new.txt`) === 'new');
  expect('USB copy: the installed toast and the log line', toasts.length === 1 && /1\.4\.11 is installed/.test(toasts[0]) && notes.includes('update: 1.4.10 -> 1.4.11'));
  expect('USB copy: no receipt of the unpack among the app files', !existsSync(real(`${usb}/.ps5-react-receipt`)));
  expect('USB copy: nothing of the update left on /data', !existsSync(real('/data/ghostvr/app-update/app')));
  const kept = existsSync(real(`${usb}/.ghostvr-update/previous-app/eboot.bin`)) ? text(`${usb}/.ghostvr-update/previous-app/eboot.bin`) : null;
  expect('USB copy: the replaced files are kept on the same drive until the next start', kept === 'eboot 1.4.10');
  notes.length = 0; toasts.length = 0;
  run = await load('1.4.11');
  await run.updateInBackground();
  expect('USB copy, next start: the replaced files are gone, nothing new to do', leftover(usb).length === 0 && toasts.length === 0 && downloads === 1);

  // The copy on the console's storage, the case that always worked.
  const internal = '/data/homebrew/PPSA99480';
  installApp(internal);
  run = await load('1.4.10');
  await run.updateInBackground();
  expect('console storage (no mount.lnk): updated as before', text(`${internal}/eboot.bin`) === 'eboot 1.4.11' && toasts.length === 1 && notes.includes('update: 1.4.10 -> 1.4.11'));
  run = await load('1.4.11');
  await run.updateInBackground();
  expect('console storage, next start: nothing left in the folder', leftover(internal).length === 0);

  // A folder that refuses the update: the player is told why, once a version, and nothing is downloaded.
  usb = '/mnt/usb1/homebrew/PPSA99480';
  installApp(usb);
  linkTo(usb);
  readOnly.add('/mnt/usb1');
  run = await load('1.4.10');
  await run.updateInBackground();
  console.log(`     toast: ${toasts[0] || '(none)'}`);
  expect('read-only drive: the toast says the copy can\'t update itself, and why', toasts.length === 1 && /can't update itself/.test(toasts[0]) && /Read-only file system/.test(toasts[0]));
  expect('read-only drive: nothing downloaded, the old app untouched', downloads === 0 && text(`${usb}/eboot.bin`) === 'eboot 1.4.10');
  expect('read-only drive: the log says where and why', notes.some(line => /^update: 1\.4\.11 can't go into \/mnt\/usb1\/homebrew\/PPSA99480: .*Read-only file system/.test(line)));
  run = await load('1.4.10');
  await run.updateInBackground();
  expect('read-only drive, next start: logged again, not told again', toasts.length === 1 && notes.filter(line => /can't go into/.test(line)).length === 2 && downloads === 0);

  // No folder to be found (no mount.lnk, not in a homebrew folder).
  installApp('/mnt/usb0/games/PPSA99480');
  run = await load('1.4.10');
  await run.updateInBackground();
  expect('no folder found: told, nothing downloaded', toasts.length === 1 && /no PPSA99480 folder/.test(toasts[0]) && downloads === 0);

  // A drive with no file modes of its own refuses chmod: the update still goes in.
  usb = '/mnt/usb0/homebrew/PPSA99480';
  installApp(usb);
  linkTo(usb);
  noModes.add('/mnt/usb0');
  run = await load('1.4.10');
  await run.updateInBackground();
  expect('drive without modes: updated, and the log says chmod was refused', text(`${usb}/eboot.bin`) === 'eboot 1.4.11' && notes.some(line => /keeps no file modes/.test(line)));

  // The swap fails half way: everything goes back, the player is told, it tries again.
  installApp(usb);
  linkTo(usb);
  const rename = FileSystem.rename;
  let refused = 0;
  FileSystem.rename = (from, to) => {
    if (!refused && from.endsWith('/sce_sys') && to === `${usb}/sce_sys`) { refused += 1; fail('rename', `${from} -> ${to}`, 'EPERM'); }
    rename(from, to);
  };
  run = await load('1.4.10');
  await run.updateInBackground();
  FileSystem.rename = rename;
  expect('swap fails: the old files are back', text(`${usb}/eboot.bin`) === 'eboot 1.4.10' && text(`${usb}/sce_sys/param.json`) === '{"contentVersion": "1.4.10"}' && text(`${usb}/assets/old.txt`) === 'old');
  expect('swap fails: told it couldn\'t be installed and tries again', toasts.length === 1 && /couldn't be installed in \/mnt\/usb0\/homebrew\/PPSA99480: .*Operation not permitted.*tries again/.test(toasts[0]));
  run = await load('1.4.10');
  await run.updateInBackground();
  expect('swap fails, next start: tried again and in', text(`${usb}/eboot.bin`) === 'eboot 1.4.11' && toasts.length === 2 && /is installed/.test(toasts[1]));
} finally {
  if (image) {
    try { execFileSync('hdiutil', ['detach', image, '-quiet']); } catch { execFileSync('hdiutil', ['detach', image, '-force', '-quiet']); }
  }
  rmSync(temp, {recursive: true, force: true});
}
console.log(failed ? `update: ${failed} failed` : 'update: all passed');
process.exit(failed ? 1 : 0);
