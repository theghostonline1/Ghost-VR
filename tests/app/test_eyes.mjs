// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// "Eyes drawn: in turns" (app/ghost-vr/src/data/eyes.js) on node's file system: UEVR's and REFramework's own switch goes
// on with it, what they said before comes back, and neither the tools' own writing nor a reinstall undoes it.
import {existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, unlinkSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';

const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-eyes-')), games = `${temp}/data/games`;
let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
const text = path => readFileSync(path, 'utf8');
const put = (path, body) => { mkdirSync(dirname(path), {recursive: true}); writeFileSync(path, body); };
const scripts = [];
globalThis.__gv = {
  FileSystem: {exists: existsSync, readFile: text, writeFile: (p, t) => writeFileSync(p, t), remove: p => unlinkSync(p), mkdir: p => mkdirSync(p, {recursive: true})},
  DATA_DIR: `${temp}/data`, GAMES: games, note() {}, uevrHomes: record => record.uevr ? [record.uevr.home] : [],
  uevrPersistentDir: title => `${temp}/prefix/${title}`, writeUevrScripts: title => scripts.push(title),
};
const module = (name, swap) => writeFileSync(join(temp, `${name}.mjs`), swap.reduce((body, [from, to]) => body.replace(from, to), text(join(source, `${name}.js`))));
const fs = [/import \{FileSystem\} from '@ps5-react\/core';/, 'const {FileSystem} = globalThis.__gv;'];
const state = [/import \{(.*?)\} from '\.\/state\.js';/, 'const {$1} = globalThis.__gv;'];
module('vrset', [fs, state, ["import {ON_CONSOLE} from './console.js';", 'const ON_CONSOLE = true;']]);
const uevr = text(join(source, 'uevr.js'));
writeFileSync(join(temp, 'uevr.mjs'), uevr.replace(/^import .*$/gm, '').replace(/export function uevrPack[\s\S]*?\n}\n/, '').replace(/^export const uevrPicked.*$/m, ''));
module('eyes', [fs, state, [/import \{(.*?)\} from '\.\/tiles\.js';/, 'const {$1} = globalThis.__gv;'], ["'./uevr.js'", "'./uevr.mjs'"], ["'./vrset.js'", "'./vrset.mjs'"]]);
const {syncEyes, eyesBefore, withoutEyes} = await import(join(temp, 'eyes.mjs'));
const {withTopSettings, UEVR_IN_TURNS, UEVR_TOP_SETTINGS} = await import(join(temp, 'uevr.mjs'));

const eyes = (title, on) => { const p = `${games}/${title}/vr.ini`; if (on) put(p, 'sharpen = 0.5\neyes = 1\n'); else put(p, 'sharpen = 0.5\n'); };
const value = (path, key) => new RegExp(`^${key}=(.*)$`, 'm').exec(text(path))?.[1];

