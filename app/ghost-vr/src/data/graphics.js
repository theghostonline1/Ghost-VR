// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Graphics settings of a game (vr.ini, data/vrset.js GRAPHICS_GROUPS) in its own engine: what each one is, for every
// game made with Unreal or Unity. The table is core/engine_gfx.h's (tests/app/test_graphics.mjs holds the two together).
//   a PS4 game   TGOVR sets them in the engine while the game runs; which engine it has, its payload writes into the
//                game's folder at each start (engine.txt: unreal, unity or other)
//   a UEVR game  UEVR runs them as Unreal's console commands when the game starts (user_script.txt, data/uevr.js)
//   an Unreal game with VR of its own   Unreal reads them at its start, from the player's Engine.ini ([SystemSettings],
//                over the game's scalability settings); what stood there before comes back
// A PC game made with Unity has no way in from outside.
import {FileSystem} from '@ps5-react/core';
import {ON_CONSOLE} from './console.js';
import {DATA_DIR, note} from './state.js';
import {GAMES, windowsDir, writeUevrScripts} from './tiles.js';
import {sameValue} from './uevr.js';
import {ASTRO_ID} from './titlesettings.js';
import {RAN_OUT, lastRunFacts} from './reports.js';
import {GRAPHICS_GROUPS, GRAPHICS_PRESETS, TITLES, vrCount, vrHas, vrKeys, vrLeftOff, vrPreset, vrRow, vrValues} from './vrset.js';

const PC = 2;
const textOf = path => { try { return FileSystem.exists(path) ? FileSystem.readFile(path) : ''; } catch { return ''; } };
const KEEP = null;
/** [setting, how, console variable, a value per choice (1, 2, 3 ...)]: `set` those values, `times` and `over` the game's own
 * times the setting or divided by it, `minutes` in seconds. */
export const UNREAL = [
  ['shadows', 'set', 'r.ShadowQuality', [0, 2, 5, 5, 5]],
  ['shadows', 'set', 'r.Shadow.MaxResolution', [KEEP, 512, 1024, 1024, 2048]],
  ['shadows', 'set', 'r.Shadow.MaxCSMResolution', [KEEP, 512, 1024, 2048, 2048]],
  ['shadows', 'set', 'r.Shadow.CSM.MaxCascades', [KEEP, 1, 2, 3, 10]],
  ['shadows', 'set', 'r.Shadow.RadiusThreshold', [KEEP, 0.06, 0.05, 0.03, 0.01]],
  ['shadows', 'set', 'r.CapsuleShadows', [0]],
  ['shadowfar', 'times', 'r.Shadow.DistanceScale'],
  ['occlusion', 'set', 'r.AmbientOcclusionLevels', [0, 1, 3]],
  ['occlusion', 'set', 'r.AmbientOcclusionMaxQuality', [KEEP, 50, 100]],
  ['occlusion', 'set', 'r.DistanceFieldAO', [0, 0]],
  ['reflections', 'set', 'r.SSR.Quality', [0, 1, 2, 3]],
  ['lumen', 'set', 'r.DynamicGlobalIlluminationMethod', [0, 0]],
  ['lumen', 'set', 'r.ReflectionMethod', [2, 2]],
  ['lumen', 'set', 'r.Shadow.Virtual.Enable', [KEEP, 0]],
  ['detail', 'times', 'r.ViewDistanceScale'],
  ['detail', 'times', 'foliage.LODDistanceScale'],
  ['detail', 'over', 'r.StaticMeshLODDistanceScale'],
  ['filtering', 'set', 'r.MaxAnisotropy', [4, 8, 16, 16]],
  ['filtering', 'set', 'r.MipMapLODBias', [KEEP, KEEP, KEEP, -0.5]],
  ['drawn', 'times', 'vr.PixelDensity'],
  ['drawn', 'times', 'r.ScreenPercentage'],
  ['bloom', 'set', 'r.BloomQuality', [0, 2, 5]],
  ['fog', 'set', 'r.VolumetricFog', [0, KEEP]],
  ['fog', 'set', 'r.VolumetricFog.GridPixelSize', [KEEP, 16]],
  ['fog', 'set', 'r.VolumetricFog.GridSizeZ', [KEEP, 64]],
  ['fog', 'set', 'r.LightShaftQuality', [0, KEEP]],
  ['lens', 'set', 'r.MotionBlurQuality', [0]],
  ['lens', 'set', 'r.DepthOfFieldQuality', [0]],
  ['lens', 'set', 'r.SceneColorFringeQuality', [0]],
  ['lens', 'set', 'r.SceneColorFringe.Max', [0]],
  ['lens', 'set', 'r.LensFlareQuality', [0]],
  ['lens', 'set', 'r.Tonemapper.Quality', [1]],
  ['cleanup', 'minutes', 'gc.TimeBetweenPurgingPendingKillObjects'],
];
/** What Unity has of them; `drawn` is the payload's, as the game starts. */
export const UNITY = ['shadows', 'shadowfar', 'reflections', 'detail', 'filtering', 'drawn'];

