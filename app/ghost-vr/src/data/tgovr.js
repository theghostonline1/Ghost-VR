// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// TGOVR's per-title flags for PS4 games (agent.h PROFILE_*, COMPAT.md "Per-title data profiles"), from
// gamedata.json's `tgovr` (hex), written for every region's title ID. TGOVR reads
// /data/tgovr/profiles/<title> at each launch before its own table, which only knows the copy each game
// was tuned on: Squadrons' memory flag was EU-only, so the US copy said it had no room for PS VR2.
// The player's Swap hands adds the Move swap: PS VR games take Move 0 as either hand (GORN and SUPERHOT
// the left, Beat Saber the right), which a PS4 player fixed by holding the wands the other way round.
import {FileSystem} from '@ps5-react/core';
import {VERSIONS, isPs4} from '../catalog/index.js';
import {ON_CONSOLE} from './console.js';
import {gameData} from './entry.js';
import {isSwapped, note, prefs, setPref} from './state.js';

export const PROFILES = '/data/tgovr/profiles';
const FLAGS = /^[0-9a-f]{1,8}$/i;
const MOVE_SWAP = 0x8;   // agent.h PROFILE_MOVE_SWAP

/** A PS4 game's flags as hex, '' for none. */
export function flagsOf(game, dataOf = gameData, swapped = isSwapped) {
  if (!isPs4(game)) return '';
  const data = dataOf(game.k).tgovr;
  const flags = (data && FLAGS.test(data) ? parseInt(data, 16) : 0) ^ (swapped(game.k) ? MOVE_SWAP : 0);
  return flags ? flags.toString(16) : '';
}

/** [{id, flags}] for every region of every PS4 game that has flags. */
export function tgovrProfiles(games = VERSIONS, dataOf = gameData, swapped = isSwapped) {
  const out = [];
  for (const game of games) {
    const flags = flagsOf(game, dataOf, swapped);
    if (flags) for (const id of game.i?.ps4 || []) out.push({id, flags});
  }
  return out;
}

/** After Swap hands: the game's files say its flags now, or go when it has none. */
export function writeGameProfiles(game, root = ON_CONSOLE ? '' : null) {
  if (root === null) return;
  const flags = flagsOf(game);
  for (const id of game.i?.ps4 || []) {
    const path = `${root}${PROFILES}/${id}`;
    try {
      if (flags) {
        FileSystem.mkdir(`${root}${PROFILES}`, {recursive: true});
        FileSystem.writeFile(path, `${flags}\n`);
      } else if (FileSystem.exists(path)) {
        FileSystem.remove(path);
      }
    } catch (error) {
      note(`tgovr profile ${id}: ${error.message}`);
    }
  }
  note(`tgovr profile ${game.k} ${flags || 'none'}`);
}

/** Writes the files that differ; run at start and after the live fixes arrive. */
export function writeTgovrProfiles(root = ON_CONSOLE ? '' : null) {
  if (root === null) return;
  for (const {id, flags} of tgovrProfiles()) {
    const path = `${root}${PROFILES}/${id}`;
    try {
      if (FileSystem.readFile(path).trim().toLowerCase() === flags) continue;
    } catch {
      // not written yet
    }
    try {
      FileSystem.mkdir(`${root}${PROFILES}`, {recursive: true});
      FileSystem.writeFile(path, `${flags}\n`);
      note(`tgovr profile ${id} ${flags}`);
    } catch (error) {
      note(`tgovr profile ${id}: ${error.message}`);
    }
  }
}

// TGOVR loaded by hand after every console start (seamlessness list, 11-07): Payload Manager loads what
// /data/pldmgr/autoload.txt lists at boot, once, before anything runs, which is the way TGOVR is safe to
// load (LESSONS: one load per boot, never over a running one). Settings > Start TGOVR with the console
// puts it last there, after a short wait, or takes it out; off by default.
export const PLDMGR_AUTOLOAD = '/data/pldmgr/autoload.txt';
export const TGOVR_PAYLOAD = '/data/pldmgr/payloads/local/tgovr/tgovr.elf';
const ENTRY = 'local/tgovr';

const lines = text => (text || '').split('\n').map(line => line.trim()).filter(Boolean);

/** Whether this console can start TGOVR at boot (Payload Manager with TGOVR in it), and whether it does. */
export function tgovrAutoload(root = ON_CONSOLE ? '' : null) {
  if (root === null) return {possible: false, on: false};
  const possible = FileSystem.exists(`${root}${PLDMGR_AUTOLOAD}`) && FileSystem.exists(`${root}${TGOVR_PAYLOAD}`);
  let on = false;
  try { on = possible && lines(FileSystem.readFile(`${root}${PLDMGR_AUTOLOAD}`)).includes(ENTRY); } catch { on = false; }
  return {possible, on};
}

export function setTgovrAutoload(on, root = ON_CONSOLE ? '' : null) {
  if (root === null || !tgovrAutoload(root).possible) return false;
  const path = `${root}${PLDMGR_AUTOLOAD}`;
  const all = lines(FileSystem.readFile(path));
  // ours, and the wait line just before it that ours added
  const kept = all.filter((line, i) => line !== ENTRY && !(line === '!3000' && all[i + 1] === ENTRY));
  const next = on ? [...kept, '!3000', ENTRY] : kept;
  FileSystem.writeFile(path, `${next.join('\n')}\n`);
  note(`tgovr: ${on ? 'starts with the console (Payload Manager autoload)' : 'loaded by hand again'}`);
  return true;
}

/** Start TGOVR with the console is on by default (user 11-08): once, on a console where it can be,
 * unless the player chose in Settings (prefs.tgovrAutoload). */
export function applyAutoloadDefault(root = ON_CONSOLE ? '' : null, chosen = prefs.tgovrAutoload) {
  if (chosen !== undefined || root === null) return false;
  const {possible, on} = tgovrAutoload(root);
  if (!possible) return false;
  if (!on) setTgovrAutoload(true, root);
  setPref('tgovrAutoload', true);
  return true;
}

// Hand tracking for games that followed the DualShock 4's light bar: off by default since 0.9.10 (four
// games took the console down inside sceVrHandInitialize). TGOVR reads the file when it gets into a game.
export const TGOVR_HANDS = '/data/tgovr/hands';
export const handsOn = (root = ON_CONSOLE ? '' : null) => root !== null && FileSystem.exists(`${root}${TGOVR_HANDS}`);
export function setHands(on, root = ON_CONSOLE ? '' : null) {
  if (root === null) return false;
  if (on) FileSystem.writeFile(`${root}${TGOVR_HANDS}`, 'on\n');
  else if (FileSystem.exists(`${root}${TGOVR_HANDS}`)) FileSystem.remove(`${root}${TGOVR_HANDS}`);
  note(`tgovr: hand tracking ${on ? 'on' : 'off'}`);
  return handsOn(root);
}

