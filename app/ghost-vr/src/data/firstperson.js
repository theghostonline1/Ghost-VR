// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// "First person" (vr.ini `firstperson`, on by default): a REFramework game with its first-person mode (Resident Evil 2 and 3,
// the only games REFramework adds its FirstPerson mod for: src/Mods.cpp, "gi.is_re2() || gi.is_re3()") starts in that mode, as
// every one has since 11-08 (entry.js REFW_SETTINGS). Off, the game
// keeps its own third-person camera. The switch is the tile's [settings] line FirstPerson_Enabled, which its shell writes into
// re2_fw_config.txt at each start, so REFramework's own copy of the option, written again as the game ends, doesn't win.
// RE7 and RE8 are first person already: they don't have the mode, and the game page doesn't show the setting for them.
import {FileSystem} from '@ps5-react/core';
import {note} from './state.js';
import {GAMES} from './tiles.js';
import {thirdPerson} from './vrset.js';

const LINE = 're2_fw_config.txt FirstPerson_Enabled=';

const textOf = path => { try { return FileSystem.exists(path) ? FileSystem.readFile(path) : ''; } catch { return ''; } };

/** The games REFramework has the mode for: Resident Evil 2 and 3. Not in gamedata.json: its live copy replaces an entry
 * whole, and an app before this one refuses an entry with a field it doesn't know. */
const MODE = ['steam:883710', 'steam:952060'];
/** Whether a game's REFramework has the first-person mode the setting switches. */
export const hasFirstPerson = (key, method) => method === 'refw' && MODE.includes(key);

/** The tile's [settings] with the line at this value (a tile without the line gets it, after [settings]). */
export function withFirstPerson(text, on) {
  const lines = text.split('\n'), at = lines.findIndex(line => line.trim() === '[settings]'), line = `${LINE}${on ? 'true' : 'false'}`;
  const is = lines.findIndex((l, i) => at >= 0 && i > at && l.trim().startsWith(LINE));
  if (is > at && at >= 0) return lines.map((l, i) => (i === is ? line : l)).join('\n');
  return at >= 0 ? [...lines.slice(0, at + 1), line, ...lines.slice(at + 1)].join('\n') : `${text.replace(/\n*$/, '\n\n')}[settings]\n${line}\n`;
}

/** Brings a REFramework tile's line in line with its setting; true when it wrote something. A tile without the line and
 * the setting on is left to refreshSettings, which puts the class's line in. */
export function syncFirstPerson(title) {
  const ini = `${GAMES}/${title}/entry.ini`, text = textOf(ini);
  if (/^method[ \t]*=[ \t]*(\S+)/m.exec(text)?.[1] !== 'refw') return false;
  const on = !thirdPerson(title);
  const now = text.split('\n').map(line => line.trim()).find(line => line.startsWith(LINE));
  const value = now ? now.slice(LINE.length).trim().toLowerCase() : null;
  if (value === null ? on : (value === 'true') === on) return false;
  FileSystem.writeFile(ini, withFirstPerson(text, on), {sync: true});
  note(`first person: ${title} ${on ? 'on' : 'off, the game\u2019s own third-person view'}`);
  return true;
}
