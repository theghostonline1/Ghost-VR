// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Getting a game ready, on PS5 React's own services: a pasted link is downloaded, checked and
// unpacked into <data>/pc/<folder>; a picked folder is used where it is. Then the files say which VR
// method the game needs (detect.js), that method's parts go in beside the game, ghostvr.json records
// it all, and tiles.js makes the Home tile.
//   UEVR and REFramework come from their official GitHub releases at install time, never with the
//   app, and a UEVR game's community profile from where its makers publish it (uevr.js), which the
//   shell copies into the game's Wine prefix. OpenComposite and the UEVR loader are our own builds, in
//   the app as zips, since the app can only make binary files by unpacking or downloading them.
//   R.E.A.L. VR is the player's: unpacked in <data>/mods/realvr, or beside the game as its installer
//   expects. A community mod comes from its maker's GitHub releases, placed as its recipe says (mods.js).
import {Archives, Downloads, FileSystem, Http} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {SHIPPING, chooseSteamDir, detectGame, extendedGame, gamesInside, helperProgram, namedLike, questObbs, scanFolder, scanSummary, vrBuild} from './detect.js';
import {REAL_VR_DLL, matchRealVr, realVrRules, realVrSection} from './realvr.js';
import {gameData} from './entry.js';
import {UEVR_BASE, UEVR_BUILD, UEVR_PROFILE, UEVR_WHOSE, isOwnDownload, isUevrProfile, profileUrl, setupOf, uevrPack, uevrPicked, uploadedAt,
  withIni, withTopSettings} from './uevr.js';
import {isArchive, keeps, modRecipe, partFolders, pickAsset, placesOf, recipeExe, takes} from './mods.js';
import {archiveLocale, publisherFiles, publisherOverrides} from './publisher.js';
import {OPENVR_0911, dotnetProgram, is32Bit, publishTile, refreshQuestTile, removeTile, unityVrArg, hmdArgFor, syncUevrProfile, uevrDpadOnce, uevrFrameLagOnce, writeUevrScripts} from './tiles.js';
import {syncEyes} from './eyes.js';
import {syncFirstPerson} from './firstperson.js';
import {syncGraphics} from './graphics.js';
import {cleanArgs} from './launchfile.js';
import {tool} from './engine.js';
import {downloadApp, steamState, verifiedOwned} from './steam.js';
import {dropFile, fetchFile, recipeFile} from './nexus.js';
import {STAYS_OUT, overrideOf} from './nexuslayout.js';

export const KIT = '/app0/data/kit';
const ORIGINAL = '.ghostvr-orig';
const GITHUB = 'https://api.github.com/repos';

export const GAME_FILE = 'ghostvr.json';
export const REAL_VR_HOME = `${DATA_DIR}/mods/realvr`;

const pause = () => new Promise(resolve => { setTimeout(resolve, 0); });
const dirOf = path => (path.includes('/') ? path.slice(0, path.lastIndexOf('/')) : '');
const baseOf = path => path.slice(path.lastIndexOf('/') + 1);
const join = (...parts) => parts.filter(Boolean).join('/');
export const folderFor = game => game.k.replace(/\W+/g, '-');
const list = path => { try { return FileSystem.readDir(path) || []; } catch { return []; } };
const readText = path => { try { return FileSystem.readFile(path); } catch { return null; } };

/** Follows a native task to its end, passing on progress and giving the job a way to stop it. */
export async function follow(job, task, onChange) {
  job.stop = () => task.cancel();
  const off = onChange ? task.subscribe(onChange) : null;
  try {
    return await task.done;
  } finally {
    off?.();
    job.stop = null;
  }
}

function clear(path) {
  if (FileSystem.exists(path)) FileSystem.removeTree(path);
}

// The unpacker's receipts in a folder that stays.
function dropReceipts(folder) {
  for (const entry of list(folder)) if (entry.name.startsWith('.ps5-react')) FileSystem.remove(`${folder}/${entry.name}`);
}

// PS5 React unpacks in the app and shares its heap, so it refuses an archive whose decoders would hold more than 64 MiB
// at once ("This archive needs more memory to extract than the console app can use."). A 7z it refuses goes to gv-tool,
// a process of its own, which unpacks it as it reads it (engine/gv_unpack7z.c). 7-Zip's ultra setting is such a 7z:
// OptiScaler's own release, LZMA2 with a 64 MiB dictionary over BCJ2, was refused five times (report 769).
const OUTGROWS_APP = /needs more memory to extract/;
const is7z = file => { try { return Archives.inspect([file]).kind === '7z'; } catch { return false; } };
async function extract(job, source, destination, maxBytes, onBytes = null) {
  try {
    await follow(job, Archives.extract({sources: [source], destination, maxBytes}), onBytes && (snap => onBytes(snap.written)));
    return;
  } catch (error) {
    if (!OUTGROWS_APP.test(String(error?.message || error)) || !is7z(source)) throw error;
  }
  clear(destination);
  const done = await tool('unpack7z', {from: source, to: destination, limit: maxBytes}, {onProgress: bytes => onBytes?.(bytes)});
  note(`unpack: ${baseOf(source)} by Ghost VR’s tool (too big for the app’s own), ${done.files} files, ${Math.round(done.memory / 2 ** 20)} MiB to decode`);
}

export async function unzip(job, source, destination) {
  clear(destination);
  await extract(job, source, destination, 8 * 1024 ** 3);
  dropReceipts(destination);
}

// --- a pasted link ----------------------------------------------------------------------------

