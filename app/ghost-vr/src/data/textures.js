// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Texture filtering per PC or Quest game, set on its page and read at its next start: anisotropic filtering keeps a
// floor or wall seen at a slant sharp, which flat games skimp on and a headset shows at arm's length. Two ways in:
//  - DirectX 9 and 11 go through DXVK, whose option touches only samplers that filter (d3d11/d3d9.samplerAnisotropy).
//    The options are in a file, so the game gets a dxvk.conf of its own, the shared one's lines and these. A sharper
//    pick (samplerLodBias -0.5: half a step finer mip levels) is there too.
//  - DirectX 12, Vulkan and Quest games have no such option; the console's graphics driver (RADV) takes it for every
//    sampler (RADV_TEX_ANISO in the tile's [env]), point ones too, so it's only for games that need that way.
// Which way comes from the game's own runs (graphicsOf) and is kept, as the session logs come and go. Any game can take
// it badly, so a first run that ends in a crash takes it out again (`left`, shown on the page).
import {FileSystem} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {envWith} from './remote.js';
import {DXVK_CONF, DXVK_ENV} from './entry.js';
import {lastRunFacts} from './reports.js';

const GAMES = `${DATA_DIR}/games`;
const DRIVER = 'RADV_TEX_ANISO=';
/** The shell takes this many [env] lines (pc/vrtitle PW_GAME_DEBUG_ENV_MAX). */
const ENV_ROOM = 12;

/** As it is, then the choices. `sharper` needs DXVK. */
export const TEXTURES = [{aniso: 0}, {aniso: 16}, {aniso: 16, sharper: true}, {aniso: 8}, {aniso: 4}];

const entryOf = title => `${GAMES}/${title}/entry.ini`;
const confOf = title => `${GAMES}/${title}/dxvk.conf`;
const stateOf = title => `${GAMES}/${title}/textures.ini`;
const confEnv = title => `DXVK_CONFIG_FILE=Z:${confOf(title)}`;
const textOf = path => { try { return FileSystem.exists(path) ? FileSystem.readFile(path) : ''; } catch { return ''; } };
const write = (path, text) => { FileSystem.writeFile(path, text, {sync: true}); };
const valueOf = (text, key) => new RegExp(`^${key} = (.*)$`, 'm').exec(text)?.[1]?.trim() || '';

/** What the player set on a tile: {aniso, sharper, way: 'dxvk' | 'driver' | '', left: what a crash took out, trial: the
 * run before it was set}. */
export function texturesOf(title) {
  const text = title ? textOf(stateOf(title)) : '';
  const aniso = [4, 8, 16].includes(Number(valueOf(text, 'aniso'))) ? Number(valueOf(text, 'aniso')) : 0;
  return {aniso, sharper: aniso > 0 && valueOf(text, 'sharper') === '1', way: valueOf(text, 'way'), left: Number(valueOf(text, 'left')) || 0,
    trial: valueOf(text, 'trial')};
}

function keep(title, now) {
  write(stateOf(title), `aniso = ${now.aniso}\nsharper = ${now.sharper ? 1 : 0}\nway = ${now.way || ''}\nleft = ${now.left || 0}\ntrial = ${now.trial || ''}\n`);
}

/** How a run drew, from its log: 'dxvk' for a game that showed its pictures through DXVK (UEVR starts DirectX 12 once in
 * a DirectX 11 game too: Bloodstained 455, Ghostrunner 461), 'driver' for one that only started DirectX 12 (RE2 446,
 * Assetto Corsa Rally 439) or Vulkan by itself, '' when the run doesn't say. */
export function graphicsOf(run) {
  if (!run) return '';
  if (/Presenter: Actual swap/.test(run)) return 'dxvk';
  if (/vkd3d_instance_init: vkd3d-proton - build/.test(run)) return 'driver';
  if (/D3D11InternalCreateDevice: Using|D3D9DeviceEx/.test(run)) return 'dxvk';
  // Vulkan loads for DXVK too: Borderlands 2 VR 443 had DXVK's files in and stopped before it drew, which says nothing
  return /Loaded L"[^"]*\\(?:vulkan-1|winevulkan)\.dll"/.test(run) && !/Loaded L"[^"]*\\d3d(?:9|11|12core)\.dll" at \w+: native/.test(run) ? 'driver' : '';
}

/** Before a run has said: RE Engine's current games draw with DirectX 12, Quest games with Vulkan, the rest mostly
 * with DirectX 11. */
const guess = method => (method === 'quest' || method === 'refw' ? 'driver' : 'dxvk');
const wayFor = (title, now, text) => now.way || guess(/^method[ \t]*=[ \t]*(\S+)/m.exec(text)?.[1]);

/** The [env] lines for a pick, in an entry.ini: DXVK's file is the game's own one or the shared one, and a line
 * someone put there by hand stays (the driver does it then). */
