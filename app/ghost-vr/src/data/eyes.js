// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// "Eyes drawn: in turns, filled in" (vr.ini `eyes`, PS5XR's core/eye_turns.h): UEVR and REFramework draw one eye a tick of
// the game, half the work, and PS5XR makes the other eye's picture for the same moment. The runtime only sees the frames, so
// the tool's own switch for it is set here, with what it said before kept in the tile's folder:
//   UEVR         VR_RenderingMethod = 2 (Alternating) in config.txt, beside the game (`laid`) and where UEVR keeps it (`used`).
//                Not 1: Synchronized Sequential draws both eyes at one moment already, filling in would part them.
//   REFramework  VR_AlternateFrameRendering = true in the tile's [settings], which its shell writes at each start (`ini`)
// Both tools write their options again as the game ends, and a reinstall writes them anew: looked at again at each start.
import {FileSystem} from '@ps5-react/core';
import {note} from './state.js';
import {GAMES, uevrHomes, uevrPersistentDir, writeUevrScripts} from './tiles.js';
import {UEVR_PROFILE, sameValue, uevrOptions, withUevrOptions} from './uevr.js';
import {eyesInTurns} from './vrset.js';

const UEVR_KEY = 'VR_RenderingMethod', ALTERNATING = '2';
const REFW_LINE = 're2_fw_config.txt VR_AlternateFrameRendering=';
/** The ways a game gets its VR that can draw one eye at a time; `mod`: some do it by themselves. */
export const EYE_METHODS = ['uevr', 'refw', 'mod'];

const textOf = path => { try { return FileSystem.exists(path) ? FileSystem.readFile(path) : ''; } catch { return ''; } };
const markOf = title => `${GAMES}/${title}/.ghostvr-eyes`;
/** What the tool said before ours went in: {laid, used} or {ini}, or null when nothing of ours is in. */
export function eyesBefore(title) { try { return JSON.parse(textOf(markOf(title))); } catch { return null; } }

/** The [settings] with REFramework's line at this value. */
function withRefwLine(text, value) {
  const lines = text.split('\n'), at = lines.findIndex(line => line.trim() === '[settings]'), line = `${REFW_LINE}${value}`;
  const is = lines.findIndex((l, i) => i > at && l.trim().startsWith(REFW_LINE));
  if (at >= 0 && is > at) return lines.map((l, i) => (i === is ? line : l)).join('\n');
  return at >= 0 ? [...lines.slice(0, at + 1), line, ...lines.slice(at + 1)].join('\n') : `${text.replace(/\n*$/, '\n\n')}[settings]\n${line}\n`;
}

/** Each place the tool's switch is in: [name, the value there or null, what writes another]. */
function places(title, method) {
  const ini = `${GAMES}/${title}/entry.ini`;
  if (method === 'refw') {
    const now = textOf(ini).split('\n').map(line => line.trim()).find(line => line.startsWith(REFW_LINE));
    return [['ini', now ? now.slice(REFW_LINE.length).trim() : null, value => FileSystem.writeFile(ini, withRefwLine(textOf(ini), value ?? 'false'), {sync: true})]];
  }
  let record = null;
  try { record = JSON.parse(textOf(`${GAMES}/${title}/game.json`)); } catch { /* not finished yet */ }
  const home = record ? uevrHomes(record)[0] : null, used = home == null ? null : uevrPersistentDir(title);
  return home == null ? [] : [['laid', `${record.dir}/${home ? `${home}/` : ''}${UEVR_PROFILE}`], ...(used && FileSystem.exists(used) ? [['used', used]] : [])]
    .map(([name, folder]) => [name, uevrOptions(textOf(`${folder}/config.txt`))[UEVR_KEY] ?? null, value => {
      FileSystem.mkdir(folder, {recursive: true});
      FileSystem.writeFile(`${folder}/config.txt`, withUevrOptions(textOf(`${folder}/config.txt`), {[UEVR_KEY]: value}), {sync: true});
    }]);
}

/** Brings a tile's tool in line with its setting; true when it wrote something. */
export function syncEyes(title) {
  const method = /^method[ \t]*=[ \t]*(\S+)/m.exec(textOf(`${GAMES}/${title}/entry.ini`))?.[1];
  const before = eyesBefore(title), on = eyesInTurns(title);
  if ((method !== 'uevr' && method !== 'refw') || (!on && !before)) return false;
  const at = places(title, method);
  if (!at.length) return false;   // not finished yet: install.js looks again
  const want = method === 'uevr' ? ALTERNATING : 'true', had = {...before};
  let wrote = !before !== !on;
  for (const [name, now, write] of at) {
    const ours = now !== null && sameValue(now, want);
    if (on && !ours) {
      had[name] = now;
      write(want);
      wrote = true;
    } else if (on && !(name in had)) {
      had[name] = name === 'used' && 'laid' in had ? had.laid : now;   // the shell filled it from the one beside the game
    } else if (!on && ours) {
      write(had[name] === undefined ? had.laid ?? null : had[name]);
    }
  }
  if (on) { if (JSON.stringify(had) !== JSON.stringify(before)) FileSystem.writeFile(markOf(title), `${JSON.stringify(had)}\n`, {sync: true}); } else FileSystem.remove(markOf(title));
  if (wrote) {
    if (method === 'uevr') writeUevrScripts(title);   // its anti-aliasing too (uevr.js)
    note(`eyes: ${title} draws ${on ? 'one at a time, filled in' : 'as its tool did before'}`);
  }
  return wrote;
}

/** UEVR's options without ours: what the player or the profile chose. `name`: 'laid' or 'used'. */
export function withoutEyes(title, name, options) {
  const before = eyesBefore(title);
  if (!before || !sameValue(options[UEVR_KEY], ALTERNATING)) return options;
  const {[UEVR_KEY]: _, ...rest} = options, value = before[name] === undefined ? before.laid : before[name];
  return value === null || value === undefined ? rest : {...rest, [UEVR_KEY]: value};
}
