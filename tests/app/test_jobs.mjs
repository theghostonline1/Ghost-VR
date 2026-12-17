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
  'console.mjs': 'export const ON_CONSOLE = false, addPreviewInstall = () => {}, refreshInstalled = () => {};',
  'install.mjs': 'export const folderFor = () => "game", runRemove = async () => {}, runInstall = (job, game, report) => globalThis.__gvRun(report);',
  'payloadmods.mjs': `export const installPayloadMod = async (job, game, report) => { globalThis.__gvPayload.push(['install', job.detail.id, job.steps.join(' ')]); report('start', 1); return {tag: 'v1'}; },
    removePayloadMod = async (job, game, report) => { globalThis.__gvPayload.push(['remove', job.detail.id, job.steps.join(' ')]); report('remove', 1); return {}; };`,
  'ps5files.mjs': `export const installFileMod = async (job, game, report) => { globalThis.__gvPayload.push(['install files', job.detail.id, job.steps.join(' ')]); report('start', 1); return {tag: 'v1'}; },
    removeFileMod = async (job, game, report) => { globalThis.__gvPayload.push(['remove files', job.detail.id, job.steps.join(' ')]); report('remove', 1); return {}; };`,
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
  .replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./steam.js'", `'${url('steam.mjs')}'`)
  .replace("'./drives.js'", `'${url('drives.mjs')}'`);
writeFileSync(join(stubs, 'jobs.mjs'), code);
const {STEP_LABEL, clearFinished, enqueue, getJobs, subscribeJobs} = await import(url('jobs.mjs'));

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
expect('both end done, the install on its last step (Start)', getJobs().every(job => job.state === 'done') && getJobs()[0].step === 3
  && STEP_LABEL.start === 'Start');

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `jobs: ${failed} failed` : 'jobs: all passed');
process.exit(failed ? 1 : 0);