const keys = vrKeys(GRAPHICS_GROUPS);
/** The Graphics settings an engine doesn't have ('unreal', 'unity'; null: not known yet, none left out). */
export const graphicsWithout = engine => keys.filter(key => (engine === 'unity' ? !UNITY.includes(key) : engine === 'unreal' && !UNREAL.some(([id]) => id === key)));

/** A PS4 game's engine as TGOVR found it: 'unreal', 'unity', 'other', or null before its first start. */
export function engineOf(id, root = ON_CONSOLE ? '' : null) {
  if (!id || id === ASTRO_ID) return 'other';   // Astro Bot's own extras are its graphics settings (titlesettings.js)
  if (root === null) return 'unreal';
  const path = `${root}${TITLES}/${id}/engine.txt`;
  try {
    const text = FileSystem.exists(path) ? String(FileSystem.readFile(path) || '').trim() : '';
    return ['unreal', 'unity', 'other'].includes(text) ? text : null;
  } catch { return null; }
}

const number = v => String(Math.round(v * 10000) / 10000);
/** The console commands for these settings; with them the engine's highest settings count as the game's own (1). */
export function unrealLines(values) {
  return UNREAL.flatMap(([key, how, name, set]) => {
    const r = vrRow(key), x = values[key];
    if (!(r.sides & PC) || x === undefined || x === r.def) return [];
    const to = how === 'times' ? x : how === 'over' ? 1 / x : how === 'minutes' ? x * 60 : set[Math.round(x) - 1] ?? KEEP;
    return to === KEEP ? [] : [`${name} ${number(to)}`];
  });
}
/** A tile's, and what its memory needs (memoryStep); the player's none while a crash has their settings off (vrLeftOff). */
export function unrealLinesOf(title) {
  const place = {side: PC, dir: `${DATA_DIR}/games/${title}`};
  return [...(vrLeftOff(place) ? [] : unrealLines(vrValues(place))), ...MEMORY_STEPS[memoryOf(title).step]];
}

/** Unreal's own memory for textures, by how often the game used the console's up. Unreal keeps as many textures as its
 * pool holds, and a PC game's pool is made for a card's 8 GB or more: here the game, Wine and the graphics share 12 GB.
 * Into the Radius 2 601 (DirectX 12) had 338 MB left after 24 minutes and stopped making a picture; Kayak 598. */
const MEMORY_STEPS = [[],
  ['r.Streaming.PoolSize 800', 'r.Streaming.LimitPoolSizeToVRAM 1'],
  ['r.Streaming.PoolSize 500', 'r.Streaming.LimitPoolSizeToVRAM 1', 'r.Streaming.MipBias 1', 'r.Shadow.Virtual.MaxPhysicalPages 2048']];
