// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// AI upscaling for a PC game that has DLSS, FSR 2/3 or XeSS of its own: OptiScaler stands in for those and hands the game's
// pictures to our upscaler (pc/upscale), which draws with FSR 4, FSR 3 or the player's own DLSS files, sharp where the eyes
// look. Which one, where and how big are picture settings (vrset.js, live in the headset); this puts the files in and out.
//   Shared by every game, in <data>/upscale: our DLL, fsr4/, fsr3/, dlss/ and what goes into a game (opti/). All of it but our
// DLL comes from its makers' own releases on the player's console. Into a game go OptiScaler, under a name the game loads by
// itself, and its settings, as one entry of the mod list (nexusmods.js), so an update, a reinstall and Remove treat it as a mod.
//   A first run that ends in a crash takes it out again (`left`, shown on the page).
import {FileSystem} from '@ps5-react/core';
import {tool} from './engine.js';
import {fetchAsset, named, releaseWith, unzip} from './install.js';
import {inMods} from './nexusmods.js';
import {usesEac} from './console.js';
import {needSpace} from './drives.js';
import {dropFile} from './nexus.js';
import {lastRunFacts} from './reports.js';
import {DATA_DIR, note} from './state.js';
import {is32Bit, writeUevrScripts} from './tiles.js';
import {clearUpscaling, keepUpscaling, textOf, upscalingOf} from './upscalerstate.js';

const SHARED = `${DATA_DIR}/upscale`;
const KIT = '/app0/data/kit';
const OURS = 'amd_fidelityfx_upscaler_dx12.dll';   // the name OptiScaler looks for
const OPTI = {repo: 'optiscaler/OptiScaler', tag: 'v0.9.5', asset: 'Optiscaler_0.9.5-final.20261116.7z',
  sha256: '77e3ed76bed04e1fb32bacb5a72799ff172f3da22ed5231c0cf3e84fe6761662'};
// FSR 4 on this console's kind of GPU (AMD's own needs a newer one): a fork for the BC-250, the PS5 chip's sibling
const FSR4 = {repo: 'daniel-h-0/bc250-fsr4-fork', tag: 'v4.0.0-rc12', asset: 'bc250-fsr4-dll-4.0.0-rc12.zip',
  sha256: '646778a0d06c42bf3cdcc99f9396680f5cc4a33658b90c0889fd15751bfb800d'};
/** The player's own DLSS files (HelixSR's, made from NVIDIA's DLL), never ours to give. */
export const DLSS_FOLDER = `${DATA_DIR}/mods/dlss`;
const HELIX = /^amd_fidelityfx_(upscaler_)?dx12\.dll$/i;

/** What the first install fetches, for every game (the two packages above). */
export const UPSCALER_BYTES = 124e6;

// What a game's folder says it has, best first: what OptiScaler takes the place of
const HAS = [
  ['DLSS', /^(nvngx_dlss|sl\.interposer|sl\.dlss)\.dll$/i],
  ['FSR', /^(ffx_fsr2_api(_dx12)?(_x64)?|ffx_fsr3(upscaler)?(_dx12)?(_x64)?|amd_fidelityfx_(dx12|upscaler_dx12|loader_dx12))\.dll$/i],
  ['XeSS', /^libxess(_dx11)?\.dll$/i],
];
// Names Windows programs load by themselves, first one free: dxgi needs no word to Wine (entry.js OVERRIDES)
const PROXIES = ['dxgi', 'winmm', 'version'];

const list = path => { try { return FileSystem.readDir(path) || []; } catch { return []; } };
const clear = path => { if (FileSystem.exists(path)) FileSystem.removeTree(path); };
const dirOf = path => (path.includes('/') ? path.slice(0, path.lastIndexOf('/')) : '');
const join = (...parts) => parts.filter(Boolean).join('/');

/** Looks through a game's folder for an upscaler's files, a few folders at a time so the page stays quick. */
export async function lookForUpscalers(root, most = 6000) {
  const found = new Set(), queue = [''];
  for (let n = 0; queue.length && n < most; n++) {
    const rel = queue.shift();
    for (const entry of list(join(root, rel))) {
      if (entry.isDirectory) { if (!entry.name.startsWith('.')) queue.push(join(rel, entry.name)); continue; }
      for (const [name, mark] of HAS) if (mark.test(entry.name)) found.add(name);
    }
    if (n % 40 === 39) await new Promise(resolve => { setTimeout(resolve, 0); });
  }
  return HAS.map(([name]) => name).filter(name => found.has(name));
}
/** The same for a game here, once: kept until its files change (forgetUpscalers). */
export async function knowUpscalers(info) {
  const was = upscalingOf(info.tile);
  if (was.has) return was;
  const has = await lookForUpscalers(info.path);
  const now = {...upscalingOf(info.tile), has};
  keepUpscaling(info.tile, now);
  if (has.length) note(`upscaling: ${info.tile} has ${has.join(', ')}`);
  return now;
}
/** A game's files changed: look again the next time its page is open. */
export function forgetUpscalers(title) {
  if (!title) return;
  const was = upscalingOf(title);
  if (!was.has) return;
  if (was.on || was.left) keepUpscaling(title, {...was, has: null}); else clearUpscaling(title);
}

