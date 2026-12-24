// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Ghost VR keeps itself current, as LZ4 Compression does, but with nothing to press and no dialog: every
// player runs the newest fixes. A few seconds after start it reads the newest release on
// theghostonline.dev (pre-releases too, as the betas were), downloads the app zip, checks it against the
// release's SHA256SUMS and swaps the new files into the app's folder. The running app keeps the files it
// has open, so the new version is the one that starts next time. tgovr.elf is replaced the same way where
// Payload Manager keeps it, on disk only, and loads at the next console start (never sent live). A toast
// says so once. The zip is downloaded to the console's storage but unpacked in the app's own folder, so the swap's
// renames stay on one drive: a rename can't cross drives (EXDEV, "Cross-device link"), and a copy on a USB or M.2
// drive never updated (w11). A network failure is only logged and tried again at the next start; when the app's
// folder can't take the update, the toast says why, once a version, and nothing is downloaded.
import {Archives, Downloads, FileSystem, Http, Platform} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {needSpace} from './drives.js';
import {tool} from './engine.js';
import {TGOVR_PAYLOADS} from './tgovr.js';
import {showToast} from '../app/events.js';
import {VERSION} from '../version.js';

const FEED = 'https://theghostonline.dev/api/v1/repos/theghostonline/Ghost-VR/releases?limit=10';
const TITLE = 'PPSA99480';
const APP_ASSET = `Ghost-VR-${TITLE}.zip`;
const TGOVR_ASSET = 'tgovr.elf';
const SUMS_ASSET = 'SHA256SUMS';
const ON_CONSOLE = Platform.OS === 'ps5';
const WORK = `${DATA_DIR}/app-update`;
// In the app's folder, on its drive: the unpacked update and the files it replaced.
const SIDE = '.ghostvr-update';
const TOLD = `${DATA_DIR}/update-told`;

const parts = version => String(version || '').replace(/^v/i, '').split(/[.-]/).map(part => parseInt(part, 10) || 0);

/** Whether release tag `tag` is a newer version than `current` (v1.0.0 > 0.9.21, v0.9.1-beta > 0.9.0). */
export function isNewer(tag, current) {
  const a = parts(tag), b = parts(current);
  for (let i = 0; i < Math.max(a.length, b.length); i++) {
    if ((a[i] || 0) !== (b[i] || 0)) return (a[i] || 0) > (b[i] || 0);
  }
  return false;
}

// Forgejo lists no digests, so each file's SHA-256 comes from the release's SHA256SUMS.
export function parseSums(text) {
  const sums = {};
  for (const line of String(text || '').split('\n')) {
    const match = /^([0-9a-f]{64})\s+\*?(\S+)\s*$/i.exec(line.trim());
    if (match) sums[match[2]] = match[1].toLowerCase();
  }
  return sums;
}

const assetOf = (release, name, sums) => {
  const file = (release.assets || []).find(item => item.name === name);
  return file && sums[name] ? {url: file.browser_download_url, size: file.size, sha256: sums[name]} : null;
};

async function newest() {
  const response = await Http.request(FEED, {headers: {Accept: 'application/json', 'User-Agent': 'ghost-vr'}, maxBytes: 1024 * 1024});
  if (!response.ok) throw new Error(`release list answered ${response.status}`);
  const releases = (await response.json()).filter(release => !release.draft && release.tag_name);
  releases.sort((a, b) => (isNewer(a.tag_name, b.tag_name) ? -1 : isNewer(b.tag_name, a.tag_name) ? 1 : 0));
  return releases[0] || null;
}

async function fetchFile(asset, destination) {
  if (asset.size) needSpace(destination.slice(0, destination.lastIndexOf('/')) || DATA_DIR, asset.size, 'the Ghost VR update');
  await Downloads.enqueue({url: asset.url, destination, sha256: asset.sha256, expectedBytes: asset.size, rejectHtml: true}).done;
}

const entriesOf = dir => FileSystem.readDir(dir).filter(entry => !entry.name.startsWith('.ps5-react-'));
const contentOf = dir => {
  const entries = entriesOf(dir);
  return entries.length === 1 && entries[0].isDirectory ? contentOf(`${dir}/${entries[0].name}`) : dir;
};

