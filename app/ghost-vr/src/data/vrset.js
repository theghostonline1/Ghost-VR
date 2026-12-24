// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A game's own VR settings: the table of core/vrset.h (tests/app/test_vrset.mjs holds the two together), kept in the
// game's folder as vr.ini, `key = number` a line, only what differs from the defaults:
//   a PS4 game          /data/tgovr/titles/<TITLEID>/vr.ini      read by TGOVR (payload main.c vr_settings)
//   a PC or Quest game  /data/ghostvr/games/<TILE>/vr.ini        read by PS5XR (xr_set.c)
// Both look at it while the game runs, so a change shows at once. vr-trial.txt beside it is their bad-launch guard
// (core/vrset_file.h: settings a game crashed with right away stay off); writing new settings clears it.
import {FileSystem} from '@ps5-react/core';
import {ON_CONSOLE} from './console.js';
import {DATA_DIR, note} from './state.js';

/** Where TGOVR keeps each PS4 game's settings. */
export const TITLES = '/data/tgovr/titles';

const PS4 = 1, PC = 2, BOTH = 3;
const row = (key, sides, lo, hi, def, choices, label) => ({key, sides, lo, hi, def, label, choices: choices.split('|').map(choice => {
  const at = choice.indexOf(':');
  return [Number(choice.slice(0, at)), choice.slice(at + 1)];
})});