/** A run with less than this free at any time had used it up (the tile's memory line, every 5 s). */
const MEMORY_LOW_K = 512 * 1024;
const memoryFile = title => `${GAMES}/${title}/memory.ini`;
function memoryOf(title) {
  const text = textOf(memoryFile(title)), step = Number(/^step = (\d)$/m.exec(text)?.[1]) || 0;
  return {step: Math.min(step, MEMORY_STEPS.length - 1), run: /^run = (.*)$/m.exec(text)?.[1] || ''};
}
/** Whether a run used the console's memory up, from its log. */
export function ranLow(text) {
  if (/DxvkMemoryAllocator: Memory allocation failed|vkd3d_allocate_device_memory: Failed|direct memory allocate refused/.test(text || '')) return true;
  if (RAN_OUT.test(text || '')) return true;   // between two of the tile's lines
  return [...String(text || '').matchAll(/ dmem_free=(\d+)K of /g)].some(([, free]) => Number(free) < MEMORY_LOW_K);
}
/** A step further when the last run used the memory up; each run counts once. */
function memoryStep(title, facts) {
  const was = memoryOf(title), run = was.step < MEMORY_STEPS.length - 1 ? facts(title) : null;
  if (!run?.mark || run.mark === was.run || !ranLow(run.text)) return;
  FileSystem.writeFile(memoryFile(title), `step = ${was.step + 1}\nrun = ${run.mark}\n`, {sync: true});
  note(`graphics: ${title} used the console's memory up: less of it for Unreal's textures from now on (step ${was.step + 1})`);
}

const jsonOf = path => { try { return JSON.parse(textOf(path)); } catch { return null; } };

/** The project of an Unreal game with VR of its own (its program is <Project>/Binaries/Win64/...), or null: what its
 * folder under AppData/Local is called too. `info`: game.json. */
export function unrealProject(info) {
  if (!info?.exe || !info.dir || ['uevr', 'refw', 'quest'].includes(info.method)) return null;
  const m = /^(.*\/)?([^/]+)\/Binaries\/Win(?:64|32|GDK)\/[^/]+$/.exec(info.exe.replace(/\\/g, '/'));
  return m && m[2] !== 'Engine' && FileSystem.exists(`${info.dir}/${m[1] || ''}${m[2]}/Content/Paks`) ? m[2] : null;
}
/** Which way in a PC game has: 'uevr', 'ini' or null. */
export const graphicsWay = info => (!info?.tile ? null : info.method === 'uevr' ? 'uevr' : unrealProject(info) ? 'ini' : null);