/** Whether `target` takes the update: a file written there, given open modes, renamed and removed. Throws the step
 * that failed. Returns whether the drive keeps file modes (exFAT has none of its own: its files all have the
 * mode the drive was mounted with, the running app's too, so a refused chmod there is no reason to stop). */
export function tryFolder(target) {
  const probe = `${target}/${SIDE}-probe`, moved = `${probe}-renamed`;
  for (const path of [probe, moved]) if (FileSystem.exists(path)) FileSystem.remove(path);
  let modes = true;
  try {
    FileSystem.writeFile(probe, 'ghost-vr');
    try {
      FileSystem.chmod(probe, 0o777);
    } catch {
      modes = false;
    }
    FileSystem.rename(probe, moved);
  } finally {
    for (const path of [probe, moved]) {
      try {
        if (FileSystem.exists(path)) FileSystem.remove(path);
      } catch {
        // the error above says more
      }
    }
  }
  return modes;
}

export function openUp(path) {
  FileSystem.chmod(path, 0o777);
  for (const entry of FileSystem.readDir(path)) {
    if (entry.isDirectory) openUp(`${path}/${entry.name}`);
    else FileSystem.chmod(`${path}/${entry.name}`, 0o777);
  }
}

// Where the app's files are: the folder ShadowMount mounted it from (its mount.lnk), which can be any
// folder on any drive, else the usual homebrew folders.
function appFolder() {
  let linked = '';
  try {
    linked = FileSystem.readFile(`/user/app/${TITLE}/mount.lnk`).trim();
  } catch {
    // not mounted by ShadowMount
  }
  const roots = ['/data', '/mnt/ext0', '/mnt/ext1', ...Array.from({length: 8}, (_, n) => `/mnt/usb${n}`)];
  for (const dir of [linked, ...roots.map(root => `${root}/homebrew/${TITLE}`)]) {
    if (dir.startsWith('/') && FileSystem.exists(`${dir}/sce_sys/param.json`)) return dir;
  }
  throw new Error(`no ${TITLE} folder`);
}

// Renames keep the running app's files alive until it closes; on any failure everything moved goes back.
export function swapInto(staged, target, backup) {
  FileSystem.mkdir(backup, {recursive: true});
  const done = [];
  try {
    for (const {name} of entriesOf(staged)) {
      const replaced = FileSystem.exists(`${target}/${name}`);
      if (replaced) FileSystem.rename(`${target}/${name}`, `${backup}/${name}`);
      done.push({name, replaced});
      FileSystem.rename(`${staged}/${name}`, `${target}/${name}`);
    }
  } catch (error) {
    for (const {name, replaced} of done.reverse()) {
      if (FileSystem.exists(`${target}/${name}`)) FileSystem.rename(`${target}/${name}`, `${staged}/${name}`);
      if (replaced) FileSystem.rename(`${backup}/${name}`, `${target}/${name}`);
    }
    throw error;
  }
}

/** The PS5's Home shows its own copy of the app's icon and pictures, made when the app was installed, and an update
 * only changes the app's folder: each version puts its own there once, as a game tile's new art goes in. */
export async function refreshFace() {
  if (!ON_CONSOLE) return;
  const mark = `${DATA_DIR}/home-face`, shown = `/user/appmeta/${TITLE}`;
  try {
    if (!FileSystem.exists(`${shown}/icon0.png`) || (FileSystem.exists(mark) && FileSystem.readFile(mark).trim() === VERSION)) return;
    await tool('copy', {from: `${appFolder()}/sce_sys`, to: shown, names: 'icon0.png pic0.png pic0.dds pic1.png pic1.dds'});
    FileSystem.writeFile(mark, VERSION);
    note(`home: ${VERSION}'s icon and pictures are in`);
  } catch (error) {
    note(`home: ${error.message}`);
  }
}