/** core/vrset.h VRSET_TABLE, with the app's name for each. */
export const VRSET = [
  row('sharpen', BOTH, 0, 1, 0, '0:off|0.25:25%|0.5:50%|0.75:75%|1:100%', 'Sharpen'),
  row('smooth', BOTH, 0, 2, 0, '0:off|0.5:light|1:full|2:high quality', 'Smooth edges'),
  row('upscale', BOTH, 0, 4, 0, '0:auto|1:bilinear|2:Catmull-Rom|3:Lanczos|4:FSR 1', 'Upscaling'),
  row('area', BOTH, 0, 2, 0, '0:whole picture|1:where you look|2:the middle', 'Sharp area'),
  row('areasize', BOTH, 5, 45, 20, '20:20°|30:30°|10:10°|15:15°', 'Area size'),
  row('brightness', BOTH, -50, 50, 0, '0:normal|10:+10%|20:+20%|30:+30%|-30:-30%|-20:-20%|-10:-10%', 'Brightness'),
  row('contrast', BOTH, -100, 100, 0, '0:normal|20:+20%|40:+40%|60:+60%|-40:-40%|-20:-20%', 'Contrast'),
  row('gamma', BOTH, 0.5, 2, 1, '1:normal|1.1:lighter|1.2:lightest|0.8:darkest|0.9:darker', 'Mid tones'),
  row('saturation', BOTH, -100, 100, 0, '0:normal|15:+15%|30:+30%|-100:grey|-30:-30%|-15:-15%', 'Saturation'),
  row('warmth', BOTH, -100, 100, 0, '0:normal|25:warm|50:warmer|-50:cooler|-25:cool', 'Warmth'),
  row('darklift', BOTH, 0, 100, 0, '0:off|33:light|66:medium|100:strong', 'Lift dark areas'),
  row('black', BOTH, 0, 5, 0, '0:off|1:1%|2:2%|3:3%', 'Black level'),
  row('highlights', PC, 0, 1, 0, '0:as they are|1:soft', 'Highlights'),
  row('dither', PC, 0, 1, 0, '0:off|1:on', 'Dither'),
  row('tenbit', PC, 0, 1, 0, '0:8-bit|1:10-bit', 'Colour depth'),
  row('turn', BOTH, 0, 2, 0, '0:as it is|1:in steps|2:smooth', 'Turning'),
  row('turnstep', BOTH, 5, 180, 30, '30:30°|45:45°|60:60°|90:90°|15:15°', 'Turn step'),
  row('turnspeed', BOTH, 10, 360, 90, '90:90° a second|120:120° a second|180:180° a second|45:45° a second|60:60° a second', 'Turn speed'),
  row('turnback', BOTH, 0, 1, 0, '0:off|1:stick down', 'Turn round'),
  row('blinders', BOTH, 0, 1, 0, '0:off|0.35:light|0.6:medium|1:strong', 'Blinders'),
  row('height', BOTH, -100, 100, 0, '0:your own|10:+10 cm|20:+20 cm|30:+30 cm|50:+50 cm|-30:-30 cm|-20:-20 cm|-10:-10 cm', 'Height'),
  row('seated', PC, 0, 1, 0, '0:as you sit|1:standing height', 'Playing seated'),
  row('neck', BOTH, 1, 3, 1, '1:off|1.25:+25%|1.5:+50%|2:twice', 'Look further'),
  row('wearcentre', BOTH, 0, 1, 1, '1:on|0:off', 'Centre when worn'),
  row('hands', BOTH, 0, 2, 0, '0:off|1:on|2:on, sticks stay', 'Left-handed'),
  row('gripstay', BOTH, 0, 1, 0, '0:hold|1:press on and off', 'Grips'),
  row('aimstay', BOTH, 0, 1, 0, '0:hold|1:press on and off', 'Aim (L2)'),
  row('crouch', BOTH, 0, 2, 0, '0:off|1:left stick click|2:right stick click', 'Crouch'),
  row('gamepad', BOTH, 0, 2, 0, '0:auto|1:on|2:off', 'Sense as gamepad'),
  row('movestick', PS4, 0, 1, 0, '0:its other buttons|1:a stick', 'Stick on a Move'),
  row('deadzone', BOTH, 0, 0.6, 0, '0:as it is|0.08:small|0.15:medium|0.25:large', 'Stick dead zone'),
  row('curve', BOTH, -0.5, 0.9, 0, '0:as it is|0.4:gentle|0.8:very gentle|-0.4:quick', 'Stick response'),
  row('rumble', BOTH, 0, 2, 1, '1:as it is|1.5:150%|0:off|0.25:25%|0.5:50%|0.75:75%', 'Rumble'),
  row('headrumble', BOTH, 0, 1, 0, '0:off|0.4:light|0.7:medium|1:strong', 'Headset rumble'),
  row('triggers', BOTH, 0, 4, 0, '0:off|1:light|2:gun|3:bow|4:rumble only', 'Triggers'),
  row('force', BOTH, 0.1, 1, 0.6, '0.6:medium|1:strong|0.3:light', 'Trigger force'),
  row('rumblestop', BOTH, 0, 60, 0, '0:as it is|3:ends after 3 s|10:ends after 10 s', 'Stuck rumble'),
  row('shadows', BOTH, 0, 5, 0, '0:as they are|1:off|2:low|3:medium|4:high|5:highest', 'Shadows'),
  row('shadowfar', BOTH, 0.25, 4, 1, '1:as it is|1.5:+50%|2:twice|0.5:half|0.75:75%', 'Shadow distance'),
  row('occlusion', BOTH, 0, 3, 0, '0:as they are|1:off|2:light|3:full', 'Ambient shadows'),
  row('reflections', BOTH, 0, 4, 0, '0:as they are|1:off|2:low|3:medium|4:high', 'Reflections'),
  row('lumen', PC, 0, 2, 0, '0:as it is|1:off|2:off, simple shadows', 'Lumen light'),
  row('detail', BOTH, 0.25, 4, 1, '1:as it is|1.5:+50%|2:twice|0.6:60%|0.8:80%', 'Far detail'),
  row('filtering', PS4, 0, 4, 0, '0:as it is|1:4x|2:8x|3:16x|4:16x sharper', 'Texture filter'),
  row('drawn', PS4, 0, 2, 0, '0:as it is|1:100%|1.2:120%|1.4:140%|1.7:170%|0.7:70%|0.85:85%', 'Picture size'),
  row('bloom', BOTH, 0, 3, 0, '0:as it is|1:off|2:light|3:full', 'Glow'),
  row('fog', BOTH, 0, 2, 0, '0:as they are|1:off|2:light', 'Fog, light rays'),
  row('lens', BOTH, 0, 1, 0, '0:as they are|1:off', 'Lens effects'),
  row('cleanup', BOTH, 0, 10, 0, '0:as they are|2:every 2 minutes|5:every 5 minutes|10:every 10 minutes', 'Clean-up pauses'),
  row('rate', PS4, 0, 120, 0, '0:as they are|90:90 a second|120:120 a second', 'Game frames'),
  row('later', PS4, 0, 1, 0, '0:off|1:on', 'Less delay'),
  row('frames', PC, 0, 4, 0, '0:off|1:auto|2:2x|3:3x|4:4x', 'Frame generation'),
  row('double', PS4, 0, 1, 0, '0:off|1:2x', 'Frame generation'),
  row('eyes', PC, 0, 1, 0, '0:both together|1:in turns, filled in', 'Eyes drawn'),
  row('quads', PC, 0, 2, 0, '0:off|1:where you look|2:the middle', 'Quad views'),
  row('quaddetail', PC, 0, 2, 0, '0:balanced|1:faster|2:sharper', 'Quad detail'),
  row('upscaler', PC, 0, 4, 0, '0:best there is|1:FSR 4|2:FSR 3|3:DLSS|4:light, no AI', 'AI upscaler'),
  row('upwhere', PC, 0, 2, 0, '0:where you look|1:the middle|2:whole picture', 'AI area'),
  row('uppart', PC, 0, 2, 0, '0:balanced|1:smaller|2:bigger', 'AI area size'),
  row('madeway', BOTH, 0, 1, 0, '0:between two|1:ahead, no delay', 'Made pictures'),
  row('turbo', PC, 0, 1, 0, '0:off|1:on', 'Turbo'),
  row('perf', BOTH, 0, 3, 0, '0:off|1:frames a second|2:everything|3:controller turned over', 'Performance view'),
  row('compare', BOTH, 0, 1, 0, '0:off|1:right half', 'Compare'),
  row('menu', BOTH, 0, 1, 1, '1:on|0:off', 'Headset menu'),
  row('firstperson', PC, 0, 1, 1, '1:on|0:off, third person', 'First person'),
];
export const vrRow = key => VRSET.find(r => r.key === key);

