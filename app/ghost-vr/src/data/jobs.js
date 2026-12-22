// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The install queue: getting a game (Steam, a pasted link or a folder), putting its VR build in and
// making its Home tile. One job runs at a time; the Downloads screen and the game page watch it.
// Links and folders do the real work in install.js, in the desktop preview too. Steam's download runs
// in the engine on the console; the preview has no engine and walks its steps on a timer instead.
import {FileSystem, Power} from '@ps5-react/core';
import {gameByKey} from '../catalog/index.js';
import {ON_CONSOLE, addPreviewInstall, installInfo, refreshInstalled} from './console.js';
import {folderFor, runInstall, runRemove} from './install.js';
import {installPayloadMod, removePayloadMod} from './payloadmods.js';
import {installFileMod, removeFileMod} from './ps5files.js';
import {installApp, removeApp} from './apps.js';
import {DATA_DIR, note, setCustomType} from './state.js';
import {downloadApp} from './steam.js';
import {drives, preferredDrive} from './drives.js';
import {gameWantsNexus} from './modfeed.js';
import {nexusState} from './nexus.js';
import {forgetUpscalers, installUpscaler, removeUpscaler} from './upscaling.js';
import {holdMods, installNexusMod, releaseMods, removeNexusMod, removeNexusMods} from './nexusmods.js';

export const STEPS = {
  steam: ['download', 'verify', 'vr', 'tile'],
  link: ['download', 'verify', 'unpack', 'vr', 'tile'],
  folder: ['scan', 'vr', 'tile'],
  vr: ['vr', 'tile'],
  remove: ['remove'],
  // A PS5 game's payload mod (payloadmods.js): Install VR / Update VR, and Remove VR.
  payloadmod: ['download', 'verify', 'vr', 'start'],
  'payloadmod-remove': ['remove'],
  // A PS5 game's file mod (ps5files.js).
  filemod: ['download', 'unpack', 'files'],
  'filemod-remove': ['remove'],
  // A mod that's an app of its own (apps.js).
  appmod: ['download', 'unpack', 'files', 'tile'],
  'appmod-remove': ['remove'],
  // A mod from Nexus Mods in a PC game here (nexusmods.js). A game can have several waiting.
  nexusmod: ['download', 'unpack', 'files'],
  'nexusmod-remove': ['remove'],
  // AI upscaling in a PC game here (upscaling.js).
  upscaler: ['download', 'unpack', 'files'],
  'upscaler-remove': ['remove'],
};

export const STEP_LABEL = {download: 'Download', verify: 'Verify', unpack: 'Unpack', scan: 'Check files',
  vr: 'Install VR', tile: 'Make tile', start: 'Start', files: 'Put in', remove: 'Remove'};

let jobs = [];     // the live jobs: the code running one changes it in place
let shown = [];    // what screens read: a copy of each job per change, so a memo'd row sees a new job and redraws
let nextId = 1;
const listeners = new Set();
const emit = () => { shown = jobs.map(job => ({...job})); for (const listener of listeners) listener(); };

export const getJobs = () => shown;
export const subscribeJobs = listener => { listeners.add(listener); return () => listeners.delete(listener); };
export const jobFor = key => jobs.find(job => job.key === key && job.state !== 'done' && job.state !== 'failed') || null;

const live = job => job.state === 'queued' || job.state === 'running';
const forMod = job => job.source.startsWith('nexusmod');
/** A Nexus mod's job: the waiting or running one, else the last that ended, or null. */
export const modJob = (key, id, list = jobs) => {
  const mine = list.filter(job => forMod(job) && job.key === key && job.detail.nexus.id === id);
  return mine.find(live) || mine.at(-1) || null;
};

/** Queues a job: source is steam | link | folder | vr | remove | payloadmod | filemod | appmod | nexusmod, the last four also with -remove; detail carries the link,
 * folder path, (payload and file mods) the game's title ID on this console or a Nexus mod ({nexus: {id, gid, domain, name, by}, file}), and `undo` to call when it fails or is stopped. */
export function enqueue(game, source, detail = {}) {
  const existing = detail.nexus
    ? jobs.find(job => live(job) && job.source === source && job.key === game.k && job.detail.nexus.id === detail.nexus.id && job.detail.file?.id === detail.file?.id)
    : jobFor(game.k);
  if (existing) return existing;
  // A download goes to the drive chosen in Settings when it is queued.
  if (source === 'steam' || source === 'link') detail = {base: preferredDrive(drives()).base, ...detail};
  const job = {id: nextId++, key: game.k, name: detail.nexus ? `${detail.nexus.name} · ${game.n}` : game.n, type: game.t, source, detail, steps: STEPS[source],
    step: 0, progress: 0, state: 'queued', error: null, startedAt: 0};
  jobs.push(job);
  emit();
  pump();
  return job;
}

export function cancel(id) {
  const job = jobs.find(j => j.id === id);
  if (!job || job.state === 'done') return;
  if (job.state === 'queued') job.detail.undo?.();
  job.state = 'failed';
  job.error = 'Cancelled';
  job.stop?.();
  emit();
  pump();
}

export function clearFinished() {
  jobs = jobs.filter(job => job.state === 'queued' || job.state === 'running');
  emit();
}

