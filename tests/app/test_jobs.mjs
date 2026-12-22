// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The install queue's store (app/ghost-vr/src/data/jobs.js) as screens read it: each change hands them a
// new copy of the job, so the Downloads screen's memo'd rows redraw with the progress. They used to get
// the same object back, changed in place, and the bar only moved when a button press redrew the screen.
// A PS5 game's payload mod (Install VR / Remove VR) goes to payloadmods.js with its own steps.
import {mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-jobs-'));
const stubs = join(temp, 'stubs');
mkdirSync(stubs);
globalThis.__gvRun = null;
globalThis.__gvPayload = [];
const files = {
  'core.mjs': 'export const FileSystem = {mkdir() {}}, Power = {keepAwake() {}};',
  'catalog.mjs': "export const gameByKey = key => ({k: key, n: 'Game', t: 'uevr'});",
  'console.mjs': 'export const ON_CONSOLE = false, addPreviewInstall = () => {}, refreshInstalled = () => {}, installInfo = () => null;',
  'install.mjs': 'export const folderFor = () => "game", runRemove = async () => {}, runInstall = (job, game, report) => globalThis.__gvRun(report);',
  'payloadmods.mjs': `export const installPayloadMod = async (job, game, report) => { globalThis.__gvPayload.push(['install', job.detail.id, job.steps.join(' ')]); report('start', 1); return {tag: 'v1'}; },
    removePayloadMod = async (job, game, report) => { globalThis.__gvPayload.push(['remove', job.detail.id, job.steps.join(' ')]); report('remove', 1); return {}; };`,
  'ps5files.mjs': `export const installFileMod = async (job, game, report) => { globalThis.__gvPayload.push(['install files', job.detail.id, job.steps.join(' ')]); report('start', 1); return {tag: 'v1'}; },
    removeFileMod = async (job, game, report) => { globalThis.__gvPayload.push(['remove files', job.detail.id, job.steps.join(' ')]); report('remove', 1); return {}; };`,
  'apps.mjs': `export const installApp = async (job, game, report) => { globalThis.__gvPayload.push(['install app', job.detail.mod, job.steps.join(' ')]); report('tile', 1); return {tag: 'v1'}; },
    removeApp = async (job, game, report) => { globalThis.__gvPayload.push(['remove app', job.detail.mod, job.steps.join(' ')]); report('remove', 1); return {}; };`,
  'state.mjs': "export const DATA_DIR = '/data/ghostvr', note = () => {}, setCustomType = () => {};",
  'steam.mjs': 'export const downloadApp = async () => {}, steamState = () => ({signedIn: false}), ownsApp = () => true, verifiedOwned = async () => null;',
  'drives.mjs': "export const drives = () => [], preferredDrive = () => ({base: '/data/ghostvr'});",
};
for (const [name, text] of Object.entries(files)) writeFileSync(join(stubs, name), text);
const url = name => pathToFileURL(join(stubs, name)).href;
const code = readFileSync(join(source, 'jobs.js'), 'utf8')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`)
  .replace("'../catalog/index.js'", `'${url('catalog.mjs')}'`)
  .replace("'./console.js'", `'${url('console.mjs')}'`)
  .replace("'./install.js'", `'${url('install.mjs')}'`)
  .replace("'./payloadmods.js'", `'${url('payloadmods.mjs')}'`)
  .replace("'./ps5files.js'", `'${url('ps5files.mjs')}'`)
  .replace("'./apps.js'", `'${url('apps.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./steam.js'", `'${url('steam.mjs')}'`)
  .replace("'./drives.js'", `'${url('drives.mjs')}'`)
  .replace("'./modfeed.js'", `'data:text/javascript,export const gameWantsNexus = game => Boolean(game.nexus)'`).replace("'./nexus.js'", `'data:text/javascript,export const nexusState = () => null'`).replace("'./upscaling.js'", `'data:text/javascript,export const forgetUpscalers = tile => { (globalThis.__forgot ||= []).push(tile); }, removeUpscaler = async () => {}, installUpscaler = async (job, game) => globalThis.__upscaler?.(job, game)'`).replace("'./nexusmods.js'", `'data:text/javascript,export const holdMods = () => {}, releaseMods = () => {}, removeNexusMods = () => {}, removeNexusMod = async () => {}, installNexusMod = (job, game) => globalThis.__nexusmod?.(job, game)'`);
writeFileSync(join(stubs, 'jobs.mjs'), code);
const {STEP_LABEL, clearFinished, enqueue, getJobs, subscribeJobs, modJob} = await import(url('jobs.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };

let report, finish, calls = 0;
globalThis.__gvRun = progress => { report = progress; return new Promise(resolve => { finish = resolve; }); };
subscribeJobs(() => { calls += 1; });
enqueue({k: 'steam:1', n: 'Game', t: 'uevr'}, 'folder', {path: '/x'});
const before = getJobs()[0];
expect('running', before?.state === 'running' && calls > 0);
report('vr', 0.5);
const after = getJobs()[0];
expect('a change gives screens a new job, so a memo\'d row redraws', after !== before && after.progress === 0.5 && after.step === 1);
expect('the copy they had before is left as it was', before.progress === 0);
expect('the same snapshot until the next change', getJobs() === getJobs());
finish();
await new Promise(resolve => setTimeout(resolve, 0));
expect('done shows too', getJobs()[0].state === 'done');

clearFinished();
const gta = {k: 'ps5:PPSA38500', n: 'Grand Theft Auto VI', t: 'ps5vr'};
enqueue(gta, 'payloadmod', {id: 'PPSA38500'});
await new Promise(resolve => setTimeout(resolve, 0));
enqueue(gta, 'payloadmod-remove', {id: 'PPSA38500'});
await new Promise(resolve => setTimeout(resolve, 0));
expect('Install VR and Remove VR of a payload mod go to payloadmods.js, with their steps',
  JSON.stringify(globalThis.__gvPayload) === JSON.stringify([['install', 'PPSA38500', 'download verify vr start'], ['remove', 'PPSA38500', 'remove']]));
globalThis.__gvPayload.length = 0;
for (const source of ['filemod', 'filemod-remove']) {   // a game has one job at a time
  enqueue(gta, source, {id: 'my-mod'});
  await new Promise(resolve => setTimeout(resolve, 0));
}
expect('and a file mod of a PS5 game to ps5files.js',
  JSON.stringify(globalThis.__gvPayload) === JSON.stringify([['install files', 'my-mod', 'download unpack files'], ['remove files', 'my-mod', 'remove']]));
globalThis.__gvPayload.length = 0;
const java = {k: 'ps5:PPSA73642', n: 'Minecraft: Java Edition', t: 'ps5vr'};
for (const source of ['appmod', 'appmod-remove']) {
  enqueue(java, source, {mod: 'mcvr'});
  await new Promise(resolve => setTimeout(resolve, 0));
}
expect('and a mod that is an app of its own to apps.js',
  JSON.stringify(globalThis.__gvPayload) === JSON.stringify([['install app', 'mcvr', 'download unpack files tile'], ['remove app', 'mcvr', 'remove']]));
expect('both end done, the install on its last step (Start)', getJobs().every(job => job.state === 'done') && getJobs()[0].step === 3
  && STEP_LABEL.start === 'Start');

// Nexus mods (nexusmods.js): a game can have several waiting, each once
clearFinished();
const nexus = [], flat = {k: 'steam:1', n: 'Game', t: 'openvr'};
globalThis.__nexusmod = async job => { nexus.push(`${job.detail.nexus.name}/${job.detail.file.id}`); await new Promise(resolve => { setTimeout(resolve, 2); }); if (job.detail.nexus.id === 2) throw new Error('no'); };
for (const [id, file] of [[1, 1], [2, 1], [1, 1], [1, 2]]) enqueue(flat, 'nexusmod', {nexus: {id, gid: 9, name: `mod ${id}`}, file: {id: file}});
expect('several Nexus mods of one game wait their turn, the same one only once', getJobs().length === 3 && getJobs()[0].name === 'mod 1 · Game' && modJob('steam:1', 2).state === 'queued');
await new Promise(resolve => { setTimeout(resolve, 60); });
expect('each is run, and one that fails doesn’t stop the rest', JSON.stringify(nexus) === JSON.stringify(['mod 1/1', 'mod 2/1', 'mod 1/2']) && getJobs().map(job => job.state).join() === 'done,failed,done' && modJob('steam:1', 2).error === 'no' && !modJob('steam:1', 3), getJobs().map(job => job.state));

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `jobs: ${failed} failed` : 'jobs: all passed');
process.exit(failed ? 1 : 0);