/** The picture settings' two columns: [heading, its settings]. */
export const VR_GROUPS = [
  [['DETAIL', ['sharpen', 'smooth', 'upscale', 'area', 'areasize']], ['OUTPUT', ['dither', 'tenbit']]],
  [['COLOUR', ['brightness', 'contrast', 'gamma', 'saturation', 'warmth', 'darklift', 'black', 'highlights']]],
];
/** The upscaler a game's own DLSS, FSR or XeSS option runs on (upscaling.js, pc/upscale). */
export const UPSCALE_GROUPS = [
  [['AI', ['upscaler']]],
  [['WHERE', ['upwhere', 'uppart']]],
];
/** What gives more frames: the game's own clock (PS4 games), made pictures (`frames` for PC and Quest games, `double` for
 * PS4 games), one eye at a time (UEVR and REFramework games, data/eyes.js) and quad views. */
export const FRAME_GROUPS = [
  [['FRAMES', ['rate', 'frames', 'double', 'eyes', 'turbo']]],
  [['TIMING', ['madeway', 'later']], ['QUAD VIEWS', ['quads', 'quaddetail']]],
];
/** What the game's own engine draws (Unreal and Unity, data/graphics.js). */
export const GRAPHICS_GROUPS = [
  [['LIGHT', ['shadows', 'shadowfar', 'occlusion', 'reflections', 'lumen']]],
  [['DETAIL', ['detail', 'filtering', 'drawn']], ['EFFECTS', ['bloom', 'fog', 'lens', 'cleanup']]],
];
/** Rumble and triggers, in a panel of their own. */
export const FEEL_GROUPS = [
  [['RUMBLE', ['rumble', 'headrumble', 'rumblestop']]],
  [['ADAPTIVE TRIGGERS', ['triggers', 'force']]],
];
/** Turning, blinders and the height of the view. */
export const COMFORT_GROUPS = [
  [['TURNING', ['turn', 'turnstep', 'turnspeed', 'turnback']]],
  [['VIEW', ['blinders', 'neck', 'height', 'seated', 'wearcentre', 'firstperson']]],
];
/** The hands and the sticks; what each button does is the map beside them (data/buttons.js). */
export const BUTTON_GROUPS = [
  [['HANDS', ['hands', 'gripstay', 'aimstay', 'gamepad']]],
  [['STICKS', ['crouch', 'movestick', 'deadzone', 'curve']]],
];
/** core/vrset.h's presets: several settings at once, a list for Comfort and one for Graphics. The first of each is every one
 * of its settings at its default. */