/** Why a game can't have it, or ''. */
export const upscalingBlocker = game => (usesEac(game) ? 'Its anti-cheat would stop the game.' : '');

// --- the shared files ------------------------------------------------------------------------------

const versions = () => { try { return JSON.parse(textOf(`${SHARED}/versions.json`)); } catch { return {}; } };
const saveVersions = now => FileSystem.writeFile(`${SHARED}/versions.json`, `${JSON.stringify(now)}\n`, {sync: true});
const quiet = {stop: null};
const complete = now => now.opti === OPTI.tag && now.fsr4 === FSR4.tag;
/** The shared files are here already: nothing to download for one more game. */
export const upscalersHere = () => complete(versions());
/** A file moved into the shared folder; what a running game has open stays its own until it ends. */
function lay(from, to) {
  FileSystem.mkdir(dirOf(to), {recursive: true});
  if (FileSystem.exists(to)) FileSystem.remove(to);
  FileSystem.rename(from, to);
  FileSystem.chmod(to, 0o777);
}

/** Our own DLL, from the app: new with an app update. */
async function layOurs() {
  const now = textOf(`${KIT}/upscale.txt`).trim();
  if (!now) throw new Error('This Ghost VR has no upscaler in it');
  if (versions().ours === now && FileSystem.exists(`${SHARED}/${OURS}`)) return false;
  const stage = `${SHARED}/.ours`;
  FileSystem.mkdir(SHARED, {recursive: true});
  await unzip(quiet, `${KIT}/upscale.zip`, stage);
  lay(`${stage}/${OURS}`, `${SHARED}/${OURS}`);
  clear(stage);
  saveVersions({...versions(), ours: now});
  return true;
}

const dlssHome = () => [DLSS_FOLDER, ...list(DLSS_FOLDER).filter(entry => entry.isDirectory).map(entry => `${DLSS_FOLDER}/${entry.name}`)]
  .find(dir => list(dir).some(entry => HELIX.test(entry.name)));
export const hasDlssFiles = () => Boolean(dlssHome());
/** The player's DLSS files: HelixSR's folder as they put it there, under the name our DLL looks for. */
async function layDlss() {
  const home = dlssHome();
  const sign = home ? list(home).filter(entry => !entry.isDirectory).map(entry => `${entry.name}:${entry.size}`).sort().join('|') : '';
  if ((versions().dlss || '') === sign) return false;
  clear(`${SHARED}/dlss`);
  if (home) {
    await tool('copy', {from: home, to: `${SHARED}/dlss`});
    const main = list(`${SHARED}/dlss`).find(entry => HELIX.test(entry.name)).name;
    lay(`${SHARED}/dlss/${main}`, `${SHARED}/dlss/gvr_dlss.dll`);
  }
  saveVersions({...versions(), dlss: sign});
  note(`upscaling: ${home ? 'DLSS from the player’s own files' : 'no DLSS files any more'}`);
  return true;
}

async function part(job, it, report, put) {
  const stage = `${SHARED}/.part`;
  const zip = await fetchAsset(job, await releaseWith(it, named(it.asset), it.asset), it.asset, it.repo, (step, done, extra) => report('download', done, extra), it.sha256);
  report('unpack', 0);
  await unzip(job, zip, stage);
  try { put(stage); } finally { clear(stage); }
  dropFile(zip);
}

async function ensureShared(job, report) {
  const now = versions();
  if (!complete(now)) needSpace(DATA_DIR, 600e6, 'The upscaler');
  await layOurs();
  if (now.opti !== OPTI.tag || !FileSystem.exists(`${SHARED}/opti/OptiScaler.dll`) || !FileSystem.exists(`${SHARED}/fsr3/gvr_fsr3.dll`)) {
    await part(job, OPTI, report, stage => {
      for (const name of ['OptiScaler.dll', 'fakenvapi.dll', 'fakenvapi.ini']) if (FileSystem.exists(`${stage}/${name}`)) lay(`${stage}/${name}`, `${SHARED}/opti/${name}`);
      lay(`${stage}/${OURS}`, `${SHARED}/fsr3/gvr_fsr3.dll`);   // AMD's own, with FSR 3.1 in it
      for (const entry of list(`${stage}/Licenses`)) lay(`${stage}/Licenses/${entry.name}`, `${SHARED}/licenses/${entry.name}`);
    });
    saveVersions({...versions(), opti: OPTI.tag});
  }
  if (now.fsr4 !== FSR4.tag || !FileSystem.exists(`${SHARED}/fsr4/gvr_fsr4.dll`)) {
    await part(job, FSR4, report, stage => {
      lay(`${stage}/${OURS}`, `${SHARED}/fsr4/gvr_fsr4.dll`);
      for (const entry of list(`${stage}/notices`)) lay(`${stage}/notices/${entry.name}`, `${SHARED}/licenses/fsr4-${entry.name}`);
    });
    saveVersions({...versions(), fsr4: FSR4.tag});
  }
  await layDlss();
}

