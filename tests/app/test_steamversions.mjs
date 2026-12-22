// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Another Steam version of a game Ghost VR downloaded (data/jobs.js runSteamDownload, screens/game.jsx "Steam
// version"): the job downloads into the game's own folder with the branch the player picked, so the engine moves
// the finished install there as an update. HL:A's public build stayed on its loading screen (reports 496 525 534
// 538), its previous_release runs. A first download keeps going to the drive's pc folder on the public branch.
import {mkdirSync, mkdtempSync, readFileSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data');
const stubs = mkdtempSync(join(tmpdir(), 'gv-steamversions-'));
globalThis.__calls = [];
const files = {
  'core.mjs': 'export const FileSystem = {mkdir() {}}, Power = {keepAwake() {}};',
  'catalog.mjs': "export const gameByKey = key => ({k: key, n: 'Half-Life: Alyx', t: 'openvr', i: {steam: 546560}});",
  'console.mjs': 'export const ON_CONSOLE = true, addPreviewInstall = () => {}, refreshInstalled = () => {}, installInfo = () => null;',
  'install.mjs': 'export const folderFor = () => "steam-546560", runRemove = async () => {}, runInstall = async () => ({method: "openvr"});',
  'state.mjs': "export const DATA_DIR = '/data/ghostvr', note = () => {}, setCustomType = () => {};",
  'steam.mjs': 'export const downloadApp = async (job, appid, path, report, options) => { globalThis.__calls.push({appid, path, options}); }, steamState = () => ({signedIn: true}), ownsApp = () => true, verifiedOwned = async () => null;',
  'drives.mjs': "export const drives = () => [], preferredDrive = () => ({base: '/mnt/ext1/ghostvr'});",
  'payloadmods.mjs': 'export const installPayloadMod = async () => ({}), removePayloadMod = async () => {};',
  'ps5files.mjs': 'export const installFileMod = async () => ({}), removeFileMod = async () => {};',
};
for (const [name, text] of Object.entries(files)) writeFileSync(join(stubs, name), text);
const url = name => pathToFileURL(join(stubs, name)).href;
const code = readFileSync(join(source, 'jobs.js'), 'utf8')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`).replace("'../catalog/index.js'", `'${url('catalog.mjs')}'`)
  .replace("'./console.js'", `'${url('console.mjs')}'`).replace("'./install.js'", `'${url('install.mjs')}'`)
  .replace("'./state.js'", `'${url('state.mjs')}'`).replace("'./steam.js'", `'${url('steam.mjs')}'`)
  .replace("'./drives.js'", `'${url('drives.mjs')}'`)
  .replace("'./apps.js'", `'data:text/javascript,export const installApp = async () => {}; export const removeApp = async () => {}'`)
  .replace("'./modfeed.js'", `'data:text/javascript,export const gameWantsNexus = game => Boolean(game.nexus)'`).replace("'./nexus.js'", `'data:text/javascript,export const nexusState = () => null'`).replace("'./upscaling.js'", `'data:text/javascript,export const forgetUpscalers = tile => { (globalThis.__forgot ||= []).push(tile); }, removeUpscaler = async () => {}, installUpscaler = async (job, game) => globalThis.__upscaler?.(job, game)'`).replace("'./nexusmods.js'", `'data:text/javascript,export const holdMods = () => {}, releaseMods = () => {}, removeNexusMods = () => {}, removeNexusMod = async () => {}, installNexusMod = (job, game) => globalThis.__nexusmod?.(job, game)'`).replace("'./payloadmods.js'", `'${url('payloadmods.mjs')}'`).replace("'./ps5files.js'", `'${url('ps5files.mjs')}'`);
writeFileSync(join(stubs, 'jobs.mjs'), code);
const {enqueue, getJobs} = await import(url('jobs.mjs'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const settle = async () => { for (let i = 0; i < 50 && getJobs().some(j => j.state === 'running' || j.state === 'queued'); i++) await new Promise(r => setTimeout(r, 5)); };
const hla = {k: 'steam:546560', n: 'Half-Life: Alyx', t: 'openvr', i: {steam: 546560}};

enqueue(hla, 'steam', {appid: 546560});
await settle();
let call = globalThis.__calls.at(-1);
expect('a first download: the drive\'s pc folder, the public branch', call?.path === '/mnt/ext1/ghostvr/pc/steam-546560' && call?.options?.branch === '');

enqueue(hla, 'steam', {appid: 546560, path: '/data/ghostvr/pc/steam-546560', branch: 'previous_release'});
await settle();
call = globalThis.__calls.at(-1);
expect('another version: the game\'s own folder, the branch picked', call?.path === '/data/ghostvr/pc/steam-546560' && call?.options?.branch === 'previous_release');
expect('both jobs finished', getJobs().every(job => job.state === 'done'));
console.log(`${failed ? 'FAIL' : 'PASS'}: steam versions ${failed} failures`);
process.exit(failed ? 1 : 0);