const presets = (keys, ...list) => list.map(([name, ...values]) => [name, Object.fromEntries(keys.map((key, i) => [key, values[i]]))]);
export const VR_PRESETS = presets(['turn', 'turnstep', 'turnspeed', 'turnback', 'blinders'],
  ['as it is', 0, 30, 90, 0, 0],
  ['gentle', 1, 30, 90, 1, 0.6],
  ['balanced', 1, 45, 90, 1, 0.35],
  ['free', 2, 30, 120, 1, 0]);
export const GRAPHICS_PRESETS = presets(['shadows', 'shadowfar', 'occlusion', 'reflections', 'detail', 'bloom', 'fog', 'lens'],
  ['as it is', 0, 1, 0, 0, 1, 0, 0, 0],
  ['faster', 2, 0.75, 1, 1, 0.8, 2, 2, 1],
  ['fastest', 1, 0.5, 1, 1, 0.6, 1, 1, 1],
  ['nicer', 5, 1.5, 3, 4, 1.5, 0, 0, 0]);
/** Which of them these settings are; -1: the player's own mix. */
export const vrPreset = (values, list = VR_PRESETS) => list.findIndex(([, want]) => Object.keys(want).every(key => values[key] === want[key]));
/** The settings with the preset `by` steps along (a mix of the player's own goes to the first or the last). */
export function vrPresetStep(values, by = 1, list = VR_PRESETS) {
  const at = vrPreset(values, list), n = list.length;
  return {...values, ...list[at < 0 ? (by < 0 ? n - 1 : 0) : (at + by + n) % n][1]};
}

export const vrKeys = groups => groups.flat().flatMap(([, keys]) => keys);

export const ps4Place = (id, root = '') => ({side: PS4, dir: `${root}${TITLES}/${id}`});

/** Where an installed game's settings are: {side, dir}, or null for a game neither TGOVR nor PS5XR shows. */
export function vrPlace(game, info, root = '') {
  if (game?.t === 'psvr') return info?.id ? ps4Place(info.id, root) : null;
  if (!info?.tile || game?.t === 'ps5vr' || game?.t === 'other') return null;
  return {side: PC, dir: `${root}${DATA_DIR}/games/${info.tile}`};
}

export const vrDefaults = () => Object.fromEntries(VRSET.map(r => [r.key, r.def]));
const clamp = (r, v) => Math.min(r.hi, Math.max(r.lo, v));