export function withTextures(text, title, now, way) {
  const lines = String(text || '').split('\n').filter(l => !l.trim().startsWith(DRIVER));
  const at = lines.findIndex(l => l.trim() === DXVK_ENV || l.trim() === confEnv(title));
  const dxvk = now.aniso > 0 && way === 'dxvk' && at >= 0;
  if (at >= 0) lines[at] = dxvk ? confEnv(title) : DXVK_ENV;
  const rest = lines.join('\n');
  return now.aniso > 0 && !dxvk ? envWith(rest, `${DRIVER}${now.aniso}`, true) : rest;
}

const confText = now => `${DXVK_CONF}d3d9.samplerAnisotropy = ${now.aniso}\nd3d11.samplerAnisotropy = ${now.aniso}\n${now.sharper
  ? 'd3d9.samplerLodBias = -0.5\nd3d11.samplerLodBias = -0.5\n' : ''}`;

const envLines = text => { const at = text.split('\n').findIndex(l => l.trim() === '[env]');
  if (at < 0) return 0;
  const rest = text.split('\n').slice(at + 1), end = rest.findIndex(l => l.trim().startsWith('['));
  return (end < 0 ? rest : rest.slice(0, end)).filter(l => l.trim()).length; };

/** The tile's start file and its dxvk.conf as its pick wants them. Returns the way taken. */
function put(title, now) {
  const text = textOf(entryOf(title));
  const way = wayFor(title, now, text);
  const next = withTextures(text, title, now, way);
  if (now.aniso && envLines(next) > ENV_ROOM) throw new Error('This game’s start file is full.');
  if (now.aniso && next.includes(confEnv(title)) && textOf(confOf(title)) !== confText(now)) {
    write(confOf(title), confText(now));
    FileSystem.chmod(confOf(title), 0o644);
  }
  if (next !== text) write(entryOf(title), next);
  return next.includes(confEnv(title)) ? 'dxvk' : way === 'dxvk' && now.aniso ? 'driver' : way;
}

/** A new entry.ini (a tile made again) with the player's pick. */
export function withPlayersTextures(text, title) {
  const now = texturesOf(title);
  return now.aniso ? withTextures(text, title, now, wayFor(title, now, text)) : text;
}

/** The way a game's textures are filtered, as its last run or its kind says. */
export const texturesWay = title => wayFor(title, texturesOf(title), textOf(entryOf(title)));

/** The pick `by` steps along, for the tile's next start. Returns what's set now. */
export function nextTextures(title, by = 1, facts = lastRunFacts) {
  const text = textOf(entryOf(title));
  if (!text) throw new Error('This game’s tile has no start file yet. Press Reinstall VR first.');
  const was = texturesOf(title);
  const run = facts(title);
  const way = graphicsOf(run?.text) || was.way;
  const list = TEXTURES.filter(t => !t.sharper || wayFor(title, {way}, text) === 'dxvk');
  const at = Math.max(0, list.findIndex(t => t.aniso === was.aniso && Boolean(t.sharper) === was.sharper));
  const pick = list[(at + by + list.length) % list.length];
  const now = {aniso: pick.aniso, sharper: Boolean(pick.sharper), way, left: 0, trial: pick.aniso ? run?.mark || 'first' : ''};
  const taken = put(title, now);
  keep(title, now);
  note(`textures: ${title} ${textureWords(now)}${now.aniso ? ` through ${taken === 'dxvk' ? 'DXVK' : 'the driver'}` : ''}`);
  return now;
}

/** At the app's start, for the tiles with a pick: a first run that crashed takes it out, a run that went well settles it,
 * and the way follows what the game really drew with. */
export function refreshTextures(titles, facts = lastRunFacts) {
  const done = [];
  for (const title of titles) {
    const was = texturesOf(title);
    if (!was.aniso) continue;
    let run;
    try { run = facts(title); } catch { run = null; }
    const now = {...was, way: graphicsOf(run?.text) || was.way};
    // 'none': a pick from before 1.5.6, when no run had a mark (reports.js markOf): whether it was played since isn't known, so it stays
    if (was.trial === 'none') now.trial = '';
    else if (was.trial && run?.mark && run.mark !== was.trial && run.end) {
      now.trial = '';
      if (run.end === 'unhandled' || run.end === 'early') Object.assign(now, {aniso: 0, sharper: false, left: was.aniso});
    }
    if (now.way === 'driver') now.sharper = false;
    if (JSON.stringify(now) !== JSON.stringify(was)) {
      keep(title, now);
      done.push(`${title} ${now.left ? `off after a crash (was ${was.aniso}x)` : textureWords(now)}`);
    }
    if (textOf(entryOf(title))) put(title, now);
  }
  if (done.length) note(`textures: ${done.join(', ')}`);
  return done;
}

/** The game page's words. */
export const textureWords = now => (now.aniso ? `${now.aniso}x${now.sharper ? ', sharper' : ''}` : now.left ? 'off after a crash' : 'as it is');