const INI = '[SystemSettings]';
const lineOf = /^[ \t]*([\w.]+)[ \t]*=[ \t]*(.*?)[ \t]*$/;
/** An Engine.ini's lines, and where each of its [SystemSettings] is: {at: first line after the heading, end}. */
function iniParts(text) {
  const lines = text.split(/\r?\n/), parts = [];
  lines.forEach((line, i) => {
    if (/^\s*\[/.test(line) && parts.length && parts.at(-1).end < 0) parts.at(-1).end = i;
    if (line.trim().toLowerCase() === INI.toLowerCase()) parts.push({at: i + 1, end: -1});
  });
  if (parts.length && parts.at(-1).end < 0) parts.at(-1).end = lines.length;
  return {lines, parts, eol: text.includes('\r\n') ? '\r\n' : '\n'};
}
/** [SystemSettings] with these console variables: {name: value, or null to take its line out}. */
export function withSystemSettings(text, set) {
  const {lines, parts, eol} = iniParts(text), left = new Map(Object.entries(set).map(([name, value]) => [name.toLowerCase(), [name, value]]));
  const inside = i => parts.some(({at, end}) => i >= at && i < end);
  const out = lines.flatMap((line, i) => {
    const name = inside(i) ? lineOf.exec(line)?.[1]?.toLowerCase() : null, want = name ? left.get(name) : null;
    if (!want) return [line];
    const last = want.seen;   // Unreal takes the last of two: one line stays
    want.seen = true;
    return want[1] === null || last ? [] : [`${want[0]}=${want[1]}`];
  });
  const add = [...left.values()].filter(want => !want.seen && want[1] !== null).map(([name, value]) => `${name}=${value}`);
  if (!add.length) return out.join(eol);
  const head = out.findIndex(line => line.trim().toLowerCase() === INI.toLowerCase());
  if (head >= 0) return [...out.slice(0, head + 1), ...add, ...out.slice(head + 1)].join(eol);
  const own = out.join(eol).replace(/\s*$/, '');
  return `${own ? `${own}${eol}${eol}` : ''}${[INI, ...add].join(eol)}${eol}`;
}
/** A console variable's value in [SystemSettings], or null. */
export function systemSetting(text, name) {
  const {lines, parts} = iniParts(text);
  const found = parts.flatMap(({at, end}) => lines.slice(at, end)).map(line => lineOf.exec(line)).filter(m => m?.[1].toLowerCase() === name.toLowerCase());
  return found.length ? found.at(-1)[2] : null;
}

const markOf = title => `${GAMES}/${title}/.ghostvr-graphics`;
/** Brings a PC game's engine in line with its Graphics settings, for its next start; true when it wrote something. */
export function syncGraphics(title, facts = lastRunFacts) {
  const info = jsonOf(`${GAMES}/${title}/game.json`), way = graphicsWay(info && {tile: title, ...info});
  if (way) memoryStep(title, facts);
  const before = jsonOf(markOf(title)), lines = way ? unrealLinesOf(title) : [];
  if (!way || (!before && !lines.length)) return false;
  let had;
  if (way === 'uevr') {
    if (JSON.stringify(before?.lines || []) === JSON.stringify(lines)) return false;
    writeUevrScripts(title, info);
    had = {lines};
  } else {
    const local = windowsDir(title, 'local');
    if (!local) return false;   // its first start makes Windows's folders: from the second
    const want = Object.fromEntries(lines.map(line => line.split(' ')));
    const config = `${local}/${unrealProject(info)}/Saved/Config`, named = ['WindowsNoEditor', 'Windows'];   // Unreal 4's, 5's
    const here = named.filter(name => FileSystem.exists(`${config}/${name}`));
    had = {ini: {}};
    let wrote = false;
    for (const name of here.length ? here : named) {
      const path = `${config}/${name}/Engine.ini`, was = textOf(path), mine = before?.ini?.[name] || {}, set = {}, keep = {};
      for (const key of new Set([...Object.keys(mine), ...Object.keys(want)])) {
        const now = systemSetting(was, key), [theirs, ours] = mine[key] || [null, null];
        // the value is ours while it's what was written; another one is the player's or the game's since
        const still = mine[key] && now !== null && sameValue(now, ours), own = still ? theirs : now;
        if (key in want) {
          keep[key] = [own, want[key]];
          if (now === null || !sameValue(now, want[key])) set[key] = want[key];
        } else if (still) {
          set[key] = theirs;
        }
      }
      had.ini[name] = keep;
      if (!Object.keys(set).length) continue;
      FileSystem.mkdir(`${config}/${name}`, {recursive: true});
      FileSystem.writeFile(path, withSystemSettings(was, set), {sync: true});
      wrote = true;
    }
    if (!wrote && JSON.stringify(had) === JSON.stringify(before)) return false;
  }
  if (lines.length) FileSystem.writeFile(markOf(title), `${JSON.stringify(had)}\n`, {sync: true}); else if (before) FileSystem.remove(markOf(title));
  note(`graphics: ${title} ${way === 'uevr' ? 'UEVR' : 'Engine.ini'}: ${lines.length ? lines.join(', ') : 'as it was'}`);
  return true;
}

/** A game's graphics settings in a few words for its page: the preset, or how many are set; '' with none. */
export function graphicsWords(values, side, without = []) {
  const at = vrPreset(values, GRAPHICS_PRESETS), here = keys.filter(key => vrHas(key, side) && !without.includes(key));
  const set = vrCount(values, [[['', here]]]), inPreset = Object.keys(GRAPHICS_PRESETS[0][1]);
  return !set ? '' : at > 0 && here.every(key => inPreset.includes(key) || values[key] === vrRow(key).def) ? GRAPHICS_PRESETS[at][0] : `${set} set`;
}