// UEVR, a game that hasn't run yet: only the profile beside it, whose maker picked Synchronized Sequential
{
  const t = 'FAKE79001', laid = `${temp}/game1/Win64/uevr-profile/config.txt`, used = `${temp}/prefix/${t}/config.txt`;
  put(`${games}/${t}/entry.ini`, 'exe = a.exe\nmethod = uevr\n');
  put(`${games}/${t}/game.json`, JSON.stringify({dir: `${temp}/game1`, uevr: {home: 'Win64'}}));
  put(laid, 'VR_AimMethod=2\nVR_RenderingMethod=1\n');
  eyes(t, false);
  expect('off and never on: nothing is written', syncEyes(t) === false && value(laid, 'VR_RenderingMethod') === '1' && !eyesBefore(t));
  eyes(t, true);
  expect('on: Alternating, the rest as it was', syncEyes(t) && value(laid, 'VR_RenderingMethod') === '2' && value(laid, 'VR_AimMethod') === '2' && scripts.length === 1);
  expect('again: nothing more to do', syncEyes(t) === false && scripts.length === 1);
  put(used, 'VR_AimMethod=2\nVR_RenderingMethod=2.000000\n');   // the shell copied it, UEVR wrote it its own way
  expect('after its first run', syncEyes(t) === false && eyesBefore(t).used === '1');
  expect('a shared fix has the profile’s value, not ours', withoutEyes(t, 'used', {VR_RenderingMethod: '2.000000', VR_A: '1'}).VR_RenderingMethod === '1');
  put(used, 'VR_AimMethod=3\nVR_RenderingMethod=0\n');   // the game was running as it went on: UEVR wrote what it had
  expect('UEVR wrote its old one at the end: put right at the next start', syncEyes(t) && value(used, 'VR_RenderingMethod') === '2' && eyesBefore(t).used === '0' && eyesBefore(t).laid === '1');
  eyes(t, false);
  expect('off: each as it was before, the player’s other change stays', syncEyes(t) && value(laid, 'VR_RenderingMethod') === '1' && value(used, 'VR_RenderingMethod') === '0' && value(used, 'VR_AimMethod') === '3' && !eyesBefore(t));
  expect('and it stays off', syncEyes(t) === false);
}
// UEVR without a profile of its own: the line goes out again
{
  const t = 'FAKE79002', laid = `${temp}/game2/uevr-profile/config.txt`;
  put(`${games}/${t}/entry.ini`, 'method = uevr\n');
  put(`${games}/${t}/game.json`, JSON.stringify({dir: `${temp}/game2`, uevr: {home: ''}}));
  eyes(t, true);
  expect('no profile: one is made', syncEyes(t) && text(laid) === 'VR_RenderingMethod=2\n');
  eyes(t, false);
  expect('and is empty again', syncEyes(t) && text(laid) === '');
}
// REFramework: a line of the tile's [settings]
{
  const t = 'FAKE79003', ini = `${games}/${t}/entry.ini`, plain = 'exe = re8.exe\nmethod = refw\n\n[settings]\nre2_fw_config.txt FirstPerson_Enabled=true\n\n[addon]\ndir = x\n';
  put(ini, plain);
  eyes(t, true);
  const lines = () => text(ini).split('\n[')[1].split('\n');
  expect('REFramework: AFR in [settings], the others stay', syncEyes(t) && lines().includes('re2_fw_config.txt VR_AlternateFrameRendering=true') && lines().includes('re2_fw_config.txt FirstPerson_Enabled=true') && text(ini).endsWith('[addon]\ndir = x\n'));
  put(ini, plain);
  expect('after a reinstall', syncEyes(t) && text(ini).includes('AlternateFrameRendering=true'));
  eyes(t, false);
  expect('off: said so, for the shell to write over its last start', syncEyes(t) && text(ini).includes('VR_AlternateFrameRendering=false') && text(ini).match(/AlternateFrameRendering/g).length === 1);
  // RE2 is set to it by its own data (gamedata.json): that stays
  const two = 'FAKE79004', own = 'method = refw\n\n[settings]\nre2_fw_config.txt VR_AlternateFrameRendering=true\n';
  put(`${games}/${two}/entry.ini`, own);
  eyes(two, true);
  syncEyes(two);
  eyes(two, false);
  syncEyes(two);
  expect('RE2 keeps its own', text(`${games}/${two}/entry.ini`) === own);
}
// a native VR game: the runtime sees for itself, no file is touched
{
  const t = 'FAKE79005';
  put(`${games}/${t}/entry.ini`, 'method = openxr\n');
  eyes(t, true);
  expect('another method', syncEyes(t) === false && text(`${games}/${t}/entry.ini`) === 'method = openxr\n');
}
// Unreal's temporal anti-aliasing would mix the two eyes
const top = withTopSettings('r.Mine 1\n', '', true);
expect('FXAA after the highest settings, before the profile’s own lines', UEVR_IN_TURNS.every(line => top.indexOf(line) > top.indexOf('sg.AntiAliasingQuality 3')) && top.indexOf(UEVR_IN_TURNS[0]) < top.indexOf(UEVR_TOP_SETTINGS.at(-1)) && top.endsWith('r.Mine 1\n'));
expect('gone again without it', !withTopSettings(top).includes(UEVR_IN_TURNS[0]) && withTopSettings(top) === withTopSettings('r.Mine 1\n'));
expect('an AI upscaler keeps its history', !withTopSettings('', 'DLSS', true).includes(UEVR_IN_TURNS[0]));

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `eyes: ${failed} FAILED` : 'eyes: all passed');
process.exit(failed ? 1 : 0);
