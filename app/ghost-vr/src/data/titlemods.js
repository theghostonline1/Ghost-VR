// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Per-game mod sets for the PS4 track (TGOVR): a game's own data files swapped for others while it runs, such
// as ASTRO BOT's DualSense. TGOVR mounts /data/tgovr/mods/<TITLEID> into the game and sends the game's opens
// of a file there to the copy; <TITLEID>.off beside it keeps the game's own files. A set downloads from the
// release (checked against the SHA-256 in titlemods.json) the first time it's turned on.
import {Archives, Downloads, FileSystem, Platform} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import SETS from './titlemods.json';

export const MODS = '/data/tgovr/mods';
const ON_CONSOLE = Platform.OS === 'ps5';
const WORK = `${DATA_DIR}/titlemods`;

/** The mod set for a PS4 title ID (any of the game's regions), or null; `id` is the title it goes under. */
export function modSetFor(id, sets = SETS) {
  const name = id && Object.keys(sets).find(key => sets[key].titles.includes(id) && sets[key].sha256);
  return name ? {...sets[name], name, id} : null;
}

/** 'none' (not downloaded yet), 'on' or 'off'. */
export function modState(id, root = ON_CONSOLE ? '' : null) {
  if (root === null || !FileSystem.exists(`${root}${MODS}/${id}`)) return 'none';
  return FileSystem.exists(`${root}${MODS}/${id}.off`) ? 'off' : 'on';
}

function openUp(path) {
  FileSystem.chmod(path, 0o777);
  for (const entry of FileSystem.readDir(path)) {
    if (entry.isDirectory) openUp(`${path}/${entry.name}`);
    else FileSystem.chmod(`${path}/${entry.name}`, 0o777);
  }
}

const contentOf = dir => {
  const entries = FileSystem.readDir(dir).filter(entry => !entry.name.startsWith('.ps5-react-'));
  return entries.length === 1 && entries[0].isDirectory && entries[0].name !== 'data' ? contentOf(`${dir}/${entries[0].name}`) : dir;
};

async function download(set, root) {
  FileSystem.mkdir(`${root}${WORK}`, {recursive: true});
  const zip = `${root}${WORK}/${set.name}.zip`;
  await Downloads.enqueue({url: set.url, destination: zip, sha256: set.sha256, expectedBytes: set.bytes, rejectHtml: true}).done;
  const stage = `${root}${WORK}/${set.id}`;
  if (FileSystem.exists(stage)) FileSystem.remove(stage, {recursive: true});
  await Archives.extract({sources: [zip], destination: stage, maxBytes: 1024 ** 3}).done;
  const content = contentOf(stage);
  if (!FileSystem.exists(`${content}/data`)) throw new Error(`${set.id}: the download has no data folder`);
  FileSystem.mkdir(`${root}${MODS}`, {recursive: true});
  FileSystem.chmod(`${root}${MODS}`, 0o777);
  openUp(content);
  FileSystem.rename(content, `${root}${MODS}/${set.id}`);
  if (FileSystem.exists(stage)) FileSystem.remove(stage, {recursive: true});
  FileSystem.remove(zip);
}

/** Turns a game's mod set on (downloading it the first time) or off; resolves to the new state. */
export async function setMods(set, on, root = ON_CONSOLE ? '' : null) {
  if (root === null) return 'none';
  const off = `${root}${MODS}/${set.id}.off`;
  if (on) {
    if (modState(set.id, root) === 'none') await download(set, root);
    if (FileSystem.exists(off)) FileSystem.remove(off);
  } else if (modState(set.id, root) !== 'none') {
    FileSystem.writeFile(off, 'off\n');
  }
  note(`mods: ${set.id} ${set.label} ${on ? 'on' : 'off'}`);
  return modState(set.id, root);
}