/** OptiScaler's settings for every game: AMD's interface for DirectX 12, where our DLL answers; its own FSR 3.1 for DirectX 11;
 * nothing of its own on the screen, no frame generation, no calls home. The rest is as it ships. */
export const optiIni = () => ['; Ghost VR', '[Upscalers]', 'Dx12Upscaler=fsr31', 'Dx11Upscaler=fsr31', '', '[Libraries]', `FfxDx12SRPath=Z:${SHARED.replace(/\//g, '\\')}`, '',
  '[FrameGen]', 'Enabled=false', '', '[FSR]', 'Fsr4Update=false', 'Fsr4DoNotLoadAmdxc64=true', 'FsrAgilitySDKUpgrade=false', '', '[Menu]', 'OverlayMenu=false', 'DisableSplash=true', '',
  '[Plugins]', 'LoadAsiPlugins=false', '', '[Log]', 'LogToFile=true', 'LogLevel=2', 'LogAsync=true', '', '[Hotfix]', 'CheckForUpdate=false', ''].join('\r\n');

// --- in and out ------------------------------------------------------------------------------------

/** job.detail: {}: puts it into a game here. */
export async function installUpscaler(job, game, report, facts = lastRunFacts) {
  const why = upscalingBlocker(game);
  if (why) throw new Error(why);
  const alive = () => { if (job.state !== 'running') throw new Error('Cancelled'); };
  report('download', 0);
  await inMods(game, async ({here, state, putIn, takeOut, spelled, overridesOf, entry}) => {
    if (!here.tile) throw new Error(`Set up ${game.n} first`);
    if (here.exe && await is32Bit(`${here.path}/${here.exe}`)) throw new Error('This game is a 32-bit program, which no upscaler is made for');
    const known = await knowUpscalers(here);
    if (!known.has.length) throw new Error(`${game.n} has no DLSS, FSR or XeSS of its own to stand in for`);
    await ensureShared(job, report);
    alive();
    report('files', 0);
    for (const old of state.mods.filter(one => one.upscaler)) takeOut(old);
    const home = dirOf(here.exe || ''), stage = `${here.path}/.ghostvr-upscale-stage`;
    const proxy = PROXIES.find(name => !FileSystem.exists(`${here.path}/${spelled(join(home, `${name}.dll`))}`));
    if (!proxy) throw new Error('This game already has a file in every place OptiScaler can go');
    clear(stage);
    const mod = entry({upscaler: true, name: 'OptiScaler', by: 'the OptiScaler team', version: OPTI.tag});
    state.mods.push(mod);
    try {
      await tool('copy', {from: `${SHARED}/opti`, to: stage});
      putIn(mod, {from: `${stage}/OptiScaler.dll`, to: join(home, `${proxy}.dll`)});
      for (const name of ['fakenvapi.dll', 'fakenvapi.ini']) if (FileSystem.exists(`${stage}/${name}`)) putIn(mod, {from: `${stage}/${name}`, to: join(home, name)});
      putIn(mod, {text: optiIni(), to: join(home, 'OptiScaler.ini')});
      mod.overrides = overridesOf(mod, home);
    } finally { clear(stage); }
    keepUpscaling(here.tile, {...known, on: true, left: false, trial: facts(here.tile)?.mark || 'first'});
    if (here.method === 'uevr') writeUevrScripts(here.tile);
    note(`upscaling: in ${game.k} as ${proxy}.dll, for its ${known.has.join(', ')}`);
  });
  report('files', 1);
}

const out = (game, left) => inMods(game, ({here, state, takeOut}) => {
  for (const old of state.mods.filter(one => one.upscaler)) takeOut(old);
  if (!here.tile) return;
  keepUpscaling(here.tile, {...upscalingOf(here.tile), on: false, trial: '', left});
  if (here.method === 'uevr') writeUevrScripts(here.tile);
  note(`upscaling: out of ${game.k}${left ? ' after a crash' : ''}`);
});
export async function removeUpscaler(job, game, report) {
  report('remove', 0.1);
  await out(game, false);
  report('remove', 1);
}

/** At the app's start, for the games that have it: a first run that crashed takes it out, one that went well settles it; our
 * DLL and the player's DLSS files are brought up to date. `games`: [{game, title}]. */
export async function refreshUpscaling(games, facts = lastRunFacts) {
  const on = games.filter(({title}) => upscalingOf(title).on);
  for (const {game, title} of on) {
    const was = upscalingOf(title);
    let run;
    try { run = facts(title); } catch { run = null; }
    // 'none': in from before 1.5.6, when no run had a mark (reports.js markOf): whether it was played since isn't known, so it stays
    if (was.trial === 'none') { keepUpscaling(title, {...was, trial: ''}); continue; }
    if (!was.trial || !run?.mark || run.mark === was.trial || !run.end) continue;
    if (run.end === 'unhandled' || run.end === 'early') await out(game, true);
    else keepUpscaling(title, {...was, trial: ''});
  }
  if (!FileSystem.exists(`${SHARED}/${OURS}`)) return;
  if (await layOurs()) note('upscaling: our DLL is up to date');
  await layDlss();
}
