// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Per-game mod sets for the PS4 track (TGOVR): a game's own data files swapped for others while it runs, such
// as ASTRO BOT's DualSense. TGOVR mounts /data/tgovr/mods/<TITLEID> into the game and sends the game's opens
// of a file there to the copy; <TITLEID>.off beside it keeps the game's own files. A set downloads from the
// release (checked against the SHA-256 in titlemods.json) the first time it's turned on. One set a game: another one
// takes its place, and Remove deletes it.
import {Archives, Downloads, FileSystem, Platform} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {liveFixes} from './fixes.js';
import SETS from './titlemods.json';

export const MODS = '/data/tgovr/mods';
const ON_CONSOLE = Platform.OS === 'ps5';
const WORK = `${DATA_DIR}/titlemods`;

/** Every mod set: the app's own, with the live fixes' and the community's over them. */
export const modSets = () => ({...SETS, ...liveFixes('titlemods')});

/** The mod set for a PS4 title ID (any of the game's regions), or null; `id` is the title it goes under. The newest
 * added one wins when a game has several (a community mod the player picked is added last, modfeed.js). */
export function modSetFor(id, sets = modSets()) {
  const name = id && Object.keys(sets).reverse().find(key => sets[key].titles.includes(id) && sets[key].sha256);
  return name ? {...sets[name], name, id} : null;
}

/** 'none' (not downloaded yet), 'on' or 'off'. */
export function modState(id, root = ON_CONSOLE ? '' : null) {
  if (root === null || !FileSystem.exists(`${root}${MODS}/${id}`)) return 'none';
  return FileSystem.exists(`${root}${MODS}/${id}.off`) ? 'off' : 'on';
}

const recordOf = (id, root) => `${root}${WORK}/${id}.json`;
/** Which set a title has and the file it came from: {name, sha256}, or null with none. One from before 1.1 has no
 * record: it's the app's own. */
export function setIn(id, root = ON_CONSOLE ? '' : null) {
  if (modState(id, root) === 'none') return null;
  try { return JSON.parse(FileSystem.readFile(recordOf(id, root))); } catch { /* an older install */ }
  const name = Object.keys(SETS).find(key => SETS[key].titles.includes(id));
  return name ? {name, sha256: SETS[name].sha256} : {name: '', sha256: ''};
}

/** Takes a title's mod files away: the game keeps only its own. */
export function removeMods(id, root = ON_CONSOLE ? '' : null) {
  if (root === null || !/^CUSA\d{5}$/.test(id)) return;
  for (const path of [`${root}${MODS}/${id}`, `${root}${MODS}/${id}.off`, recordOf(id, root)]) {
    if (FileSystem.exists(path)) FileSystem.removeTree(path);
  }
  note(`mods: ${id} removed`);
}

// The set's folder in an unpacked download: the one that holds "data". A zip often wraps it in a folder or two.
function setFolder(folder) {
  while (!FileSystem.exists(`${folder}/data`)) {
    const inside = FileSystem.readDir(folder).filter(({name}) => !name.startsWith('.ps5-react-'));
    if (inside.length !== 1 || !inside[0].isDirectory) return null;
    folder += `/${inside[0].name}`;
  }
  return folder;
}

/** The game runs as another user: it may read everything in the set. */
function letGameIn(top) {
  FileSystem.chmod(top, 0o777);
  const folders = [top];
  for (const folder of folders) {   // grows as folders turn up
    for (const {name, isDirectory} of FileSystem.readDir(folder)) {
      FileSystem.chmod(`${folder}/${name}`, 0o777);
      if (isDirectory) folders.push(`${folder}/${name}`);
    }
  }
}

async function download(set, root) {
  FileSystem.mkdir(`${root}${WORK}`, {recursive: true});
  const zip = `${root}${WORK}/${set.name}.zip`;
  await Downloads.enqueue({url: set.url, destination: zip, sha256: set.sha256, expectedBytes: set.bytes, rejectHtml: true}).done;
  const stage = `${root}${WORK}/${set.id}`;
  if (FileSystem.exists(stage)) FileSystem.removeTree(stage);
  await Archives.extract({sources: [zip], destination: stage, maxBytes: 1024 ** 3}).done;
  const content = setFolder(stage);
  if (!content) throw new Error(`${set.id}: the download has no data folder`);
  FileSystem.mkdir(`${root}${MODS}`, {recursive: true});
  FileSystem.chmod(`${root}${MODS}`, 0o777);
  letGameIn(content);
  removeMods(set.id, root);   // the set that was there, once the new one is ready
  FileSystem.rename(content, `${root}${MODS}/${set.id}`);
  FileSystem.writeFile(recordOf(set.id, root), JSON.stringify({name: set.name, sha256: set.sha256}));
  if (FileSystem.exists(stage)) FileSystem.removeTree(stage);
  FileSystem.remove(zip);
}

/** Turns a game's mod set on (downloading it the first time) or off; resolves to the new state. */
export async function setMods(set, on, root = ON_CONSOLE ? '' : null) {
  if (root === null) return 'none';
  const off = `${root}${MODS}/${set.id}.off`;
  if (on) {
    const has = setIn(set.id, root);   // none yet, another mod's, or an older copy of this one
    if (!has || has.name !== set.name || has.sha256 !== set.sha256) await download(set, root);
    if (FileSystem.exists(off)) FileSystem.remove(off);
  } else if (modState(set.id, root) !== 'none') {
    FileSystem.writeFile(off, 'off\n');
  }
  note(`mods: ${set.id} ${set.label} ${on ? 'on' : 'off'}`);
  return modState(set.id, root);
}