// The player hears of a version that couldn't go in once; the app's log has every try.
function tell(version, text) {
  try {
    if (FileSystem.exists(TOLD) && FileSystem.readFile(TOLD).trim() === version) return;
    FileSystem.writeFile(TOLD, version);
  } catch {
    // told again next time
  }
  showToast(text);
}

// The log keeps the whole error; the player gets the system's words for a file call ("Read-only file system").
const reason = error => String(error?.message || error).replace(/^fs\.\w+ .*: ([^:]+)$/, '$1');
const whole = error => String(error?.message || error).replace(/^fs\.\w+ /, '');

let running = false;

/** Checks once and installs a newer release in the background. Never throws. */
export async function updateInBackground() {
  if (running || !ON_CONSOLE) return;
  running = true;
  try {
    if (FileSystem.exists(WORK)) FileSystem.removeTree(WORK);
    try {
      // the files the last update replaced, kept until that app closed
      const side = `${appFolder()}/${SIDE}`;
      if (FileSystem.exists(side)) FileSystem.removeTree(side);
    } catch {
      // no folder: said below when there is an update
    }
    const release = await newest();
    if (!release || !isNewer(release.tag_name, VERSION)) return;
    const version = release.tag_name.replace(/^v/i, '');
    const sumsFile = (release.assets || []).find(item => item.name === SUMS_ASSET);
    if (!sumsFile) throw new Error(`${release.tag_name} has no ${SUMS_ASSET}`);
    const sums = parseSums(await (await Http.request(sumsFile.browser_download_url, {maxBytes: 64 * 1024})).text());
    const app = assetOf(release, APP_ASSET, sums);
    if (!app) throw new Error(`${release.tag_name} has no checked ${APP_ASSET}`);
    let target, modes;
    try {
      target = appFolder();
      if (FileSystem.exists(`${target}/${SIDE}`)) FileSystem.removeTree(`${target}/${SIDE}`);
      modes = tryFolder(target);
    } catch (error) {
      tell(version, `Ghost VR ${version} is out, but ${target ? `the copy in ${target}` : 'this copy'} can't update itself: ${reason(error)}. Put the new version in its folder by hand.`);
      throw new Error(`${version} can't go into ${target || 'the app folder'}: ${whole(error)}`);
    }
    if (!modes) note(`update: ${target} keeps no file modes (chmod refused), its files keep the drive's`);
    FileSystem.mkdir(WORK, {recursive: true});
    const zip = `${WORK}/${APP_ASSET}`;
    await fetchFile(app, zip);
    try {
      if (app.size) needSpace(target, app.size * 2, 'the Ghost VR update');
      FileSystem.mkdir(`${target}/${SIDE}`, {recursive: true});
      const extracted = `${target}/${SIDE}/app`;
      await Archives.extract({sources: [zip], destination: extracted, maxBytes: 1024 ** 3}).done;
      const staged = contentOf(extracted);
      for (const needed of ['eboot.bin', 'sce_sys/param.json']) {
        if (!FileSystem.exists(`${staged}/${needed}`)) throw new Error(`${APP_ASSET} has no ${needed}`);
      }
      if (modes) openUp(staged);
      swapInto(staged, target, `${target}/${SIDE}/previous-app`);
    } catch (error) {
      tell(version, `Ghost VR ${version} couldn't be installed in ${target}: ${reason(error)}. It tries again next start.`);
      throw new Error(`${version} into ${target}: ${whole(error)}`);
    }
    const tgovr = assetOf(release, TGOVR_ASSET, sums);
    const installed = TGOVR_PAYLOADS.find(path => FileSystem.exists(path));
    if (tgovr && installed) {
      const elf = `${WORK}/${TGOVR_ASSET}`;
      await fetchFile(tgovr, elf);
      FileSystem.chmod(elf, 0o777);
      FileSystem.rename(installed, `${WORK}/previous-${TGOVR_ASSET}`);
      FileSystem.rename(elf, installed);
    }
    note(`update: ${VERSION} -> ${version}${tgovr && installed ? ', TGOVR too' : ''}`);
    showToast(`Ghost VR ${version} is installed. It opens with it next time.`);
  } catch (error) {
    note(`update: ${error.message}`);
  } finally {
    running = false;
  }
}