function pump() {
  if (jobs.some(job => job.state === 'running')) return;
  const job = jobs.find(j => j.state === 'queued');
  Power.keepAwake(Boolean(job));   // a big download runs with nobody touching the controller
  if (!job) return;
  job.state = 'running';
  job.startedAt = Date.now();
  emit();
  (job.source === 'steam' ? runSteam(job) : runReal(job)).then(() => {
    if (job.state === 'running') job.state = 'done';
  }, error => {
    if (job.state === 'running') {
      job.state = 'failed';
      job.error = error?.message || String(error);
      note(`job ${job.source} ${job.key}: ${job.error}`);
    }
    job.detail.undo?.();   // a mod picked for this install that didn't go in (ui/modparts.jsx)
  }).finally(() => { refreshInstalled(); emit(); pump(); });
}

// --- links and folders -----------------------------------------------------------------------

const reporter = job => (step, progress, extra = {}) => {
  job.step = Math.max(0, job.steps.indexOf(step));
  job.progress = progress;
  job.bytes = extra.bytes;
  job.total = extra.total;
  job.wait = extra.wait || null;   // what the player has to do for it to go on ('nexus': press Download on the page that opened)
  emit();
};

/** A game whose VR mod is on Nexus Mods needs the player's account there: said before a download of the game, not after it. */
const signInFirst = game => {
  if (gameWantsNexus(game) && !nexusState()) throw new Error(`${game.n}’s VR mod comes from Nexus Mods. Sign in to Nexus Mods in Settings, then try again`);
};

function runReal(job) {
  if (job.source === 'payloadmod') return installPayloadMod(job, gameByKey(job.key), reporter(job));
  if (job.source === 'payloadmod-remove') return removePayloadMod(job, gameByKey(job.key), reporter(job));
  if (job.source === 'filemod') return installFileMod(job, gameByKey(job.key), reporter(job));
  if (job.source === 'filemod-remove') return removeFileMod(job, gameByKey(job.key), reporter(job));
  if (job.source === 'appmod') return installApp(job, gameByKey(job.key), reporter(job));
  if (job.source === 'appmod-remove') return removeApp(job, gameByKey(job.key), reporter(job));
  if (job.source === 'nexusmod') return installNexusMod(job, gameByKey(job.key), reporter(job));
  if (job.source === 'nexusmod-remove') return removeNexusMod(job, gameByKey(job.key), reporter(job));
  if (job.source === 'upscaler') return installUpscaler(job, gameByKey(job.key), reporter(job));
  if (job.source === 'upscaler-remove') return removeUpscaler(job, gameByKey(job.key), reporter(job));
  const run = job.source === 'remove' ? runRemove : runInstall;
  // a folder of the player's own stays, as it was before Ghost VR and its mods
  if (job.source === 'remove' && job.detail.source === 'folder') removeNexusMods(gameByKey(job.key));
  if (job.source !== 'remove') signInFirst(gameByKey(job.key));
  return Promise.resolve(run(job, gameByKey(job.key), reporter(job))).then(record => {
    // a game the player added by name takes the VR method its files showed
    if (job.source !== 'remove' && record?.method) setCustomType(job.key, record.method);
    forgetUpscalers(record?.tile);
    return record;
  });
}

// --- Steam --------------------------------------------------------------------------------------

/** The depots go where a link's game goes, then it's the same job as a folder from there on. */
async function runSteamDownload(job) {
  const game = gameByKey(job.key);
  signInFirst(game);
  const base = job.detail.base || DATA_DIR;
  // another Steam version of a game Ghost VR downloaded goes into the same folder (detail.path)
  const path = job.detail.path || `${base}/pc/${folderFor(game)}`;
  const report = reporter(job);
  FileSystem.mkdir(`${base}/pc`, {recursive: true});
  const tile = installInfo(game)?.tile;
  holdMods(path, tile);
  try {
    await downloadApp(job, job.detail.appid, path, report, {branch: job.detail.branch || ''});
  } finally {
    releaseMods(path, tile);
  }
  job.detail.path = job.detail.home = path;
  const record = await runInstall(job, game, report);
  if (record?.method) setCustomType(job.key, record.method);
  forgetUpscalers(record?.tile);
  return record;
}

function runSteam(job) {
  if (ON_CONSOLE) return runSteamDownload(job);
  return new Promise(resolve => {
    const total = job.source === 'steam' ? 4.2e9 : job.source === 'link' ? 2.6e9 : 0;
    const tick = () => {
      if (job.state !== 'running') { resolve(); return; }
      const step = job.steps[job.step];
      const rate = step === 'download' ? 0.035 : 0.12;
      job.progress = Math.min(1, job.progress + rate);
      if (step === 'download' && total) { job.total = total; job.bytes = Math.round(total * job.progress); }
      if (job.progress >= 1) {
        if (job.step === job.steps.length - 1) {
          addPreviewInstall(job.key, {vr: job.type, source: job.source});
          emit();
          resolve();
          return;
        }
        job.step += 1;
        job.progress = 0;
      }
      emit();
      setTimeout(tick, 120);
    };
    tick();
  });
}
