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
import {getState, isSwapped, note, prefs, setPref, toggleSwapped} from './state.js';
import TGOVR_BUILD from './tgovr_build.json';

export const PROFILES = '/data/tgovr/profiles';
const FLAGS = /^[0-9a-f]{1,8}$/i;
const MOVE_SWAP = 0x8;   // agent.h PROFILE_MOVE_SWAP
// Flags TGOVR's payload learns from a game's own runs and writes into its file: 0x8000 the game's own render size
// (core/unity_learn.h), 0x400000 its memory blocks in the extra segment first (core/dmem_learn.h, RE7 524/526). The
// app's flags come from the catalog and Swap hands; writing the file from those alone threw the learned ones away
// at the next app start or Swap hands, and the game failed the same way again.
const LEARNED = 0x8000 | 0x400000;
const learnedIn = path => {
  try {
    const value = parseInt(FileSystem.readFile(path).trim(), 16);
    return Number.isFinite(value) ? value & LEARNED : 0;
  } catch {
    return 0;
  }
};
const withLearned = (flags, path) => {
  const value = (flags ? parseInt(flags, 16) : 0) | learnedIn(path);
  return value ? (value >>> 0).toString(16) : '';
};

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
      const next = withLearned(flags, path);
      if (next) {
        FileSystem.mkdir(`${root}${PROFILES}`, {recursive: true});
        FileSystem.writeFile(path, `${next}\n`);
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
  for (const {id, flags: own} of tgovrProfiles()) {
    const path = `${root}${PROFILES}/${id}`;
    const flags = withLearned(own, path);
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
// 0.6 puts uploads under local/, older versions in their own folder.
export const TGOVR_PAYLOADS = [TGOVR_PAYLOAD, '/data/pldmgr/payloads/tgovr/tgovr.elf'];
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


// Which TGOVR is running, against the one this app came with (tools/tgovr_build.py; the payload logs
// "resident, agent N bytes, build xxxxxxxx"). Players on app 1.0.9 ran TGOVRs from before 0.9.19 and hit crashes
// that release had fixed (L.A. Noire 391, RE7 375, Blood & Truth 407): the updater puts the new tgovr.elf where
// Payload Manager keeps it, which loads at the next console start, and a TGOVR kept anywhere else never changes.
export const AGENT_LOG = '/data/tgovr/agent.log';

/** The end of TGOVR's log. FileSystem.readFile refuses a file over 8 MiB (ps5-react's kMaxReadBytes) and TGOVR's log is
 * never cut short, so the app's eboot's tail reads it (engine/gv_bridge.cpp, at most 4 MiB), as reports.js does; the
 * desktop preview has no such file. Before this, 8 of 12 PS4 reports said "no run logged" with a run in their own log,
 * and ASTRO BOT 724 ran 1.0.21's TGOVR, which has no performance view, on app 1.4.10 with no word of it. */
export function agentTail(bytes, path = AGENT_LOG) {
  const bridge = globalThis.__ghostvr;
  if (bridge?.tail) return bridge.tail(path, bytes) || '';
  try {
    const all = FileSystem.readFile(path);
    return all.length > bytes ? all.slice(-bytes) : all;
  } catch { return ''; }
}
const TAILS = [1024 * 1024, 4 * 1024 * 1024];

/** The TGOVR that ran last: the build its newest line names, '' for one whose lines name none, or null without one.
 * TGOVR names it where it starts ("tgovr: resident, agent N bytes, build xxxxxxxx", none before 1.0.10) and, since
 * this check, at each game's start ("tgovr: game pid N (CUSA...), agent N bytes, build xxxxxxxx"). A game's start
 * without one comes from a TGOVR older than that: its own start line further back says which build, else ''. */
export function runningBuild(text) {
  const lines = String(text || '').split('\n');
  let bare = false;
  for (let i = lines.length - 1; i >= 0; i--) {
    const line = lines[i];
    const game = line.includes('tgovr: game pid ');
    if (!game && !line.includes('tgovr: resident, agent')) continue;
    const build = /, build ([0-9a-f]{8})/.exec(line)?.[1];
    if (build) return build;
    if (!game) return '';
    bare = true;
  }
  return bare ? '' : null;
}

/** {running, wanted, stale}: stale when a TGOVR ran that isn't this app's (one that names no build is older). Without a
 * text, the log's last MiB, and its last 4 when that one doesn't say which build ran. */
export function tgovrStale(text = null, wanted = TGOVR_BUILD.agent) {
  let running = null;
  if (text === null) {
    for (const bytes of TAILS) { // (the text's length isn't the file's: the tail comes back as UTF-8 characters)
      running = runningBuild(agentTail(bytes));
      if (running) break;
    }
  } else running = runningBuild(text);
  return {running, wanted, stale: running !== null && running !== wanted};
}

/** The line reports carry (context.txt): which TGOVR ran, and the app's. */
export function tgovrLine(text = null) {
  const {running, wanted, stale} = tgovrStale(text);
  if (running === null) return 'tgovr: no run logged';
  return `tgovr: build ${running || 'not logged (older than this app\'s)'}, this app's ${wanted}${stale ? ' (another TGOVR: restart the console)' : ''}`;
}

export const TGOVR_STALE = 'The TGOVR that\'s running isn\'t the one that came with this Ghost VR, so PS4 games miss its fixes. '
  + 'Restart the console to load it.';

/** A PS4 game's page says it for as long as it's so; the toast above comes once and is easily missed. Five of 34 reports
 * of PS VR games came from a TGOVR older than the app, and the last (Everybody's Golf VR 675) crashed exactly as the
 * version before 1.4.2 did (604). `payloads`: where Payload Manager keeps it, or the player loads it another way. */
export function staleLine(text = null, root = ON_CONSOLE ? '' : null) {
  if (text === null && root === null) return null;
  if (!tgovrStale(text).stale) return null;
  return TGOVR_PAYLOADS.some(path => FileSystem.exists(`${root || ''}${path}`))
    ? 'Restart the console first: an older TGOVR is running.'
    : 'An older TGOVR is running: load this version’s tgovr.elf.';
}

// Games whose data now takes Move 0 as the left hand (DEEMO -Reborn- 398 "swap hands", Arashi 167 "hands are
// swapped": both read Move 0 as the left, TGOVR gave it the right). Swap hands turns the data's choice round, so a
// player who had already pressed it for one of them would get the hands crossed again: that press goes, once.
export const SWAP_NOW_DEFAULT = ['ps4:CUSA13242', 'ps4:CUSA28024'];
export function settleSwapDefaults(swapped = isSwapped, toggle = toggleSwapped, state = getState, set = setPref) {
  const done = state().prefs.swapDefaultsSettled || [];
  const now = SWAP_NOW_DEFAULT.filter(key => !done.includes(key));
  if (!now.length) return [];
  const undone = now.filter(key => swapped(key));
  for (const key of undone) toggle(key);
  set('swapDefaultsSettled', [...done, ...now]);
  if (undone.length) note(`tgovr: Swap hands undone for ${undone.join(', ')}: their default is swapped now`);
  return undone;
}
