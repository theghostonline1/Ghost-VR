// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Mods that are an app of their own: a game that isn't on the PS5 at all, brought to PS VR2 as its own title, as MCVR
// (Shadow1363) brings Minecraft: Java Edition and BotW VR (Papyszoo) Breath of the Wild. A recipe (apps.json) says where the
// releases are, which file is the title's folder in a zip (* where its name has the version), and the title's ID. `tagged`: its
// releases are named after its own version (v1.0.0 is 01.000.000), so what's here says which release it is.
//   Install takes the newest release at the time of the press, checked against the SHA-256 GitHub lists for it, puts the
// title's folder in /data/homebrew in one move and has ShadowMount+ add it to Home. An update swaps what's in that folder,
// so a mount of it stays good. Only the title's own folder is ever changed: what the app keeps elsewhere under /data (MCVR's
// worlds, in /data/MCVR) stays through an update and through Remove. A copy the player put in another folder is theirs, and
// Ghost VR only plays it.
import {Archives, Downloads, FileSystem} from '@ps5-react/core';
import {needSpace} from './drives.js';
import {newestRelease, seenRelease} from './payloadmods.js';
import {DATA_DIR, note} from './state.js';
import {HOMEBREW, register, registration, retireTitle} from './tiles.js';
import {openUp, swapInto} from './update.js';
import RECIPES from './apps.json';

const WORK = `${DATA_DIR}/apps`;
const UNPACKED_MAX = 2 * 1024 ** 3;

/** The app for a game, or null. */
export const appFor = game => (game && RECIPES[game.k]) || null;

const folderOf = recipe => `${HOMEBREW}/${recipe.title}`;
const recordOf = recipe => `${WORK}/${recipe.title}.json`;   // gv-tool only takes a title off Home that has one (gv_tool.c is_ours)
const readJson = path => { try { return JSON.parse(FileSystem.readFile(path)); } catch { return null; } };
const clear = path => { if (FileSystem.exists(path)) FileSystem.removeTree(path); };

const tagOf = version => (/^\d+\.\d+\.\d+$/.test(version || '') ? `v${version.split('.').map(Number).join('.')}` : '');

/** What's on the console: {installed: it's in Ghost VR's place, ours: Ghost VR put it there, tag, published}. A `tagged` app
 * says itself which release it is when Ghost VR didn't put this one there: the player did, or it has updated itself since. */
export function appStatus(recipe) {
  const installed = FileSystem.exists(`${folderOf(recipe)}/sce_sys/param.json`);
  const record = installed ? readJson(recordOf(recipe)) : null;
  if (installed && recipe.tagged) {
    const version = readJson(`${folderOf(recipe)}/sce_sys/param.json`)?.contentVersion || '';
    if (version && version !== record?.version) return {installed, ours: Boolean(record), tag: tagOf(version), published: ''};
  }
  return {installed, ours: Boolean(record), tag: record?.tag || '', published: record?.published || ''};
}

function follow(job, task, onChange) {
  job.stop = () => task.cancel?.();
  const off = onChange && task.subscribe ? task.subscribe(onChange) : null;
  return Promise.resolve(task.done).finally(() => { off?.(); job.stop = null; });
}

/** Install and Update. Resolves with the record it keeps. */
export async function installApp(job, game, report) {
  const recipe = appFor(game);
  if (!recipe) throw new Error(`${game.n} has no app Ghost VR installs`);
  report('download', 0);
  // Before anything is downloaded: ShadowMount has to be there, and a copy from another folder isn't Ghost VR's to change.
  if (await registration(recipe.title) === 'collision') {
    throw new Error(`${recipe.mod} is on this console already, from another folder. Update it where you got it, or remove it first`);
  }
  const release = await newestRelease(recipe);
  const file = release.files[recipe.asset];
  note(`apps: ${recipe.mod} ${release.tag} for ${game.k}`);
  needSpace(DATA_DIR, file.size * 4, recipe.mod);   // the zip, and its files unpacked beside the ones that are there
  const work = `${WORK}/${recipe.title}`;
  clear(work);   // what a stopped try left
  FileSystem.mkdir(work, {recursive: true});
  try {
    const zip = `${work}/${file.name}`;
    await follow(job, Downloads.enqueue({url: file.url, destination: zip, sha256: file.sha256, expectedBytes: file.size, rejectHtml: true}),
      snap => report('download', (snap.written || 0) / file.size, {bytes: snap.written || 0, total: file.size}));
    report('unpack', 0);
    await follow(job, Archives.extract({sources: [zip], destination: `${work}/new`, maxBytes: UNPACKED_MAX}),
      snap => report('unpack', snap.total ? (snap.written || 0) / snap.total : 0));
    FileSystem.remove(zip);
    const fresh = `${work}/new/${recipe.title}`;
    const param = readJson(`${fresh}/sce_sys/param.json`);
    if (param?.titleId !== recipe.title || !FileSystem.exists(`${fresh}/eboot.bin`)) {
      throw new Error(`${file.name} in ${release.tag} doesn’t hold ${recipe.title}, so nothing was changed`);
    }
    openUp(fresh);

    report('files', 0);
    const target = folderOf(recipe), entries = FileSystem.readDir(fresh).map(entry => entry.name);
    if (FileSystem.exists(target)) {
      const last = readJson(recordOf(recipe))?.entries || [];
      swapInto(fresh, target, `${work}/old`);
      // what the version before had and this one doesn't; anything Ghost VR didn't put there stays
      for (const name of last) if (!entries.includes(name) && FileSystem.exists(`${target}/${name}`)) FileSystem.rename(`${target}/${name}`, `${work}/old/${name}`);
    } else {
      FileSystem.mkdir(HOMEBREW, {recursive: true});
      FileSystem.rename(fresh, target);   // in one move: to ShadowMount's scan a folder with a param.json is a title, finished or not
    }
    const record = {mod: recipe.mod, tag: release.tag, published: release.published, page: release.page, sha256: file.sha256,
      version: param.contentVersion || '', entries, installed: new Date().toISOString()};
    FileSystem.writeFile(recordOf(recipe), `${JSON.stringify(record, null, 1)}\n`, {sync: true});
    seenRelease(recipe, release);

    report('tile', 0);
    const home = await register(recipe.title);   // 'pending' as a rule: ShadowMount adds a title once no app runs
    job.detail.done = home === 'ready' ? `${recipe.mod} ${release.tag} is on your Home screen.` : `${recipe.mod} ${release.tag} is in. It’s on Home once Ghost VR closes.`;
    report('tile', 1);
    note(`apps: ${recipe.mod} ${release.tag} in ${target}, Home ${home}`);
    return record;
  } finally {
    try { clear(work); } catch (error) { note(`apps: ${work}: ${error.message}`); }
  }
}

/** Remove: the title, its folder and its place on Home. What the app kept elsewhere stays. */
export async function removeApp(job, game, report) {
  const recipe = appFor(game);
  if (!recipe) throw new Error(`${game.n} has no app Ghost VR installs`);
  if (!readJson(recordOf(recipe))) throw new Error(`Ghost VR didn’t put ${recipe.mod} here, so it leaves it`);
  report('remove', 0);
  await retireTitle(recipe.title, {onHome: !job.detail.fresh});
  FileSystem.remove(recordOf(recipe));
  report('remove', 1);
  note(`apps: ${recipe.mod} removed`);
}
