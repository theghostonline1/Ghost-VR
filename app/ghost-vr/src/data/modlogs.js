// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What a game's community mods add to a report of it (reports.js), and to a Works. A mod's own log goes with every report
// of its game, so a problem in the mod shows. Its maker gets that log, the player's words, the firmware and the versions
// when the player says yes, asked every time and only for a mod whose maker can be reached (`logs` in the feed). The
// other logs, the app's and the game's, go to theghostonline alone: the site sends on mod*.log and nothing else.
import {FileSystem} from '@ps5-react/core';
import {installInfo} from './console.js';
import {inPlay, titleOf} from './community.js';
import {modStatus, readOwn, tailOwn} from './payloadmods.js';
import {uevrPersistentDir} from './tiles.js';

const KEPT = 64 * 1024;   // the end of a log: what happened last
const textOf = path => { try { return path && FileSystem.exists(path) ? FileSystem.readFile(path).slice(-KEPT) : ''; } catch { return ''; } };

/** The logs a mod wrote here itself: {'mod.log', 'mod-setup.log'}. UEVR's log is its profile's: the scripts print there.
 * A payload mod's recipe can name more of its own files (`report`: {log, as}), such as VIVR's loader report, which says
 * whether a start went into VR and why not ("launch: flat - the game is not marked as a PS VR2 app"), and its VR log
 * (report 726: "no VR this time" with only the launcher's log, which never says). */
export function ownLogs(mod, info) {
  const {kind, install} = mod;
  const from = kind === 'payload' ? {'mod.log': readOwn(install.resident.log || ''), 'mod-setup.log': install.once && readOwn(install.once.log),
    ...Object.fromEntries((install.report || []).map(({log, as}) => [as, tailOwn(log, KEPT)]))}
    : kind === 'pcfiles' ? {'mod.log': textOf(install.log && `${info.path}/${install.log}`)}
    : kind === 'uevr' && mod.logs ? {'mod.log': textOf(`${uevrPersistentDir(info.tile)}/log.txt`)} : {};
  return Object.fromEntries(Object.entries(from).filter(([, text]) => text?.includes('\n')).map(([name, text]) => [name, text.slice(-KEPT)]));
}

/** The lines of a payload mod's own logs its recipe puts in context.txt (`context`: how they start), the last few of
 * each, named by the log: "mod-loader-prev.log: VR: the game is NOT a PS VR2 app (attribute3 0xa400050)". */
export function modSays(mod, logs) {
  const starts = mod?.kind === 'payload' ? mod.install.context || [] : [];
  if (!starts.length) return [];
  return Object.entries(logs).flatMap(([name, text]) => text.split('\n').map(line => line.trim())
    .filter(line => starts.some(start => line.startsWith(start))).slice(-SAYS).map(line => `${name}: ${line}`.slice(0, 300)));
}
const SAYS = 6;

/** What a game is played with here: {mods, ids, logs, lines}: its mod, a shared fix on top, what the mod wrote, and a
 * line for each in the report's context.txt. `tried`: a mod whose install just failed, so it isn't in place. */
export function playedWith(game, tried = null) {
  const mods = tried ? [tried] : inPlay(game), info = installInfo(game);
  const main = mods.find(mod => mod.kind !== 'settings');
  let logs = {};
  try { logs = main && info ? ownLogs(main, info) : {}; } catch { /* the report goes without it */ }
  const tagOf = mod => (mod.kind === 'payload' && modStatus(mod.install).tag) || mod.tag || '';
  return {mods, ids: mods.map(mod => mod.id), logs,
    lines: [...mods.map(mod => `mod ${mod.id} ${tagOf(mod)} (${mod.kind}, ${mod.by})`.replace(/ {2,}/g, ' ')), ...modSays(main, logs)]};
}

/** Who a report's mod log could go to: {mod, name, by}, or null when there's no log or no one to reach. */
export function logReader(mods, logs) {
  const mod = mods.find(one => one.kind !== 'settings' && one.logs);
  return mod && logs['mod.log'] ? {id: mod.id, name: titleOf(mod), by: mod.by} : null;
}