/** vr.ini's text as values, as core/vrset.h vrset_parse reads it. */
export function parseVr(text, side) {
  const values = vrDefaults();
  for (const line of String(text || '').replace(/^\ufeff/, '').split('\n')) {
    const found = /^[ \t\r]*([^#;=\s][^=]*?)[ \t\r]*=[ \t\r]*([+-]?(?:\d+\.?\d*|\.\d+))[ \t\r]*$/.exec(line);
    const r = found && vrRow(found[1]);
    if (r && r.sides & side && Math.abs(Number(found[2])) <= 1e6) values[r.key] = clamp(r, Number(found[2]));
  }
  return values;
}

/** The lines for what differs from the defaults. */
export const vrText = values => VRSET.filter(r => values[r.key] !== undefined && values[r.key] !== r.def)
  .map(r => `${r.key} = ${clamp(r, values[r.key])}\n`).join('');

// The desktop preview has no console: its games' settings live here.
const preview = new Map();
const read = path => { try { return FileSystem.exists(path) ? String(FileSystem.readFile(path) || '') : null; } catch { return null; } };
const drop = path => { if (FileSystem.exists(path)) FileSystem.remove(path); };

/** A game's values. Until it has a vr.ini, a PS4 game's older sharpen.txt and fxaa.txt count. */
export function vrValues(place, console_ = ON_CONSOLE) {
  if (!place) return vrDefaults();
  if (!console_) return {...vrDefaults(), ...preview.get(place.dir)};
  const text = read(`${place.dir}/vr.ini`);
  if (text !== null || place.side !== PS4) return parseVr(text, place.side);
  const values = vrDefaults();
  for (const [key, file] of [['sharpen', 'sharpen.txt'], ['smooth', 'fxaa.txt']]) {
    const v = parseFloat(read(`${place.dir}/${file}`) || '0');
    values[key] = Number.isFinite(v) ? clamp(vrRow(key), v) : 0;
  }
  return values;
}

/** Writes them (nothing set: no file). Back: the values as read again. */
export function setVrValues(place, values, console_ = ON_CONSOLE) {
  if (!console_) {
    preview.set(place.dir, {...values});
    return vrValues(place, console_);
  }
  const path = `${place.dir}/vr.ini`, text = vrText(values);
  if (text) {
    FileSystem.mkdir(place.dir, {recursive: true});
    FileSystem.writeFile(path, text, {sync: true});
  } else {
    drop(path);
  }
  if (place.side === PS4) for (const old of ['sharpen.txt', 'fxaa.txt']) drop(`${place.dir}/${old}`);
  drop(`${place.dir}/vr-trial.txt`);
  note(`vr settings: ${place.dir} ${text.trim().replace(/\n/g, ', ') || 'defaults'}`);
  return vrValues(place, console_);
}

/** A PC tile whose tool draws one eye at a time (data/eyes.js). */
export const eyesInTurns = title => vrValues({side: PC, dir: `${DATA_DIR}/games/${title}`}).eyes === 1;
/** A PC tile of a REFramework game kept in its own third-person view (data/firstperson.js). */
export const thirdPerson = title => vrValues({side: PC, dir: `${DATA_DIR}/games/${title}`}).firstperson === 0;

/** The choice `by` steps along from a value (1 or -1, round the ends); a value of the player's own goes to the nearest. */
export function vrStep(key, value, by = 1) {
  const {choices} = vrRow(key);
  let at = choices.findIndex(([v]) => v === value);
  if (at < 0) at = choices.reduce((best, [v], i) => (Math.abs(v - value) < Math.abs(choices[best][0] - value) ? i : best), 0) - by;
  return choices[(at + by + choices.length) % choices.length][0];
}

/** A value in words: its choice's, or the number. */
export const vrWords = (key, value) => vrRow(key).choices.find(([v]) => v === value)?.[1] ?? String(value);

/** How many of a panel's settings aren't at their default (the compare view isn't one: it's for looking). */
export const vrCount = (values, groups = VR_GROUPS) => vrKeys(groups).filter(key => values[key] !== vrRow(key).def).length;
/** A panel's settings back at their defaults, the other panel's as they are. */
export const vrReset = (values, groups) => ({...values, ...Object.fromEntries(['compare', ...vrKeys(groups)].map(key => [key, vrRow(key).def]))});
export const vrHas = (key, side) => Boolean(vrRow(key).sides & side);

/** Whether a game's settings were left off after a crash (vr-trial.txt says `b`). */
export function vrLeftOff(place, console_ = ON_CONSOLE) {
  return Boolean(place && console_ && /^[0-9a-f]{8} b/.test(read(`${place.dir}/vr-trial.txt`) || ''));
}