function archiveName(url, folder) {
  const name = decodeURIComponent(url.split(/[?#]/)[0].split('/').pop() || '');
  return /^[\w .()+-]+\.\w+$/.test(name) ? name : `${folder}.bin`;
}

async function download(job, game, report) {
  const folder = `${job.detail.base || DATA_DIR}/downloads`;
  FileSystem.mkdir(folder, {recursive: true});
  const destination = `${folder}/${archiveName(job.detail.url, folderFor(game))}`;
  await follow(job, Downloads.enqueue({url: job.detail.url, destination, rejectHtml: true, recoverCompleted: true}), snap => {
    report('download', snap.total ? snap.written / snap.total : 0, {bytes: snap.written, total: snap.total});
  });
  return destination;
}

// A Quest game's APK is a zip too, but it is the game itself: it stays a file (Venture reads it).
const isApk = file => /\.apk$/i.test(file);

function verify(file, report) {
  report('verify', 0);
  const {kind, refusal} = Archives.inspect([file]);
  if (refusal) throw new Error(refusal);
  if (isApk(file) ? !/^zip/.test(kind) : !/^(zip|7z|rar|tar)/.test(kind)) {
    throw new Error(isApk(file) ? 'That link’s APK isn’t a whole Android app' : 'That link isn’t a zip, 7z or rar of a game');
  }
  report('verify', 1);
}

async function unpack(job, game, file, report) {
  const base = job.detail.base || DATA_DIR;
  const destination = `${base}/pc/${folderFor(game)}`;
  FileSystem.mkdir(`${base}/pc`, {recursive: true});
  job.detail.home = destination;
  report('unpack', 0);
  if (isApk(file)) {
    FileSystem.mkdir(destination, {recursive: true});
    const name = file.slice(file.lastIndexOf('/') + 1);
    if (FileSystem.exists(`${destination}/${name}`)) FileSystem.remove(`${destination}/${name}`);
    FileSystem.rename(file, `${destination}/${name}`);
    FileSystem.chmod(`${destination}/${name}`, 0o666);
    for (const sidecar of [`${file}.complete`, `${file}.resume`]) if (FileSystem.exists(sidecar)) FileSystem.remove(sidecar);
    report('unpack', 1);
    return destination;
  }
  await extract(job, file, destination, 1024 ** 4, bytes => report('unpack', 0, {bytes}));
  dropReceipts(destination);
  for (const sidecar of [file, `${file}.complete`, `${file}.resume`]) {
    if (FileSystem.exists(sidecar)) FileSystem.remove(sidecar);
  }
  // A zip of one folder: the game is in that folder.
  const entries = list(destination).filter(entry => !entry.name.startsWith('.'));
  return entries.length === 1 && entries[0].isDirectory ? `${destination}/${entries[0].name}` : destination;
}

// --- releases ---------------------------------------------------------------------------------

export async function latestRelease(repo, tag, pre = false) {
  const path = tag ? `tags/${tag}` : pre ? '?per_page=10' : 'latest';
  const response = await Http.request(`${GITHUB}/${repo}/releases${path.startsWith('?') ? '' : '/'}${path}`, {maxBytes: 2 * 1024 * 1024,
    headers: {'User-Agent': 'ghost-vr', Accept: 'application/vnd.github+json'}});
  if (!response.ok) throw new Error(`GitHub said ${response.status} for ${repo}`);
  const answer = await response.json();
  // A mod that only publishes pre-releases: the newest that isn't a draft.
  if (Array.isArray(answer)) {
    const release = answer.find(item => !item.draft);
    if (!release) throw new Error(`${repo} has no releases`);
    return release;
  }
  return answer;
}

/** A release asset of that name, in any case. */
export const named = name => release => (release.assets || []).find(item => item.name.toLowerCase() === String(name).toLowerCase()) || null;

const EARLIER = 30;   // releases looked through for a file the newest one has no more

/** The release a file comes from ({repo, tag, pre}, has: release -> its asset or null): the one at its tag, else the newest
 * that has it. A maker who stops putting a file in their releases still has it in the ones before: Hogwarts Legacy
 * 714 (1.4.10), 'job folder steam:990080: jbusfield/HL_UEVR v2.1.1 has no UEVR.zip', the UEVR build its profile names;
 * since v2.1.0 the same build (revision 4ee5c6b6, the same files) is inside the maker's one-step launcher, and v2.0.9 is
 * the newest release with the file. A pinned tag is what a recipe was checked with: no other release for it. */
export async function releaseWith(part, has, label) {
  const {repo, tag, pre} = part;
  const release = await latestRelease(repo, tag, pre);
  if (tag || has(release)) return release;
  const gone = `${repo} ${release.tag_name} has no ${label}`;
  const response = await Http.request(`${GITHUB}/${repo}/releases?per_page=${EARLIER}`, {maxBytes: 4 * 1024 * 1024,
    headers: {'User-Agent': 'ghost-vr', Accept: 'application/vnd.github+json'}});
  if (!response.ok) throw new Error(`${gone}, and GitHub said ${response.status} for its earlier releases`);
  const answer = await response.json();
  const older = (Array.isArray(answer) ? answer : []).find(item => !item.draft && (pre || !item.prerelease) && has(item));
  if (!older) throw new Error(`${gone}, nor has any of its last ${EARLIER} releases`);
  note(`release ${repo}: ${release.tag_name} has no ${label}, so ${older.tag_name}'s, the newest release with it`);
  return older;
}

/** A release file, downloaded once and kept under <data>/mods/<repo>/<tag>. */
export async function fetchAsset(job, release, name, repo, report, pin = '') {
  const asset = release.assets.find(item => item.name.toLowerCase() === name.toLowerCase());
  if (!asset) throw new Error(`${repo} ${release.tag_name} has no ${name}`);
  // A community mod's recipe names the file it was checked with (data/modfeed.js)
  const digest = /^sha256:([0-9a-f]{64})$/.exec(asset.digest || '')?.[1];
  if (pin && digest && digest !== pin) {
    throw new Error(`${asset.name} in ${release.tag_name} changed since it was checked, so it isn’t installed until it’s checked again`);
  }
  const folder = `${DATA_DIR}/mods/${repo.split('/')[1]}/${release.tag_name}`;
  FileSystem.mkdir(folder, {recursive: true});
  const destination = `${folder}/${asset.name}`;
  const sha256 = pin || digest;   // GitHub has no checksum for files from before mid-2025: the download is held to the pin
  await follow(job, Downloads.enqueue({url: asset.browser_download_url, destination, rejectHtml: true, recoverCompleted: true,
    expectedBytes: asset.size, ...(sha256 ? {sha256} : {})}), snap => {
    report('vr', snap.total ? snap.written / snap.total : 0, {bytes: snap.written, total: snap.total});
  });
  return destination;
}

/** A recipe's file from Nexus Mods (nexus.js), in the shape of a release's. The job says when it waits for the player to
 * press Download on the file's page (ui/jobpanel.jsx). */
async function fetchNexus(job, part, report, step = 'vr') {
  const want = await recipeFile(part);
  const path = await fetchFile(want, {onWait: () => report(step, 0, {wait: 'nexus'}), follow: (task, onChange) => follow(job, task, onChange),
    onProgress: (done, total) => report(step, total ? done / total : 0, {bytes: done, total})});
  return {release: {tag_name: want.file.version || want.file.name}, asset: {name: baseOf(path)}, file: path};
}

// --- files beside the game --------------------------------------------------------------------

/** Moves a staged file into the game; a game file of that name stays as <name>.ghostvr-orig. */
export function place(root, from, rel, placed) {
  const target = `${root}/${rel}`;
  const kept = `${target}${ORIGINAL}`;
  // Both ends are looked at before the game's own file goes: VRChat 705's install stopped on "fs.rename
  // .ghostvr-stage/openvr_api.dll -> VRChat_Data/Plugins/x86_64/openvr_api.dll: No such file or directory", which
  // names neither end, after the file there had already been taken out.
  const stage = from.slice(0, from.lastIndexOf('/'));
  if (!FileSystem.exists(from)) {
    const held = list(stage).map(entry => `${entry.name}${entry.isDirectory ? '/' : ''}`);
    throw new Error(`${from.slice(stage.length + 1)} isn't in what was unpacked for ${rel} (${held.length ? `it holds ${held.slice(0, 8).join(', ')}` : 'nothing came out'})`);
  }
  const into = target.slice(0, target.lastIndexOf('/'));
  if (!FileSystem.exists(into)) throw new Error(`the game's folder ${into.slice(root.length + 1) || '.'} for ${rel} isn't there`);
  const original = FileSystem.exists(kept);
  if (FileSystem.exists(target)) {
    if (original) FileSystem.remove(target);
    else FileSystem.rename(target, kept);
  }
  FileSystem.rename(from, target);
  FileSystem.chmod(target, 0o777);
  placed.push({path: rel, original: original || FileSystem.exists(kept)});
}

/** Moves a staged folder's files into the game, keeping what is there unless it is the same file. */
function mergeTree(root, from, rel, placed) {
  for (const entry of list(from)) {
    const inner = `${rel}/${entry.name}`;
    if (entry.isDirectory) {
      FileSystem.mkdir(`${root}/${inner}`, {recursive: true});
      mergeTree(root, `${from}/${entry.name}`, inner, placed);
    } else if (!FileSystem.exists(`${root}/${inner}`)) {
      FileSystem.rename(`${from}/${entry.name}`, `${root}/${inner}`);
      placed.push({path: inner, original: false});
    }
  }
}

/** The Shipping program under an Unreal launcher's folder (<Name>/Binaries/Win64/<Name>-Win64-Shipping.exe), or null. */
export function shippingUnder(picked, shipping = []) {
  const IN_BINARIES = /(^|\/)Binaries\/Win(64|GDK)\/[^/]+$/i;
  if (!picked || IN_BINARIES.test(picked)) return null;
  const dir = picked.includes('/') ? picked.slice(0, picked.lastIndexOf('/') + 1) : '';
  const under = shipping.filter(path => path.startsWith(dir) && IN_BINARIES.test(path.slice(dir.length)));
  // A bootstrap starts the program of its own name: Chorus's root Chorus-Win64-Shipping.exe starts
  // SpacePrototype/Binaries/Win64/Chorus-Win64-Shipping.exe (482; Steam's launch entry names it, 517), Ziggy's Cosmic
  // Adventures' ZiggyGame.exe starts Ziggy/Binaries/Win64/ZiggyGame.exe, and the ZiggyGame-Win64-Shipping.exe beside
  // it stopped at "Failed to open descriptor file ../../../Ziggy/Ziggy.uproject" (546)
  const name = picked.slice(picked.lastIndexOf('/') + 1).toLowerCase();
  const same = under.find(path => path.slice(path.lastIndexOf('/') + 1).toLowerCase() === name) || null;
  return SHIPPING.test(picked) ? same : same || under[0] || null;
}

// --- each VR method ---------------------------------------------------------------------------


async function putOpenComposite(job, game, root, scan, placed) {
  const stage = `${root}/.ghostvr-stage`;
  const lines = ['haptics = on', ...(gameData(game.k).opencomposite || [])];
  for (const dir of new Set(scan.openvr)) {
    // A 32-bit program (Home Sweet Home 515, Qantas VR 394, The Lab's Secret Shop) gets the 32-bit
    // OpenComposite: its process can't load our 64-bit one. Told by the game's own DLL (kept as the original).
    const dll = `${root}/${join(dir, 'openvr_api.dll')}`;
    const original = `${dll}${ORIGINAL}`;
    const x86 = scan.x86?.has(dir) || await is32Bit(FileSystem.exists(original) ? original : dll);
    await unzip(job, `${KIT}/${x86 ? 'opencomposite32.zip' : 'opencomposite.zip'}`, stage);
    place(root, `${stage}/openvr_api.dll`, join(dir, 'openvr_api.dll'), placed);
    const ini = join(dir, 'opencomposite.ini');
    // Unreal 4.10's plugin keeps OpenVR 0.9.11 here: that SDK starts through the exports with no version string, so
    // OpenComposite answers its IVRSystem_007 / IVRCompositor_008 only when told (Trials on Tatooine 536)
    const own = OPENVR_0911.test(dir) ? [...lines, 'openvr0911 = on'] : lines;
    FileSystem.writeFile(`${root}/${ini}`, `${own.join('\n')}\n`);
    placed.push({path: ini, original: false});
  }
  clear(stage);
}

const REFW_STABLE = 'praydog/REFramework';

const REFW_LEGACY_MARK = 'reframework/.ghostvr-legacy';
/** Our REFramework plugin in refw-settings.zip (pc/refw/gvr_window.c): REFramework's menu in the headset. */
export const REFW_PLUGIN = 'gvr_window.dll';

/** What REFramework's log beside the program says: the game's type database and whether the build failed on it. */
export function reframeworkTdb(own) {
  for (const name of ['re2_framework_log.txt', 're2_framework_log.prev.txt']) {
    let text = '';
    try { text = FileSystem.exists(`${own}/${name}`) ? FileSystem.readFile(`${own}/${name}`).slice(0, 64 * 1024) : ''; } catch { text = ''; }
    const version = /\[VM::update_pointers\] TDB Version: (\d+)/.exec(text)?.[1];
    if (version) return {tdb: Number(version), failed: /\[VM::update_pointers\] Unable to find invoke table\./.test(text)};
  }
  return {tdb: null, failed: false};
}

/** The stable release's build for this game's type database, or null. Only for a copy the current build failed
 * on (or one already moved to that build): an older copy that runs on the nightly is left alone, and nothing
 * asks GitHub at each start for games that work. */
async function legacyReframework(own, exe) {
  const {tdb, failed} = reframeworkTdb(own);
  const game = /^(re\d)\.exe$/i.exec(baseOf(exe || ''))?.[1]?.toUpperCase();
  if (!tdb || !game) return null;
  const asset = `${game}_TDB${tdb}.zip`;
  let kept = '';
  try { kept = FileSystem.exists(`${own}/${REFW_LEGACY_MARK}`) ? FileSystem.readFile(`${own}/${REFW_LEGACY_MARK}`).trim() : ''; } catch { kept = ''; }
  if (!failed && kept !== asset) return null;
  let release;
  try { release = await latestRelease(REFW_STABLE); } catch { return null; }
  if (!release.assets?.some(item => item.name.toLowerCase() === asset.toLowerCase())) return null;
  return {release, asset};
}

async function putReframework(job, root, home, update, report, placed, exe) {
  // Everything goes beside the program: REFramework loads from the exe's folder and Windows finds
  // DLLs there first. A folder install whose exe is a level down ("RESIDENT EVIL 2 DX12/re2.exe")
  // had them all at the folder's top: "Library MFReadWrite.dll ... not found" (report 115).
  const at = rel => join(home, rel);
  const own = `${root}/${join(home, '')}`.replace(/\/$/, '');
  // Render settings the headset needs, for every RE Engine game (pc/refw/ps5vr_settings.lua).
  const settings = `${root}/.ghostvr-stage`;
  await unzip(job, `${KIT}/refw-settings.zip`, settings);
  FileSystem.mkdir(`${own}/reframework/autorun`, {recursive: true});
  place(root, `${settings}/ps5vr_settings.lua`, at('reframework/autorun/ps5vr_settings.lua'), placed);
  // REFramework's menu in the headset (pc/refw/gvr_window.c, chat w27): our plugin, from Ghost VR's menu, page More.
  if (FileSystem.exists(`${settings}/${REFW_PLUGIN}`)) {
    FileSystem.mkdir(`${own}/reframework/plugins`, {recursive: true});
    place(root, `${settings}/${REFW_PLUGIN}`, at(`reframework/plugins/${REFW_PLUGIN}`), placed);
  }
  clear(settings);
  // Its movies: Media Foundation's source reader on FFmpeg (pc/nullmedia), beside the program.
  await unzip(job, `${KIT}/mfreadwrite.zip`, settings);
  place(root, `${settings}/MFReadWrite.dll`, at('MFReadWrite.dll'), placed);
  clear(settings);
  // A REFramework that is there stays unless an update was asked for: ours, or a build of the player's own that carries
  // its revision and speaks OpenXR. A copy from an old PC setup has neither, and stops while it reads today's games
  // (RE3 569, black: "RETypes initialization" and nothing after).
  const there = name => FileSystem.exists(`${own}/${name}`);
  if (!update && there('dinput8.dll') && there('reframework_revision.txt') && there('openxr_loader.dll')) {
    if (there('openvr_api.dll')) FileSystem.rename(`${own}/openvr_api.dll`, `${own}/openvr_api.dll${ORIGINAL}`);
    return null;
  }
  const stage = `${root}/.ghostvr-stage`;
  // An older build of the game (RE7 before its ray-tracing update, RE2/RE3 from 2019-2020) has an older type
  // database than the nightly's universal build reads: report 341, RE7 with "TDB Version: 49", "Unable to find
  // invoke table", then a crash in dinput8.dll. REFramework's stable release has a build per such database,
  // named <GAME>_TDB<version>.zip; REFramework's own log says which version the game has.
  const legacy = await legacyReframework(own, exe);
  if (legacy) {
    await unzip(job, await fetchAsset(job, legacy.release, legacy.asset, REFW_STABLE, report), stage);
    place(root, `${stage}/dinput8.dll`, at('dinput8.dll'), placed);
    place(root, `${stage}/reframework_revision.txt`, at('reframework_revision.txt'), placed);
    place(root, `${stage}/openxr_loader.dll`, at('openxr_loader.dll'), placed);
    FileSystem.mkdir(`${own}/reframework`, {recursive: true});
    mergeTree(root, `${stage}/reframework`, at('reframework'), placed);
    FileSystem.writeFile(`${own}/${REFW_LEGACY_MARK}`, `${legacy.asset}\n`);
    placed.push({path: at(REFW_LEGACY_MARK), original: false});
    if (FileSystem.exists(`${own}/openvr_api.dll`)) FileSystem.rename(`${own}/openvr_api.dll`, `${own}/openvr_api.dll${ORIGINAL}`);
    clear(stage);
    return `${legacy.release.tag_name} ${legacy.asset}`;
  }
  if (FileSystem.exists(`${own}/${REFW_LEGACY_MARK}`)) FileSystem.remove(`${own}/${REFW_LEGACY_MARK}`);
  const repo = 'praydog/REFramework-nightly';
  const release = await latestRelease(repo);
  const core = await fetchAsset(job, release, 'REFramework.zip', repo, report);
  await unzip(job, core, stage);
  place(root, `${stage}/dinput8.dll`, at('dinput8.dll'), placed);
  place(root, `${stage}/reframework_revision.txt`, at('reframework_revision.txt'), placed);
  const vr = await fetchAsset(job, release, 'VR.zip', repo, report);
  await unzip(job, vr, stage);
  // OpenXR, which goes straight to PS5XR: with openvr_api.dll there REFramework would try OpenVR.
  place(root, `${stage}/openxr_loader.dll`, at('openxr_loader.dll'), placed);
  FileSystem.mkdir(`${own}/reframework`, {recursive: true});
  mergeTree(root, `${stage}/reframework`, at('reframework'), placed);
  if (FileSystem.exists(`${own}/openvr_api.dll`)) FileSystem.rename(`${own}/openvr_api.dll`, `${own}/openvr_api.dll${ORIGINAL}`);
  clear(stage);
  return release.tag_name;
}

/** Puts an unpacked zip's UEVR profile beside the game's program as uevr-profile; the zip is named in the error. */
async function layUevrProfile(job, zip, root, home, placed, inner = '') {
  const target = `${root}/${join(home, UEVR_PROFILE)}`;
  const stage = `${root}/.ghostvr-stage`;
  await unzip(job, zip, stage);
  // Many profiles are a zip of one folder named after the program.
  let from = stage;
  // Some on Nexus Mods hold the profile's own zip, beside another store's (`from` in the pack names it).
  const within = list(stage).find(entry => (inner ? entry.name.toLowerCase() === inner.toLowerCase() : list(stage).length === 1 && /\.zip$/i.test(entry.name)));
  if (within && !within.isDirectory) {
    await unzip(job, `${stage}/${within.name}`, `${stage}/${UEVR_PROFILE}`);
    from = `${stage}/${UEVR_PROFILE}`;
  }
  for (let entries = list(from); entries.length === 1 && entries[0].isDirectory; entries = list(from)) from = `${from}/${entries[0].name}`;
  if (!isUevrProfile(list(from).map(entry => entry.name))) {
    clear(stage);
    throw new Error(`${zip} isn’t a UEVR profile`);
  }
  // a profile's maker can leave their own log in it: a report would carry it as this console's
  for (const entry of list(from)) if (/^(log\.txt|.*\.dmp|\.claude|\.git)$/i.test(entry.name)) clear(`${from}/${entry.name}`);
  clear(target);
  FileSystem.rename(from, target);
  clear(stage);
  placed.push({path: join(home, UEVR_PROFILE), original: false});
}

/** The game's community profile, beside its program as uevr-profile: the shell puts it in the prefix. */
async function putUevrProfile(job, pack, root, home, update, report, placed) {
  const target = `${root}/${join(home, UEVR_PROFILE)}`;
  if (!pack || (!update && FileSystem.exists(target))) return;
  let zip;
  if (pack.profile?.nexus) {
    const {file, release} = await fetchNexus(job, pack.profile, report);
    await layUevrProfile(job, file, root, home, placed, pack.profile.from);
    dropFile(file);
    return release.tag_name;
  }
  if (pack.archive) {
    const folder = `${DATA_DIR}/mods/uevr-profiles`;
    FileSystem.mkdir(folder, {recursive: true});
    zip = `${folder}/${pack.archive.replace(/[^\w .()+-]/g, '_')}`;
    await follow(job, Downloads.enqueue({url: profileUrl(pack.archive), destination: zip, rejectHtml: true, recoverCompleted: true}), snap => {
      report('vr', snap.total ? snap.written / snap.total : 0, {bytes: snap.written, total: snap.total});
    });
  } else {
    const {repo, asset, sha256} = pack.profile;
    zip = await fetchAsset(job, await releaseWith(pack.profile, named(asset), asset), asset, repo, report, sha256);
  }
  await layUevrProfile(job, zip, root, home, placed);
}

/** A path in the game's folder as its own folders are spelled: the console tells Paks from paks, Windows doesn't. */
function spelled(root, rel) {
  let at = '';
  for (const part of rel.split('/').filter(Boolean)) {
    const there = list(at ? `${root}/${at}` : root).find(entry => entry.name.toLowerCase() === part.toLowerCase());
    at = join(at, there ? there.name : part);
  }
  return at;
}

/** The folder holding a file of that name: the one given or one up to three levels below it, or null. */
function folderHolding(dir, name, depth = 3) {
  const entries = list(dir);
  if (entries.some(entry => !entry.isDirectory && entry.name.toLowerCase() === name.toLowerCase())) return dir;
  if (!depth) return null;
  for (const entry of entries) {
    const found = entry.isDirectory && !entry.name.startsWith('.') ? folderHolding(`${dir}/${entry.name}`, name, depth - 1) : null;
    if (found) return found;
  }
  return null;
}

/** A folder in a mod's archive, by its path or, when the archive has a folder of its own around it (its version in the name),
 * up to three levels down; null when it isn't there. */
function folderNamed(dir, path, depth = 3) {
  const exact = `${dir}/${spelled(dir, path)}`;
  if (FileSystem.exists(exact)) return exact;
  if (!depth) return null;
  for (const entry of list(dir)) {
    const found = entry.isDirectory && !entry.name.startsWith('.') ? folderNamed(`${dir}/${entry.name}`, path, depth - 1) : null;
    if (found) return found;
  }
  return null;
}

/** The player's download of a pack's own mod, packed or unpacked: {archive} or {folder}, the newest first. */
export function findOwnMod(own) {
  const roots = [`${DATA_DIR}/mods`, ...Array.from({length: 8}, (_, n) => `/mnt/usb${n}`)];
  for (const root of roots) {
    const named = list(root).filter(entry => isOwnDownload(own, entry.name)).sort((a, b) => uploadedAt(b.name) - uploadedAt(a.name));
    for (const entry of named) {
      const path = `${root}/${entry.name}`;
      if (!entry.isDirectory && isArchive(entry.name)) return {archive: path};
      const folder = entry.isDirectory ? folderHolding(path, own.mark) : null;
      if (folder) return {folder};
    }
  }
  return null;
}

/** Where a pack's own mod puts its main file in this game. */
const ownTarget = (own, root, home) => {
  const {to} = own.copies.find(copy => copy.from === own.mark) || {};
  return spelled(root, join(home, to, own.mark));
};

/** Installs the player's download of a pack's own mod as its maker's instructions say: its UEVR profile, its files
 * in the game's folders. Everything is checked to be there before anything is placed. */
async function putOwnMod(job, own, source, root, home, placed, replace) {
  const stage = `${root}/.ghostvr-own`;
  clear(stage);
  try {
    if (source.archive) await unzip(job, source.archive, stage);
    else await tool('copy', {from: source.folder, to: stage});   // the player's own folder stays as it is
    const base = folderHolding(stage, own.mark);
    const missing = base ? [own.profile, ...own.copies.filter(copy => !copy.optional).map(copy => copy.from)].filter(Boolean)
      .filter(path => !FileSystem.exists(`${base}/${path}`)) : [own.mark];
    if (missing.length) throw new Error(`${baseOf(source.archive || source.folder)} has no ${missing.join(', ')}. Get the main file of ${own.name} again`);
    if (own.ini && FileSystem.exists(`${base}/${own.ini.file}`)) {
      FileSystem.writeFile(`${base}/${own.ini.file}`, withIni(FileSystem.readFile(`${base}/${own.ini.file}`), own.ini.set));
    }
    if (own.profile) await layUevrProfile(job, `${base}/${own.profile}`, root, home, placed);
    for (const path of own.blank || []) if (FileSystem.exists(`${base}/${path}`)) FileSystem.writeFile(`${base}/${path}`, '');
    const lay = (from, rel) => {
      FileSystem.mkdir(dirOf(`${root}/${rel}`), {recursive: true});
      replace(rel);
      place(root, from, rel, placed);
    };
    const walk = (from, to) => {
      for (const entry of list(from)) {
        if (entry.name.startsWith('._') || entry.name === '.DS_Store') continue;   // a Mac's, from a USB drive
        const rel = spelled(root, join(to, entry.name));
        if (entry.isDirectory) walk(`${from}/${entry.name}`, rel);
        else lay(`${from}/${entry.name}`, rel);
      }
    };
    for (const {from, to} of own.copies) {
      const source_ = `${base}/${from}`;
      if (!FileSystem.exists(source_)) continue;
      const parent = dirOf(from) ? `${base}/${dirOf(from)}` : base;
      if (list(parent).some(entry => entry.name === baseOf(from) && entry.isDirectory)) walk(source_, spelled(root, join(home, to)));
      else lay(source_, spelled(root, join(home, to, baseOf(from))));
    }
    for (const folder of own.folders || []) FileSystem.mkdir(`${root}/${spelled(root, join(home, folder))}`, {recursive: true});
  } finally {
    clear(stage);
  }
}

/** A part's download, opened in the staging folder: an archive unpacked, any other file as it is. */
async function stagePart(job, asset, file, stage) {
  clear(stage);
  if (isArchive(asset.name)) { await unzip(job, file, stage); return; }
  FileSystem.mkdir(stage, {recursive: true});
  FileSystem.rename(file, `${stage}/${asset.name}`);
}

/** The files a pack adds to the profile: of other releases (as a mod recipe's parts) and our own scripts. Returns
 * what it put there and which downloads failed; one that fails costs its own files only. */
async function putUevrParts(job, pack, parts, root, home, report) {
  const profile = `${root}/${join(home, UEVR_PROFILE)}`;
  const stage = `${root}/.ghostvr-stage`;
  const files = [];
  const missing = [];
  const walk = (part, from, inner) => {
    for (const entry of list(from)) {
      const rel = join(inner, entry.name);
      if (entry.isDirectory) walk(part, `${from}/${entry.name}`, rel);
      else if (takes(part, rel)) {
        const target = join(part.to, rel);
        FileSystem.mkdir(dirOf(`${profile}/${target}`), {recursive: true});
        clear(`${profile}/${target}`);
        FileSystem.rename(`${from}/${entry.name}`, `${profile}/${target}`);
        if (!files.includes(target)) files.push(target);
      }
    }
  };
  for (const part of parts) {
    try {
      const release = await releaseWith({repo: part.repo, tag: part.tag}, found => pickAsset(found, part), `file like ${part.asset}`);
      const asset = pickAsset(release, part);
      if (!asset) throw new Error(`${part.repo} ${release.tag_name} has no file like ${part.asset}`);
      await stagePart(job, asset, await fetchAsset(job, release, asset.name, part.repo, report, part.sha256), stage);
      const from = part.from ? `${stage}/${part.from}` : stage;
      if (!FileSystem.exists(from)) throw new Error(`${asset.name} has no ${part.from}`);
      walk(part, from, '');
    } catch (error) {
      if (job.state !== 'running') throw error;
      missing.push(part.repo);
      note(`uevr part ${part.repo}: ${error?.message || error}`);
    }
    clear(stage);
  }
  if (pack.kit) {
    await unzip(job, `${KIT}/uevr-scripts.zip`, stage);
    walk({to: 'scripts'}, `${stage}/${pack.kit}`, '');
    clear(stage);
  }
  return {files, missing};
}

export const filesUnder = (dir, inner = '') => list(inner ? `${dir}/${inner}` : dir).flatMap(entry =>
  (entry.isDirectory ? filesUnder(dir, join(inner, entry.name)) : [join(inner, entry.name)]));

/** The profile an earlier install laid beside the game, for syncUevrProfile to tell the player's own changes by: its files and
 * what its settings said; null without one. */
function laidProfile(root, record) {
  const laid = (record?.files || []).find(file => file.path.split('/').pop() === UEVR_PROFILE);
  const dir = laid && `${root}/${laid.path}`;
  return dir && FileSystem.exists(dir) ? {files: filesUnder(dir), config: readText(`${dir}/config.txt`), cameras: readText(`${dir}/cameras.txt`)} : null;
}

function putUevrTopSettings(root, home, placed) {
  const folder = `${root}/${join(home, UEVR_PROFILE)}`;
  const made = !FileSystem.exists(folder);
  if (made) FileSystem.mkdir(folder, {recursive: true});
  const file = `${folder}/user_script.txt`;
  FileSystem.writeFile(file, withTopSettings(FileSystem.exists(file) ? FileSystem.readFile(file) : ''), {sync: true});
  if (made) placed.push({path: join(home, UEVR_PROFILE), original: false});
}

async function putUevr(job, game, root, found, update, report, placed) {
  const home = dirOf(found.exe);
  // What an earlier install put here is replaced, not kept as the game's original.
  const ours = new Set((found.before?.files || []).filter(file => !file.original).map(file => file.path));
  const replace = rel => { if (ours.has(rel)) clear(`${root}/${rel}`); };
  const pack = uevrPack(game);
  const profile = `${root}/${join(home, UEVR_PROFILE)}`;
  const was = found.before?.uevr;
  // a setup of an older version of this pack is laid again, as by Reinstall VR
  if (pack?.rev && was?.rev !== pack.rev) update = true;
  let setup = pack?.rev ? was : null;
  if (!pack?.rev || update || !FileSystem.exists(profile)) {
    const missing = [];
    // The player's own mod first: it brings its own profile. One that is in the game already stays as it is.
    let own = null;
    let failed = null;
    const source = pack?.own ? findOwnMod(pack.own) : null;
    if (source) {
      try {
        await putOwnMod(job, pack.own, source, root, home, placed, replace);
        own = 'new';
      } catch (error) {
        if (job.state !== 'running') throw error;
        failed = error?.message || String(error);
        note(`uevr own mod ${game.k}: ${failed}`);
      }
    }
    if (!own && pack?.own && FileSystem.exists(`${root}/${ownTarget(pack.own, root, home)}`)) own = 'there';
    const kept = own === 'there' && was?.own && FileSystem.exists(profile);
    // Without its profile a game still runs on UEVR's defaults: a bad download costs the profile, not the game.
    if (own !== 'new' && !kept) {
      try {
        await putUevrProfile(job, pack, root, home, update, report, placed);
        for (const path of own ? pack.own.drop || [] : []) clear(`${profile}/${path}`);
      } catch (error) {
        if (job.state !== 'running') throw error;
        missing.push(pack.profile?.nexus ? 'the profile on Nexus Mods' : pack.profile?.repo || pack.archive);
        note(`uevr profile ${game.k}: ${error?.message || error}`);
      }
    }
    if (own && !kept && pack.own.config && FileSystem.exists(`${profile}/config.txt`)) {
      FileSystem.writeFile(`${profile}/config.txt`, withIni(FileSystem.readFile(`${profile}/config.txt`), pack.own.config));
    }
    if (pack?.rev) {
      const parts = await putUevrParts(job, pack, [...(pack.parts || []), ...(own ? pack.own.parts || [] : [])], root, home, report);
      FileSystem.mkdir(profile, {recursive: true});
      FileSystem.writeFile(`${profile}/${UEVR_WHOSE}`, `${own ? pack.own.name : pack.whose || UEVR_BASE}\n`);
      if (!placed.some(file => file.path === join(home, UEVR_PROFILE))) placed.push({path: join(home, UEVR_PROFILE), original: false});
      // a maker's profile that didn't download stays the version it was, so it's offered again
      setup = {rev: pack.whose && missing.length ? was?.rev : pack.rev, own: own ? pack.own.name : undefined, own_error: failed || undefined,
        files: pack.whose ? filesUnder(profile) : parts.files,
        missing: [...missing, ...parts.missing]};
    }
  }
  putUevrTopSettings(root, home, placed);
  found.uevr = setup;
  if (setup?.own && pack?.own?.overrides) found.uevrOverrides = pack.own.overrides;
  const backend = join(root, home, 'uevr');
  if (!update && FileSystem.exists(`${backend}/UEVRBackend.dll`)) return null;
  const build = pack?.backend || UEVR_BUILD;
  const {repo, asset, sha256} = build;
  const release = await releaseWith(build, named(asset), asset);
  const zip = await fetchAsset(job, release, asset, repo, report, sha256);
  await unzip(job, zip, backend);
  // The build is at the zip's top or in a folder of it: SN2_UEVR's UEVR_SN2.zip holds UEVR_SN2/, and since Hogwarts Legacy
  // 714 (v2.1.0) jbusfield puts the build only in the one-step launcher's uevr/, beside its profile/ and the launcher.
  const at = buildFolder(backend);
  if (at === null) {
    clear(backend);
    throw new Error(`${asset} (${release.tag_name}) has no UEVRBackend.dll, the UEVR build`);
  }
  if (at) {
    const lifted = `${root}/.ghostvr-uevr`;
    clear(lifted);
    FileSystem.rename(`${backend}/${at}`, lifted);
    clear(backend);
    FileSystem.rename(lifted, backend);
  }
  // uevr_loader: UEVR tries OpenVR first, so it must find no openvr_api.dll here. The debug symbols are 149 MB.
  for (const name of ['openvr_api.dll', 'UEVRBackend.pdb']) {
    if (FileSystem.exists(`${backend}/${name}`)) FileSystem.remove(`${backend}/${name}`);
  }
  placed.push({path: join(home, 'uevr'), original: false});
  // Wine here can't start UEVR's injector: our loader sits beside the game as version.dll instead.
  const stage = `${root}/.ghostvr-stage`;
  await unzip(job, `${KIT}/uevr-loader.zip`, stage);
  replace(join(home, 'version.dll'));
  place(root, `${stage}/version.dll`, join(home, 'version.dll'), placed);
  clear(stage);
  // The OpenXR loader goes beside the game's program too, or UEVR's OpenXR start finds none (Stray).
  await unzip(job, zip, stage);
  replace(join(home, 'openxr_loader.dll'));
  place(root, `${stage}/${at ? `${at}/` : ''}openxr_loader.dll`, join(home, 'openxr_loader.dll'), placed);
  clear(stage);
  return release.tag_name;
}

/** Where in an unpacked zip the UEVR build is: '' at its top, a folder up to two down ('uevr', 'UEVR_SN2'), or null. */
function buildFolder(dir, depth = 2) {
  const entries = list(dir);
  if (entries.some(entry => !entry.isDirectory && entry.name.toLowerCase() === 'uevrbackend.dll')) return '';
  if (!depth) return null;
  for (const entry of entries) {
    if (!entry.isDirectory || entry.name.startsWith('.') || entry.name.startsWith('__MACOSX')) continue;
    const inner = buildFolder(`${dir}/${entry.name}`, depth - 1);
    if (inner !== null) return inner ? `${entry.name}/${inner}` : entry.name;
  }
  return null;
}

/** One part of a recipe: its release, the file it wants from it, and that file downloaded. */
async function fetchPart(job, part, report) {
  if (part.nexus) return fetchNexus(job, part, report);
  const release = await releaseWith(part, found => pickAsset(found, part), `file like ${part.asset}`);
  const asset = pickAsset(release, part);
  if (!asset) throw new Error(`${part.repo} ${release.tag_name} has no file like ${part.asset}`);
  return {release, asset, file: await fetchAsset(job, release, asset.name, part.repo, report, part.sha256)};
}

/** A community mod, as its recipe says: each part's release, then the files it takes beside the game's
 * program. An OpenVR mod's openvr_api.dll gives way to OpenComposite, as a SteamVR game's does. */
/** The folder a game's program is in. */
const programFolder = (root, exe) => (dirOf(exe) ? `${root}/${dirOf(exe)}` : root);

async function putMod(job, game, root, found, update, report, placed) {
  const recipe = modRecipe(game);
  if (!recipe) throw new Error(`No VR mod recipe for ${game.n}`);
  if (!update && found.before?.method === 'mod' && found.before.version) { found.kept = true; return found.before.version; }
  if (recipe.publisher && !publisherFiles(programFolder(root, found.exe))) {
    throw new Error(`${game.n} asks ${recipe.publisher} for your licence, and this copy isn’t signed in. Install it in Playden, sign in to ${recipe.publisher} there and start it once, then add that folder`);
  }
  const home = dirOf(found.exe);
  // What an earlier install put here is replaced, not kept as the game's original.
  const ours = new Set((found.before?.files || []).filter(file => !file.original).map(file => file.path));
  const replace = rel => { if (ours.has(rel)) clear(`${root}/${rel}`); };
  const stage = `${root}/.ghostvr-stage`;
  const tags = [];
  const base = part => (part.root ? '' : home);
  const walk = (part, from, inner) => {
    for (const entry of list(from)) {
      const rel = inner ? `${inner}/${entry.name}` : entry.name;
      const target = spelled(root, join(base(part), part.to, rel));
      if (part.nexus && STAYS_OUT.test(entry.name)) continue;
      if (entry.isDirectory) {
        FileSystem.mkdir(`${root}/${target}`, {recursive: true});
        walk(part, `${from}/${entry.name}`, rel);
      } else if (takes(part, rel) && !(keeps(part, rel) && FileSystem.exists(`${root}/${target}`))) {
        // A settings file the recipe keeps stays as the player left it, even one an earlier install made.
        replace(target);
        if (part.to) FileSystem.mkdir(dirOf(`${root}/${target}`), {recursive: true});
        place(root, `${from}/${entry.name}`, target, placed);
      }
    }
  };
  for (const part of recipe.parts) {
    const {release, asset, file} = await fetchPart(job, part, report);
    await stagePart(job, asset, file, stage);
    if (isArchive(asset.name)) {
      // A zip of one folder: the part is that folder's contents.
      let top = stage;
      const entries = list(top).filter(entry => !entry.name.startsWith('.'));
      if (entries.length === 1 && entries[0].isDirectory) top = `${top}/${entries[0].name}`;
      for (const place of placesOf(part)) {
        let from = place.from ? folderNamed(top, place.from) : top;
        if (!from) throw new Error(`${asset.name} has no ${place.from}`);
        // Files the mod makes from the player's own game (gv-tool vpkpatch): made in the stage, then placed like any other
        if (place.make === 'vpkpatch') {
          const made = `${stage}/.made`;
          const {files} = await tool('vpkpatch', {game: root, patches: from, out: made}, {onProgress: (done, total) => report('vr', total ? done / total : 0)});
          note(`mod ${game.k}: ${files} files made from the game's own archives`);
          from = made;
        }
        walk(place, from, '');
      }
    } else walk(part, stage, '');
    clear(stage);
    if (part.nexus) dropFile(file);
    tags.push(release.tag_name);
  }
  for (const {path, text} of recipe.writes || []) {
    const target = join(home, path);
    if (FileSystem.exists(`${root}/${target}`)) continue;
    FileSystem.writeFile(`${root}/${target}`, text);
    placed.push({path: target, original: false});
  }
  // The DLLs the parts put beside the program in Windows's place: Wine takes them only when told to (entry.js).
  const named = new Set(String(recipe.overrides || '').split(';').map(one => one.split('=')[0].trim().toLowerCase()));
  const beside = [...new Set(placed.filter(file => dirOf(file.path) === home).map(file => overrideOf(file.path)).filter(Boolean))]
    .filter(one => !named.has(one.split('=')[0]));
  if (recipe.parts.some(part => part.nexus) && beside.length) found.modOverrides = [recipe.overrides, ...beside].filter(Boolean).join(';');
  // OpenVR: the mod's own openvr_api.dll leaves first, so OpenComposite takes the game's original's place,
  // not the mod's; a 32-bit one (told before it leaves) gets the 32-bit OpenComposite.
  const openvr = [];
  const x86 = new Set();
  for (const dir of (await scanFolder(root, list, pause)).openvr) {
    const rel = join(dir, 'openvr_api.dll');
    const index = placed.findIndex(file => file.path === rel);
    if (index >= 0) {
      if (await is32Bit(`${root}/${rel}`)) x86.add(dir);
      const kept = placed[index].original;
      placed.splice(index, 1);
      clear(`${root}/${rel}`);
      if (kept) FileSystem.rename(`${root}/${rel}${ORIGINAL}`, `${root}/${rel}`);
    }
    openvr.push(dir);
  }
  if (openvr.length) await putOpenComposite(job, game, root, {openvr, x86}, placed);
  return tags.join(' + ');
}

/** The installer's game rules of the R.E.A.L. VR build in <data>/mods/realvr, when there is one. */
export function realVrOnConsole() {
  const script = readText(`${REAL_VR_HOME}/RealConfig.bat`);
  return script && FileSystem.exists(`${REAL_VR_HOME}/RealRepo/${REAL_VR_DLL}`) ? realVrRules(script) : null;
}

/** Does what RealConfig.bat's section for the game does inside the game's folder (realvr.js), from the
 * build on the console or the player's own copy beside the game. Its OpenVR goes to our OpenComposite.
 * Returns the program the installer's rule names, which is the one to start. */
async function putRealVr(job, game, root, found, update, placed) {
  // The folder the installer's rule met, or the one holding the player's RealRepo: Steam's program can
  // be a small launcher somewhere else.
  const modDir = found.scan?.realvr;
  const home = found.scan?.realvrGame?.dir ?? (modDir != null && /(^|\/)RealRepo$/i.test(modDir) ? dirOf(modDir) : null)
    ?? dirOf(found.exe);
  const own = join(root, home);
  const onConsole = FileSystem.exists(`${REAL_VR_HOME}/RealRepo/${REAL_VR_DLL}`);
  const source = onConsole ? REAL_VR_HOME : own;
  const script = readText(`${source}/RealConfig.bat`);
  if (!script || !FileSystem.exists(`${source}/RealRepo/${REAL_VR_DLL}`)) {
    throw new Error('R.E.A.L. VR isn’t in the game’s folder or in Ghost VR’s mods folder');
  }
  const match = matchRealVr(realVrRules(script), list(own).filter(entry => !entry.isDirectory).map(entry => entry.name));
  if (!match) throw new Error(`This R.E.A.L. VR build has no setup for ${found.exe}`);
  const exe = join(home, match.exe);
  const section = realVrSection(script, match.key);
  if (!section) throw new Error('This R.E.A.L. VR game installs outside its folder, which Ghost VR can’t do');
  // What an earlier install put here is replaced, not kept as the game's original.
  const ours = new Set((found.before?.files || []).filter(file => !file.original).map(file => file.path));
  if (!update && ours.has(join(home, 'dxgi.dll'))) return exe;
  const replace = rel => { if (ours.has(rel)) clear(`${root}/${rel}`); };
  const stage = `${root}/.ghostvr-stage`;
  if (onConsole) {
    // RealRepo with only this game's folder, as the installer leaves it, and the DLLs beside RealConfig.bat.
    clear(stage);
    await tool('copy', {from: source, to: stage});
    for (const entry of list(`${stage}/RealRepo`)) {
      if (entry.isDirectory && entry.name !== section.folder) clear(`${stage}/RealRepo/${entry.name}`);
    }
    replace(join(home, 'RealRepo'));
    if (!FileSystem.exists(`${own}/RealRepo`)) {
      FileSystem.rename(`${stage}/RealRepo`, `${own}/RealRepo`);
      placed.push({path: join(home, 'RealRepo'), original: false});
    }
    for (const entry of list(stage)) {
      if (entry.isDirectory || !/\.dll$/i.test(entry.name) || /^openvr_api\.dll$/i.test(entry.name)) continue;
      replace(join(home, entry.name));
      place(root, `${stage}/${entry.name}`, join(home, entry.name), placed);
    }
  }
  clear(stage);
  await tool('copy', {from: `${own}/RealRepo`, to: stage});
  for (const copy of section.copies) {
    const rel = join(home, copy.to);
    if (copy.ifMissing && FileSystem.exists(`${own}/${copy.ifMissing}`)) continue;
    if (!FileSystem.exists(`${stage}/${copy.from}`)) throw new Error(`R.E.A.L. VR’s RealRepo has no ${copy.from}`);
    if (copy.tree) {
      FileSystem.mkdir(`${root}/${rel}`, {recursive: true});
      mergeTree(root, `${stage}/${copy.from}`, rel, placed);
    } else {
      replace(rel);
      place(root, `${stage}/${copy.from}`, rel, placed);
    }
  }
  clear(stage);
  replace(join(home, 'openvr_api.dll'));
  await putOpenComposite(job, game, root, {openvr: [home]}, placed);
  return exe;
}

/** VR Performance Toolkit (github.com/fholger/vrperfkit), left in the folder by a PC setup: its dxgi.dll loads before
 * DXVK's and hooks D3D11 and every LoadLibrary (RE3 569). Picture size does its job here, so it waits under
 * ORIGINAL until Ghost VR leaves the folder. Its own settings file beside it tells it from other dxgi.dll files. */
function setPerfKitAside(root, home, placed) {
  const rel = join(home, 'dxgi.dll');
  if (!FileSystem.exists(`${root}/${join(home, 'vrperfkit.yml')}`)) return;
  if (FileSystem.exists(`${root}/${rel}`) && !FileSystem.exists(`${root}/${rel}${ORIGINAL}`)) {
    FileSystem.rename(`${root}/${rel}`, `${root}/${rel}${ORIGINAL}`);
    note(`install: VR Performance Toolkit's ${rel} set aside`);
  }
  if (FileSystem.exists(`${root}/${rel}${ORIGINAL}`)) placed.push({path: rel, original: true});
}

async function putVr(job, game, root, found, report) {
  const placed = [];
  if (found.exe && found.method !== 'quest' && found.method !== 'realvr') setPerfKitAside(root, dirOf(found.exe), placed);
  const update = job.source === 'vr';
  let version = null;
  let exe = null;
  if (found.method === 'openvr') await putOpenComposite(job, game, root, found.scan, placed);
  else if (found.method === 'refw') version = await putReframework(job, root, dirOf(found.exe), update, report, placed, found.exe);
  else if (found.method === 'uevr') version = await putUevr(job, game, root, found, update, report, placed);
  else if (found.method === 'realvr') exe = await putRealVr(job, game, root, found, update, placed);
  else if (found.method === 'mod') version = await putMod(job, game, root, found, update, report, placed);
  else if (found.method === 'quest') ({version, exe} = await putQuest(game, root, found, placed));
  return {placed, version, exe};
}

/** Android's expansion file name, [main|patch].<version>.<package>.obb (Venture's store.h expansion_name). */
const QUEST_PLAN_KEYS = ['source', 'package', 'version', 'versionCode', 'files'];
const expansionName = (name, pkg) => new RegExp(`^(main|patch)\\.\\d+\\.${pkg.replace(/\./g, '\\.')}\\.obb$`, 'i').test(name);

/** The folder of a Quest game's data, where Venture's own import looks (library/import.cpp add_data): a
 * folder named after the package, the APK's own or one below it (<package>/ in a release, Android/obb/
 * <package> from a Quest). Null when there is none: then only expansion files beside the APK count. */
function questDataDir(root, home, pkg) {
  if ((home || root).split('/').pop() === pkg) return home;
  let level = [home];
  for (let depth = 0; depth < 3 && level.length; depth += 1) {
    const next = [];
    for (const dir of level) {
      for (const entry of list(join(root, dir) || root)) {
        if (!entry.isDirectory || entry.name.startsWith('.')) continue;
        if (entry.name === pkg) return join(dir, entry.name);
        next.push(join(dir, entry.name));
      }
    }
    level = next;
  }
  return null;
}

/** A Quest game's plan.json, the file Venture reads an installed game from (store.h, process.cpp): the
 * package (from the APK's manifest, gv-tool apk), the APK, and its data. Venture takes only bare names
 * in the install folder (the APK, OBBs and asset files side by side, like its own installs), so when the
 * data sits in a <package> folder (Batman: Arkham Shadow's release: the APK beside com.camouflaj.manta/
 * with its OBBs and 88 asset files), the APK moves in beside it and Remove moves it back. Files there that
 * aren't expansion files are the game's asset files (Meta's downloadable bundles); Venture gives each a
 * stable id and publishes it with the OBBs. A folder Venture made itself (venture-cli install, Import)
 * already has its plan, and it stays. Returns the version and the APK's path. */
async function putQuest(game, root, found, placed) {
  const info = await tool('apk', {path: `${root}/${found.exe}`});
  if (!info?.package) throw new Error(`${found.exe} isn’t an Android app Ghost VR can read`);
  if (!info.arm64 && !info.armv7) throw new Error(`${found.exe} has no ARM program for a Quest`);
  let exe = found.exe;
  const apkName = exe.split('/').pop();
  const data = questDataDir(root, dirOf(exe), info.package);
  const movedBefore = (found.before?.files || []).find(file => file.moved && file.path === exe);
  if (movedBefore) placed.push(movedBefore);
  if (data !== null && data !== dirOf(exe)) {
    const target = join(data, apkName);
    if (FileSystem.exists(`${root}/${target}`)) throw new Error(`${data} already has a file named ${apkName}`);
    FileSystem.rename(`${root}/${exe}`, `${root}/${target}`);
    placed.push({path: target, original: true, moved: exe});
    note(`install ${game.k}: ${exe} moved in beside its data, ${target}`);
    exe = target;
  }
  const home = dirOf(exe);
  const plan = join(home, 'plan.json');
  // Ours, so rewritten (new files in the folder): listed as ours and still in our shape. Venture's own
  // plans (an import or a store install) carry appId, binaryId and the rest, and stay.
  const ours = (found.before?.files || []).some(file => file.path === plan && !file.original) && (() => {
    try {
      const old = JSON.parse(FileSystem.readFile(`${root}/${plan}`));
      return old.source === 'import' && Object.keys(old).every(key => QUEST_PLAN_KEYS.includes(key));
    } catch {
      return false;
    }
  })();
  // Our plan from before the APK moved in (it listed the APK alone) goes.
  for (const file of found.before?.files || [])
    if (!file.original && /(^|\/)plan\.json$/.test(file.path) && file.path !== plan) clear(`${root}/${file.path}`);
  if (!FileSystem.exists(`${root}/${plan}`) || ours) {
    const skip = name => name.startsWith('.') || name === apkName || name === 'plan.json' || name === 'venture.log' ||
      name === GAME_FILE || /\.(part|apk)$/i.test(name) || name.endsWith(ORIGINAL);
    // Sizes too: Venture refuses an asset with none ("Invalid asset catalog", asset_service.cpp).
    const sizes = new Map(list(join(root, home) || root).filter(entry => !entry.isDirectory).map(entry => [entry.name, entry.size || 0]));
    const files = [{kind: 'apk', name: apkName, size: sizes.get(apkName) || 0}, ...(data === null
      ? questObbs(found.scan, found.exe).map(name => ({kind: 'obb', name, size: sizes.get(name) || 0}))
      : [...sizes].filter(([name]) => !skip(name))
        .map(([name, size]) => ({kind: expansionName(name, info.package) ? 'obb' : 'asset', name, size})))];
    FileSystem.writeFile(`${root}/${plan}`, `${JSON.stringify({source: 'import', package: info.package,
      version: info.versionName || '', versionCode: info.versionCode || 0, files})}\n`, {sync: true});
    FileSystem.chmod(`${root}/${plan}`, 0o666);
    placed.push({path: plan, original: false});
    const counts = files.reduce((n, file) => ({...n, [file.kind]: (n[file.kind] || 0) + 1}), {});
    note(`install ${game.k}: plan.json ${Object.entries(counts).map(([kind, n]) => `${n} ${kind}`).join(', ')}`);
  }
  note(`install ${game.k}: Quest app ${info.package} ${info.versionName} (${info.versionCode})`);
  return {version: info.versionName || String(info.versionCode || ''), exe};
}

// Steam's program for a game Ghost VR downloaded from Steam (gv_steam.cpp writes it).
const LAUNCH_FILE = '.ghostvr-launch.json';
const readLaunch = root => { try { return JSON.parse(FileSystem.readFile(`${root}/${LAUNCH_FILE}`)); } catch { return null; } };

/** The Steam versions of a game Ghost VR downloaded from Steam: {branch, branches: [{name, description, build,
 * updated}]} from .ghostvr-launch.json (gv_steam.cpp write_launch), branches empty before 1.0.19's engine wrote
 * them. HL:A's public build never got past its loading screen here (reports 496 525 534 538) where Steam's
 * previous_release version runs; players could only get that one through desktop Steam. */
export function steamVersions(root) {
  const launch = root ? readLaunch(root) : null;
  return {branch: launch?.branch || 'public', branches: Array.isArray(launch?.branches) ? launch.branches : []};
}

/** Asks Steam for the game's versions again (the launch file only), for a game downloaded before they were kept. */
export async function refreshSteamVersions(game, root) {
  await downloadApp({}, game.i.steam, root, () => {}, {launchOnly: true});
  return steamVersions(root);
}

/** Steam's program for the game, asked for when the folder has none or one from before 0.9.4 (no "type":
 * those took Steam's first entry, often the flat one, where 0.9.4 takes its VR entry). A folder of the
 * player's own asks too when they're signed in: Steam's VR entry names the program and its -vr. */
async function steamLaunch(job, game, root, report) {
  const before = readLaunch(root);
  if (!(before && 'type' in before) && game.i?.steam && steamState().signedIn) {
    try {
      await downloadApp(job, game.i.steam, root, report, {launchOnly: true});
    } catch (error) {
      note(`launch ${game.k}: ${error.message}`);
    }
  }
  const launch = readLaunch(root);
  return launch?.exe && FileSystem.exists(`${root}/${launch.exe}`) ? launch : null;
}

/** Steam's VR entry from the catalog (`l`, built from Steam's public launch list), for a folder of the
 * player's own with no Steam sign-in: Paper Beast (report 80) took its Oculus path and quit without
 * Steam's `-store steam`; PAYDAY 2's VR is `-vr`. The program is Steam's path under the folder, else the
 * one program of that name found in it. */
export function catalogLaunch(game, root, exes = []) {
  const [exe, args = ''] = Array.isArray(game?.l) ? game.l : [];
  if (!exe) return null;
  if (FileSystem.exists(`${root}/${exe}`)) return {exe, args};
  const name = exe.split('/').pop().toLowerCase();
  const same = exes.filter(item => item.path.split('/').pop().toLowerCase() === name);
  return same.length === 1 ? {exe: same[0].path, args} : null;
}

/** Unreal starts in VR with -vr, as Steam's VR entry for an Unreal game passes it; a game that starts in
 * VR anyway ignores it. Roboquest VR stayed flat without it. */
const VR_ARG = /(^|\s)-vr(\s|$)/i;
const unrealVr = (method, exe, args) => (method === 'openvr' || method === 'openxr') && SHIPPING.test(exe || '') && !VR_ARG.test(args);

/** Whether Steam's DRM may come off this copy: it has to be the player's own (denuvo-legit-copy-ok), and
 * the wrapper has to name the app that shows it. A copy downloaded with Get from Steam shows it by the
 * download itself (Steam hands out depot keys only for an app the account owns). A copy from a folder or
 * a link shows it when the app is in the signed-in account's games as Steam lists them (verifiedOwned:
 * the engine asks Steam for the account's licences; ownsApp can't tell, it answers yes on the console).
 * Ghost Town 258 and BONEWORKS 293 were folder copies: their programs end 0.5 s in, right after
 * UnityPlayer.dll loads, where a working Unity copy goes on to make its window. */
async function stubIsTheirs(source, catalogApp, stubApp) {
  if (!stubApp) return {ok: false, why: 'the wrapper names no Steam app'};
  if (source === 'steam') {
    return catalogApp === stubApp ? {ok: true, why: 'downloaded with Get from Steam'}
      : {ok: false, why: `downloaded as app ${catalogApp || '?'}, the wrapper names app ${stubApp}`};
  }
  // retry: the answer can change (a sign-in, Steam reachable again, the game bought): the start-up check looks again
  if (!steamState().signedIn) return {ok: false, retry: true, why: 'not signed in to Steam, so it can\u2019t be shown as yours'};
  const owned = await verifiedOwned();
  if (!owned) return {ok: false, retry: true, why: 'Steam\u2019s list of the account\u2019s games couldn\u2019t be read'};
  return owned.has(stubApp) ? {ok: true, why: 'in the signed-in Steam account\u2019s games'}
    : {ok: false, retry: true, why: `app ${stubApp} isn\u2019t in the signed-in Steam account\u2019s games`};
}

/** gv-tool api's view of a program's Steam DRM, as the record keeps it (programOf, recheckSteamStubs). */
const stubFields = api => ({steamstub: api.steamstub === true || undefined,
  bind_section: api.bind === true && api.steamstub !== true || undefined,
  steamstub_app: api.steamstub === true && Number(api.stub_appid) || undefined});

/** Unwrap a player's own SteamStub-wrapped copy. Steam's DRM wrapper (its stub where the program starts)
 * closes the program at once without the Steam client, and Ghost VR can't run the Steam client. On the
 * player's own copy (stubIsTheirs), gv-tool unbind reverses the wrapper: the program is kept as
 * <exe>.ghostvr-orig and <exe> becomes the unwrapped one, which then runs offline through gbe_fork like a
 * DRM-free copy. A .bind section alone is not a wrapper (RE2 and Stray keep one and start at their own
 * entry point): gv-tool api says steamstub only when the stub is where the program starts.
 * Returns {stripped, appid, why} (stripped false with why when it stays wrapped) or null (not wrapped).
 * The strip is recorded as an original file so Remove / a method change restores it (restoreFolder). */
async function unwrapSteamStub(job, game, root, exe, placed, before) {
  let api = {};
  try { api = await tool('api', {path: `${root}/${exe}`}) || {}; } catch { api = {}; }
  if (api.steamstub !== true) return null;
  return unwrapProgram(game, root, exe, placed, before?.source || job.source, Number(job.detail?.appid || game.i?.steam) || 0, api);
}

async function unwrapProgram(game, root, exe, placed, source, catalogApp, api) {
  const stubApp = Number(api.stub_appid) || 0;
  const mine = await stubIsTheirs(source, catalogApp, stubApp);
  if (!mine.ok) {
    note(`install ${game.k}: ${exe} is in Steam's DRM wrapper (stub ${api.stub || '?'}, app ${stubApp || '?'}); left as is: ${mine.why}`);
    return {stripped: false, appid: stubApp, why: mine.why, retry: mine.retry};
  }
  let result;
  try { result = await tool('unbind', {path: `${root}/${exe}`}); } catch (error) { result = {reason: String(error?.message || error)}; }
  if (!result?.stripped) {
    note(`install ${game.k}: ${exe} SteamStub unwrap did not run${result?.reason ? ` (${result.reason})` : ''}`);
    return {stripped: false, appid: stubApp, why: result?.reason || 'gv-tool unbind failed'};
  }
  // The original is kept as <exe>.ghostvr-orig; record the exe as ours-with-original so Remove restores it.
  if (!placed.some(file => file.path === exe)) placed.push({path: exe, original: true});
  note(`install ${game.k}: unwrapped Steam's DRM on the player's own ${exe} (app ${result.appid}, ${mine.why}, code ${result.decrypted ? 'decrypted' : 'was plain'})`);
  return {stripped: true, appid: result.appid, why: mine.why};
}

/** Files of ours another method put beside a native OpenXR game (we place nothing) or an OpenVR one (only
 * OpenComposite's openvr_api.dll and opencomposite.ini): Roboquest VR 41 kept UEVR's loader after its record
 * said openxr. Other methods merge trees and list only what they newly placed, so they are left alone. */
export function leftovers(method, files = [], placed = []) {
  if (method !== 'openxr' && method !== 'openvr') return [];
  const ours = file => method === 'openvr' && /(^|\/)(openvr_api\.dll|opencomposite\.ini)$/i.test(file.path);
  return files.filter(file => !file.original && !file.moved && !ours(file) && !placed.some(item => item.path === file.path));
}

/** The start-up check's level: a game whose record holds a lower one is looked at again. */
export const STUB_CHECK = 1;
const GAMES = `${DATA_DIR}/games`;

/** As the app starts: every installed PC game's program is checked for Steam's DRM again, so nobody has
 * to press Reinstall VR after an update. Before 1.0.1 a .bind section alone counted as the wrapper (RE2
 * and Stray from Steam run with one), and nothing was unwrapped: those records are put right, and a copy
 * that really is wrapped and is the player's own (stubIsTheirs) is unwrapped now (RE7 172, RE2 173, RE3
 * 174: Steam downloads whose game ended 36 ms after its last import's DllMain, where its entry point runs,
 * while REFramework was still starting; B&S 215, Skyrim VR 216 the same way). A game whose ownership
 * couldn't be read (signed out, Steam unreachable) keeps its level, so the next start looks again.
 * Returns the tiles whose records changed. */
export async function recheckSteamStubs() {
  const changed = [];
  for (const entry of list(GAMES)) {
    const home = `${GAMES}/${entry.name}`;
    let record;
    try { record = JSON.parse(FileSystem.readFile(`${home}/game.json`)); } catch { continue; }
    if (!record?.dir || !record.exe || record.method === 'quest' || /\.apk$/i.test(record.exe)) continue;
    // another method's files beside a native game come out first (the same as a reinstall, leftovers())
    const left = leftovers(record.method, record.files);
    if (left.length) {
      for (const file of left) clear(`${record.dir}/${file.path}`);
      record = {...record, files: record.files.filter(file => !left.includes(file)), version: null};
      note(`stub check ${record.key}: took back ${left.map(file => file.path).join(', ')} (another method's, not ${record.method}'s)`);
      const {tile: own, ...rest} = record;
      FileSystem.writeFile(`${home}/game.json`, `${JSON.stringify(record)}\n`, {sync: true});
      if (FileSystem.exists(`${record.dir}/${GAME_FILE}`)) FileSystem.writeFile(`${record.dir}/${GAME_FILE}`, `${JSON.stringify({...rest, tile: own}, null, 2)}\n`, {sync: true});
      changed.push(entry.name);
    }
    if ((record.stub_check || 0) >= STUB_CHECK) continue;
    if (!FileSystem.exists(`${record.dir}/${record.exe}`)) continue;
    let api;
    try { api = await tool('api', {path: `${record.dir}/${record.exe}`}); } catch { continue; }
    if (!api) continue;
    const next = {...record, steamstub: undefined, bind_section: undefined, steamstub_app: undefined, ...stubFields(api)};
    let settled = true;
    if (next.steamstub && !record.unwrapped) {
      const placed = [...(record.files || [])];
      const catalogApp = Number(/^steam:(\d+)$/.exec(record.key || '')?.[1]) || 0;
      const done = await unwrapProgram({k: record.key}, record.dir, record.exe, placed, record.source, catalogApp, api);
      if (done.stripped) Object.assign(next, {files: placed, unwrapped: true, wrapped_why: undefined, ...stubFields({})});
      else Object.assign(next, {wrapped_why: done.why});
      settled = !done.retry;
    }
    if (settled) next.stub_check = STUB_CHECK;
    const clean = JSON.stringify(next, (key, value) => (value === undefined ? undefined : value));
    if (clean === JSON.stringify(record)) continue;
    const {tile, ...rest} = JSON.parse(clean);
    FileSystem.writeFile(`${home}/game.json`, `${clean}\n`, {sync: true});
    if (FileSystem.exists(`${record.dir}/${GAME_FILE}`)) FileSystem.writeFile(`${record.dir}/${GAME_FILE}`, `${JSON.stringify({...rest, tile}, null, 2)}\n`, {sync: true});
    note(`stub check ${record.key}: ${record.steamstub ? 'steamstub' : 'clear'} -> ${next.unwrapped && !record.unwrapped ? 'unwrapped'
      : next.steamstub ? `still wrapped (app ${next.steamstub_app || '?'})` : next.bind_section ? '.bind only, runs without Steam' : 'no Steam DRM'}`);
    changed.push(entry.name);
  }
  return [...new Set(changed)];
}

/** RE Engine games whose REFramework build doesn't match the type database its log names: an older copy of
 * the game gets the stable release's <GAME>_TDB<n>.zip, and one back on the current database the nightly
 * again (report 341). Only a copy REFramework failed on moves over. Runs with the Steam DRM check, a little after
 * start; returns the games it changed. */
export async function recheckReframeworkBuilds() {
  const changed = [];
  for (const entry of list(GAMES)) {
    const home = `${GAMES}/${entry.name}`;
    let record;
    try { record = JSON.parse(FileSystem.readFile(`${home}/game.json`)); } catch { continue; }
    if (record?.method !== 'refw' || !record.dir || !record.exe) continue;
    const own = `${record.dir}/${dirOf(record.exe)}`.replace(/\/$/, '');
    const {tdb} = reframeworkTdb(own);
    const game = /^(re\d)\.exe$/i.exec(baseOf(record.exe))?.[1]?.toUpperCase();
    if (!tdb || !game) continue;
    const onLegacy = /_TDB\d+\.zip$/i.test(record.version || '');
    const wanted = `${game}_TDB${tdb}.zip`;
    if (onLegacy && (record.version || '').toLowerCase().endsWith(wanted.toLowerCase())) continue;
    const legacy = await legacyReframework(own, record.exe);
    if (!legacy && !onLegacy) continue; // the nightly reads this database already
    const placed = [...(record.files || [])];
    let version;
    try {
      version = await putReframework({}, record.dir, dirOf(record.exe), true, () => {}, placed, record.exe);
    } catch (error) {
      note(`refw check ${record.key}: TDB ${tdb}, ${legacy ? legacy.asset : 'nightly'} not placed: ${error?.message || error}`);
      continue;
    }
    const files = [...new Map(placed.map(file => [file.path, file])).values()];
    const next = {...record, files, version};
    const {tile, ...rest} = next;
    FileSystem.writeFile(`${home}/game.json`, `${JSON.stringify(next)}\n`, {sync: true});
    if (FileSystem.exists(`${record.dir}/${GAME_FILE}`)) FileSystem.writeFile(`${record.dir}/${GAME_FILE}`, `${JSON.stringify({...rest, tile}, null, 2)}\n`, {sync: true});
    note(`refw check ${record.key}: REFramework read TDB ${tdb}: ${record.version || '?'} -> ${version}`);
    changed.push(entry.name);
  }
  return changed;
}

/** The biggest of a folder's programs whose import table names openvr_api.dll (gv-tool api), or null. */
async function importsOpenVr(root, exes = []) {
  for (const exe of [...exes].sort((a, b) => (b.size || 0) - (a.size || 0)).slice(0, 8)) {
    let api = null;
    try { api = await tool('api', {path: `${root}/${exe.path}`}); } catch { api = null; }
    if (api?.openvr === true) return exe.path;
  }
  return null;
}

/** The program that carries OpenXR's loader itself: FlatOut 4 VR
 * (report 415, OpenXR on Steam) ships no openxr_loader.dll. The built-in loader finds wineopenxr by the
 * prefix's ActiveRuntime key as the DLL does, so nothing of ours goes beside it. */
async function linksOpenXr(root, exes = []) {
  for (const exe of [...exes].sort((a, b) => (b.size || 0) - (a.size || 0)).slice(0, 8)) {
    let api = null;
    try { api = await tool('api', {path: `${root}/${exe.path}`, xr: '1'}); } catch { api = null; }
    if (api?.openxr_built_in === true) return exe.path;
  }
  return null;
}

/** 'opengl' for a program that only draws with OpenGL: it needs Mesa in its Wine prefix, and its frames
 * cross to PS5XR through OpenComposite's GL bridge. A program that imports Direct3D too stays on DXVK, and
 * so does a Unity player (its <name>_Data beside it): it imports OpenGL but loads Direct3D 11 itself. */
async function programOf(root, exe) {
  if (/\.apk$/i.test(exe)) return {graphics: ''};
  let api = {};
  try {
    api = await tool('api', {path: `${root}/${exe}`}) || {};
  } catch {
    api = {};
  }
  const unity = FileSystem.exists(`${root}/${exe.replace(/\.exe$/i, '')}_Data`);
  // Steam's DRM wrapper (its stub where the program starts) needs the Steam client and ends the program at
  // once without it: recorded, so a run that closes by itself says so (reports.js explainRun) and
  // install.json shows it.
  // A .bind section with the program starting at its own entry point runs without Steam: recorded apart
  // (bind_section) so a report shows which one it was, and only an active stub is called steamstub.
  return {graphics: !unity && api.opengl && !api.direct3d ? 'opengl' : '', ...stubFields(api), stub_check: STUB_CHECK};
}

/** What Unreal's bootstrap in the game's folder starts: the program and arguments in its RCDATA 201/202 (gv-tool api
 * boot_exe/boot_args), when that program is there; else null. Ziggy's Cosmic Adventures (546, 553, 559) has
 * ZiggyGame.exe and ZiggyGame-Win64-Shipping.exe side by side in Ziggy/Binaries/Win64: both stopped at "Failed to open
 * descriptor file ../../../Ziggy/Ziggy.uproject", and which one its bootstrap starts was a guess by name. */
export async function unrealBoot(root, exes = []) {
  const top = exes.filter(exe => !exe.path.includes('/')).sort((a, b) => (a.size || 0) - (b.size || 0)).slice(0, 4);
  for (const exe of top) {
    let api = null;
    try { api = await tool('api', {path: `${root}/${exe.path}`}); } catch { api = null; }
    const target = (api?.boot_exe || '').replace(/^\.\//, '');
    if (target && target !== exe.path && FileSystem.exists(`${root}/${target}`))
      return {from: exe.path, exe: target, args: cleanArgs(api.boot_args || '')};
  }
  return null;
}

function readGameFile(root) {
  try { return JSON.parse(FileSystem.readFile(`${root}/${GAME_FILE}`)); } catch { return null; }
}

/** What Ghost VR put in a game's folder: its own record there, or the tile's when the app closed between the two (tiles.js
 * publishTile), so Remove takes everything back and a second Add keeps the tile. */
function folderRecord(root) {
  const own = readGameFile(root);
  if (own) return own;
  for (const entry of list(GAMES)) {
    try {
      const record = JSON.parse(FileSystem.readFile(`${GAMES}/${entry.name}/game.json`));
      if (record?.dir === root) return record;
    } catch { /* not a finished tile */ }
  }
  return null;
}

/** The whole job. report(step, progress, extra) moves the queue's display along. */
export async function runInstall(job, game, report) {
  let root;
  if (job.source === 'link') {
    const file = await download(job, game, report);
    verify(file, report);
    root = await unpack(job, game, file, report);
  } else {
    root = job.detail.path;
    if (job.source === 'folder') report('scan', 0);
    if (!FileSystem.exists(root)) throw new Error(`${root} isn’t there any more`);
  }
  // Detection reads the game's own files: one Ghost VR put there (UEVR's openxr_loader.dll beside the
  // program) would look like the game's own VR on a reinstall.
  const earlier = folderRecord(root);
  const ours = new Set((earlier?.files || []).filter(file => !file.original).map(file => `${root}/${file.path}`));
  const own = path => list(path).filter(entry => !ours.has(`${path}/${entry.name}`));
  const several = game.t === 'quest' ? [] : gamesInside(root, own, game.k, path => readGameFile(path)?.key || null);
  if (several.length) {
    const its = namedLike(several, game.n);
    note(`install ${game.k}: ${root} holds ${several.length} games: ${several.slice(0, 12).join(', ')}`);
    throw new Error(`${root} holds ${several.length} games. ${its ? `Pick ${its} in it` : `Pick ${game.n}’s own folder`}`);
  }
  let found = await detectGame(root, own, game.t, pause, realVrOnConsole(), game.n);
  const {unfinished} = found.scan;
  if (unfinished.length) {
    note(`install ${game.k}: unfinished files in ${root}: ${unfinished.slice(0, 12).join(', ')}`);
    throw new Error(`This copy isn’t finished: ${unfinished.length === 1 ? `${unfinished[0]} is` : `${unfinished.length} files are`} still downloading or copying (${unfinished[0].slice(unfinished[0].lastIndexOf('.'))}). Copy the game again`);
  }
  // No openvr_api.dll in the folder, but the game's program links OpenVR by name (its import table): Fallout 4
  // VR's copy in report 207 had Fallout4VR.exe and no DLL ("No VR files"). OpenComposite's goes beside it.
  if (!found.method) {
    const named = await importsOpenVr(root, found.scan.exes);
    if (named) {
      note(`install ${game.k}: ${named} imports openvr_api.dll and none is beside it: OpenComposite's goes there`);
      found = {...found, method: 'openvr', exe: named, scan: {...found.scan, openvr: [dirOf(named)]}};
    }
  }
  // No openxr_loader.dll either, but a program carries OpenXR's loader (FlatOut 4 VR 415: listed here as OpenVR,
  // OpenXR on Steam, no VR DLL in the folder): a native OpenXR game whose own loader finds wineopenxr.
  if (!found.method && (game.t === 'openvr' || game.t === 'openxr')) {
    const linked = await linksOpenXr(root, found.scan.exes);
    if (linked) {
      note(`install ${game.k}: ${linked} carries OpenXR's loader itself (no openxr_loader.dll): native OpenXR`);
      found = {...found, method: 'openxr', exe: linked, scan: {...found.scan, openxr: [dirOf(linked)]}};
    }
  }
  if (!found.method) note(`install ${game.k}: nothing to start VR with in ${root}: ${scanSummary(found.scan)}`);
  if (!found.method && (game.t === 'openvr' || game.t === 'openxr'))
    throw new Error(`${game.n} is a native ${game.t === 'openvr' ? 'OpenVR' : 'OpenXR'} game, but no ${game.t === 'openvr' ? 'openvr_api.dll' : 'openxr_loader.dll'} was found in ${root}`);
  if (!found.method) throw new Error(`No VR files in ${root}, and it isn’t an Unreal or RE Engine game`);
  // The program the player picked by hand (Add from a folder, Pick the .exe; or a shared fix, where '' lets Ghost VR
  // choose again) wins over every rule, and a reinstall or update keeps it.
  let picked = [job.detail.exe, job.detail.exe === '' ? null : earlier?.picked_exe].find(path => path && FileSystem.exists(`${root}/${path}`)) || null;
  if (picked) note(`install ${game.k}: the player's own pick ${picked}`);
  // ...except a program that only comes with the game (Unreal's prerequisites installer, a crash reporter): the tile
  // started that and never the game (Crisol 684, UEPrereqSetup_x64.exe). Ghost VR chooses then, as with no pick.
  if (picked && helperProgram(picked)) {
    note(`install ${game.k}: ${picked} comes with the game but is never the game (an installer or helper): Ghost VR chooses`);
    picked = null;
  }
  // ...except a script extender's loader, which starts the game as a second program (extendedGame): the game goes,
  // and the extender starts inside it.
  const extended = extendedGame(picked);
  if (extended && FileSystem.exists(`${root}/${extended}`)) {
    note(`install ${game.k}: ${picked} starts ${extended} as a second program, which a tile can't: ${extended}, with the extender inside it`);
    picked = extended;
  }
  // The player's own launch arguments (a picked shortcut or .bat, or the game page's): kept like the pick.
  const customArgs = cleanArgs(job.detail.args != null ? job.detail.args : earlier?.custom_args || '');
  if (customArgs) note(`install ${game.k}: the player's own launch arguments ${customArgs}`);
  // ...except Unreal's small launcher, which only starts the Shipping program under its folder, and a
  // tile can't start a second program (Subside, report 130: "Couldn't start ... CreateProcess() returned
  // 32"): its Shipping program, the same game, goes instead.
  const shipping = shippingUnder(picked, found.scan.shipping);
  if (shipping) {
    note(`install ${game.k}: ${picked} is Unreal's launcher, which can't start a second program here: ${shipping} instead`);
    picked = shipping;
  }
  const launch = await steamLaunch(job, game, root, report) || catalogLaunch(game, root, found.scan.exes);
  if (launch?.args) note(`install ${game.k}: Steam's VR entry ${launch.exe} ${launch.args}`);
  // Steam's entry can name the bootstrap itself, Shipping name and all (Chorus 517 started it and sat on a box)
  const launchShipping = launch && shippingUnder(launch.exe, found.scan.shipping);
  if (launchShipping) {
    note(`install ${game.k}: Steam's entry ${launch.exe} is Unreal's bootstrap, which can't start a second program here: ${launchShipping} instead`);
    launch.exe = launchShipping;
  }
  // Steam often names an Unreal game's small launcher, which only starts its Shipping program, and a tile
  // can't start a second program: the Shipping program detection found goes first then.
  // Not when the bootstrap's own program took its place (Ziggy 546: that one, not detection's Shipping program).
  const launcher = launch && !launchShipping && SHIPPING.test(found.exe || '') && !SHIPPING.test(launch.exe);
  const recipe = found.method === 'mod' ? modRecipe(game) : null;
  let chosen = picked || gameData(game.k).exe || recipeExe(recipe, found.scan.exes) || (launcher ? found.exe : launch?.exe) || found.exe;
  // Steam's entry can be a .NET launcher, which the kit's Wine can't start (it has no Mono): VRChat 705's launch.exe
  // stopped at "err:mscoree:CLRRuntimeInfo_GetRuntimeHost Wine Mono is not installed" and VRChat.exe never ran.
  // The program detection found goes instead, when it is a native one. Not over the player's pick or the game's data.
  const dotnet = !picked && !gameData(game.k).exe && chosen && chosen === launch?.exe && found.exe && found.exe !== chosen
    ? await dotnetProgram(root, chosen) : false;
  if (dotnet && await dotnetProgram(root, found.exe) === false) {
    note(`install ${game.k}: Steam's entry ${chosen} is a .NET program, which can't start here (no Mono): ${found.exe} instead`);
    chosen = found.exe;
  }
  // Unreal's bootstrap says which program it starts and with what: a choice of its program or of one beside that
  // program follows it, as the bootstrap would (unrealBoot). Not over the player's own pick of a different program.
  const boot = ['uevr', 'openvr', 'openxr'].includes(found.method) ? await unrealBoot(root, found.scan.exes) : null;
  if (boot && chosen && (chosen === boot.from || dirOf(chosen) === dirOf(boot.exe)) && chosen !== boot.exe
    && (!picked || picked === boot.from || dirOf(picked) === dirOf(boot.exe))) {
    note(`install ${game.k}: Unreal's bootstrap ${boot.from} starts ${boot.exe}${boot.args ? ` ${boot.args}` : ''}: that instead of ${chosen}`);
    chosen = boot.exe;
    if (picked) picked = boot.exe;
  } else if (boot) {
    note(`install ${game.k}: Unreal's bootstrap ${boot.from} starts ${boot.exe}${boot.args ? ` ${boot.args}` : ''}`);
  }
  // A flat program that starts its VR build as a second program and quits (POOLS 565, vrBuild): the VR build, as the flat
  // one would start it. Steam's arguments still ask for VR. Not over the player's own pick or the game's data.
  const handoff = !picked && !gameData(game.k).exe && (found.method === 'openvr' || found.method === 'openxr') && chosen
    ? vrBuild(found.scan, chosen) : null;
  if (handoff) {
    note(`install ${game.k}: ${chosen} starts its VR build ${handoff} as a second program, which a tile can't: that instead`);
    chosen = handoff;
  }
  if (!chosen) throw new Error(`No game program in ${root}`);
  report('vr', 0);
  // Set up for another method before (Roboquest VR went to UEVR, and is native VR): that method's files
  // come out first, or UEVR's loader would still start over the game's own VR.
  // The same for another mod of the same kind, which the player picked over the one that's in (data/modfeed.js).
  const mod = recipe?.mod || (found.method === 'uevr' ? uevrPicked(game) : undefined);
  const other = Boolean(earlier && earlier.method === found.method && earlier.files?.length && earlier.mod !== mod
    && (found.method === 'uevr' || (found.method === 'mod' && earlier.mod)));
  if (other) note(`install ${game.k}: ${earlier.mod || 'the app’s own setup'} comes out for ${mod || 'the app’s own setup'}`);
  // Everything the new one needs is here before the old one's files go: a download that fails changes nothing.
  if (recipe && earlier && (other || earlier.method !== 'mod')) for (const part of recipe.parts) await fetchPart(job, part, report);
  const moved = earlier && (earlier.method !== found.method || other);
  const laid = laidProfile(root, earlier);
  if (moved) restoreFolder(root);
  let before = moved ? {...earlier, files: [], version: null} : earlier;
  const start = {...found, exe: chosen, before};
  const {placed, version, exe: named} = await putVr(job, game, root, start, report);
  // A native OpenXR game (nothing of ours beside it) or an OpenVR one (only OpenComposite's openvr_api.dll) keeps
  // no file another method put there. A record already saying openxr still listed UEVR's loader, uevr/ and
  // openxr_loader.dll from an earlier install, and UEVR started over the game's own VR (Roboquest VR 41:
  // `xrCreateInstance 'UEVR_RoboQuest-Win64-Shipping' ... -> -10` after the game's two instances, then faults).
  // Only these two methods: the others merge trees and list only what they newly placed.
  if (before) {
    const left = leftovers(found.method, before.files, placed);
    for (const file of left) clear(`${root}/${file.path}`);
    if (left.length) {
      note(`install ${game.k}: took back ${left.map(file => file.path).join(', ')} (another method's, not ${found.method}'s)`);
      before = {...before, files: before.files.filter(file => !left.includes(file)), version: null};
    }
  }
  // A Quest APK may have moved in beside its data (putQuest): its new place wins over the pick.
  const exe = (found.method === 'quest' && named) || picked || gameData(game.k).exe || named || chosen;
  // Unwrap Steam's DRM on the player's own copy (SteamStub) so the game runs offline: before programOf
  // re-reads the file, so a stripped copy no longer records steamstub and the game page drops the notice.
  // Not for a Quest APK (Android) and not for a method whose program isn't a Windows .exe.
  const unwrapped = found.method !== 'quest' ? await unwrapSteamStub(job, game, root, exe, placed, before) : null;
  // An EA game Playden signed in (publisher.js): its component's overrides, whatever VR method the game has
  const signed = publisherFiles(programFolder(root, exe));
  const signedWith = publisherOverrides(signed, start.modOverrides || recipe?.overrides || start.uevrOverrides || '');
  if (signed) note(`install ${game.k}: set up by Playden with its publisher's sign-in${signedWith ? `: ${signedWith}` : ''}`);
  const record = {key: game.k, name: game.n, exe, picked_exe: picked || undefined, custom_args: customArgs || undefined, method: found.method, source: before?.source || job.source, dir: root,
    // the VR mod's own copy of Steam's DLL isn't the game's (entry.js, steam_api 'own')
    steam_dir: chooseSteamDir(gameData(game.k).steam_api === 'own' ? {...found.scan, steam: found.scan.steam.filter(dir => !partFolders(recipe).some(to => dir === to || dir.startsWith(`${to}/`)))} : found.scan, exe),
    // the bootstrap's own arguments come first, as it passes them (unrealBoot)
    boot: boot ? `${boot.from} -> ${boot.exe}${boot.args ? ` ${boot.args}` : ''}` : undefined,
    args: hmdArgFor(found.method, [exe === boot?.exe ? boot.args : null, recipe?.args, launch?.args, unrealVr(found.method, exe, launch?.args || '') && '-vr',
      unityVrArg(root, exe, found.method, [recipe?.args, launch?.args, customArgs].filter(Boolean).join(' '))].filter(Boolean).join(' ')),
    overrides: start.modOverrides || recipe?.overrides || start.uevrOverrides || undefined,
    publisher_overrides: signedWith || undefined,
    locale: gameData(game.k).registry ? archiveLocale(root) || undefined : undefined,
    // what the game's Nexus mods need of its tile (nexusmods.js, tiles.js setAddons): they stay in through a reinstall
    addon_overrides: earlier?.addon_overrides, addon_settings: earlier?.addon_settings,
    // what a game's own UEVR setup put in (uevr.js packs): its version, the player's mod, what didn't download
    uevr: start.uevr || undefined,
    mod,   // the community mod that's in, so another one can take its place cleanly
    mod_setup: start.kept ? before?.mod_setup : setupOf(recipe),   // and which version of its maker's recipe (a profile's is in uevr)
    ...await programOf(root, exe),
    eac: found.scan.eac || undefined,
    // Viveport's licence check, which asks the Viveport client (never on a PS5): recorded for the game page.
    viveport_drm: found.scan.viveport != null || undefined,
    // Steam's DRM unwrapped on the player's own copy (no longer steamstub): the game page says so.
    unwrapped: unwrapped?.stripped || undefined,
    // why a wrapped copy stayed wrapped (stubIsTheirs), for the game page and reports
    wrapped_why: unwrapped && !unwrapped.stripped ? unwrapped.why : undefined,
    // the start-up check looks again at a copy whose ownership may still be shown (recheckSteamStubs)
    ...(unwrapped?.retry ? {stub_check: undefined} : {}),
    // The folder Ghost VR made for a download (Remove deletes it); none for a folder of the player's own.
    home: job.detail.home || before?.home || null,
    version: version || before?.version || null, tile: before?.tile || null,
    files: [...(before?.files || []).filter(file => !placed.some(item => item.path === file.path)), ...placed]};
  report('tile', 0);
  record.tile = await publishTile(game, record, progress => report('tile', progress));
  // a reinstall keeps the player's graphics choice (putUevrTopSettings wrote ours; tiles.js setOwnGraphics)
  if (record.tile && found.method === 'uevr') await syncUevrProfile(record.tile, record, laid);
  if (before?.tile && found.method === 'uevr') writeUevrScripts(record.tile, record);
  // the head-gesture d-pad (tiles.js uevrDpadOnce): a new UEVR tile gets it before its first start
  if (record.tile && found.method === 'uevr') uevrDpadOnce(record.tile, record);
  // and r.OneFrameThreadLag 0, which stops the world shaking with the head (tiles.js uevrFrameLagOnce)
  if (record.tile && found.method === 'uevr') uevrFrameLagOnce(record.tile, record);
  if (record.tile) syncEyes(record.tile);   // a player's "one eye at a time" into what was just written
  if (record.tile) syncGraphics(record.tile);
  if (record.tile) syncFirstPerson(record.tile);   // a player's third-person view kept over a reinstall
  FileSystem.writeFile(`${root}/${GAME_FILE}`, `${JSON.stringify(record, null, 2)}\n`, {sync: true});
  FileSystem.chmod(`${root}/${GAME_FILE}`, 0o666);
  // a Quest game's links to its expansion files and data folders (queststorage.js), there for its first start
  if (record.tile && found.method === 'quest') refreshQuestTile(record.tile);
  return record;
}

/** Takes back what Ghost VR put beside a game in a folder that stays: the originals return. */
export function restoreFolder(root, record = folderRecord(root)) {
  if (!record) return;
  for (const file of [...(record.files || [])].reverse()) {
    const target = `${root}/${file.path}`;
    // A file of the game's that Ghost VR moved (a Quest APK, in beside its data) goes back.
    if (file.moved) {
      if (FileSystem.exists(target) && !FileSystem.exists(`${root}/${file.moved}`)) FileSystem.rename(target, `${root}/${file.moved}`);
      continue;
    }
    clear(target);
    if (file.original && FileSystem.exists(`${target}${ORIGINAL}`)) FileSystem.rename(`${target}${ORIGINAL}`, target);
    // Folders that held only our files go too.
    for (let dir = dirOf(file.path); dir && !list(`${root}/${dir}`).length; dir = dirOf(dir)) FileSystem.remove(`${root}/${dir}`);
  }
  if (FileSystem.exists(`${root}/openvr_api.dll${ORIGINAL}`)) FileSystem.rename(`${root}/openvr_api.dll${ORIGINAL}`, `${root}/openvr_api.dll`);
  clear(`${root}/${GAME_FILE}`);
}

/** Removes a game: its tile first, as tiles.js orders that, then our folder, or in a folder of the
 * player's own only what Ghost VR added. Saves stay in the Wine prefix. */
export async function runRemove(job, game, report) {
  const {path, tile, source} = job.detail;
  report('remove', 0.1);
  const record = folderRecord(path);   // before the tile's own goes
  if (tile) await removeTile(tile);
  report('remove', 0.6);
  if (source === 'folder') restoreFolder(path, record);
  else await tool('rmtree', {path: record?.home || `${DATA_DIR}/pc/${folderFor(game)}`});
  report('remove', 1);
}
