// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A PS4 game's own settings for TGOVR, from its page: /data/tgovr/titles/<TITLEID>/<name>, read by TGOVR each
// time it gets into the game (payload main.c filter_settings, astrobot.c).
//  - Every PS VR game: Sharpen (CAS 0-1) and Smooth edges (FXAA 0-1, 2 its high-quality form), the eye pictures'
//    filter from AstroBotVR2 (pull request 19, mtp). Off unless set. They're two of the game's picture settings
//    (vrset.js, vr.ini) and go by their old files' names here, which is how shared fixes name them (sharefix.js).
//  - ASTRO BOT Rescue Mission 1.00 (CUSA12392): AstroBotVR2's extras (pull requests 19 and 24), extras.txt the
//    switch (off unless set) and its options under AstroBotVR2's own file names and defaults. A file that isn't
//    there is the default, so going back to the default removes it.
import {FileSystem} from '@ps5-react/core';
import {ON_CONSOLE} from './console.js';
import {note} from './state.js';
import {TITLES, ps4Place, setVrValues, vrValues} from './vrset.js';

export const ASTRO_ID = 'CUSA12392';

/** Each setting: its file, the words on its button, and its values (null: the default, no file). */
export const SHARPEN = {file: 'sharpen.txt', vr: 'sharpen', label: 'Sharpen', values: [null, '0.25', '0.5', '0.75', '1'],
  words: {null: 'off', '0.25': '25%', '0.5': '50%', '0.75': '75%', '1': '100%'}};
export const SMOOTH = {file: 'fxaa.txt', vr: 'smooth', label: 'Smooth edges', values: [null, '0.5', '1', '2'],
  words: {null: 'off', '0.5': 'light', '1': 'full', '2': 'high quality'}};
// The Move controllers' angle in the hand, which the player sets for a game whose hands look tilted in the headset
// (Creed: Rise to Glory 477: "while holding vertically it tilts down slightly, 5-8 degrees"). Degrees about the
// controller's own side axis, up positive; TGOVR turns the Move poses by it (vr.c g_move_tilt). Off unless set.
export const HAND_ANGLE = {file: 'handangle.txt', label: 'Move hand angle',
  values: [null, '4', '8', '12', '16', '20', '-4', '-8', '-12'],
  words: {null: 'as the game has it', '4': '4° up', '8': '8° up', '12': '12° up', '16': '16° up', '20': '20° up',
    '-4': '4° down', '-8': '8° down', '-12': '12° down'}};
export const ASTRO_EXTRAS = {file: 'extras.txt', label: 'Astro Bot extras', values: [null, 'on'], words: {null: 'off', on: 'on'}};
export const ASTRO_OPTIONS = [
  {file: 'resolution.txt', label: 'Eyes', values: [null, '2000', '1728', 'off'],
    words: {null: '2400x2560', '2000': '2000x2136', '1728': '1728x1840', off: 'the game\'s 1440x1536'}},
  {file: 'triggerpad.txt', label: 'Triggers on the touchpad', values: [null, '0'], words: {null: 'on', '0': 'off'}},
  {file: 'triggers.txt', label: 'Adaptive triggers', values: [null, '0'], words: {null: 'on', '0': 'off'}},
  {file: 'headbuzz.txt', label: 'Headset vibration', values: [null, 'off'], words: {null: 'on', off: 'off'}},
  {file: 'aniso.txt', label: 'Texture filtering', values: [null, '4', '8', '16'],
    words: {null: 'the game\'s', '4': '4x anisotropic', '8': '8x anisotropic', '16': '16x anisotropic'}},
  {file: 'lod.txt', label: 'Detail distance', values: [null, '1.5', '2'], words: {null: 'the game\'s', '1.5': '1.5x', '2': '2x'}},
  {file: 'shadows.txt', label: 'Shadows', values: [null, '3072', '4096'], words: {null: 'the game\'s', '3072': 'sharper', '4096': 'sharpest'}},
];

const pathOf = (id, file, root) => `${root}${TITLES}/${id}/${file}`;
// The desktop preview has no console: its settings live here, so the page's buttons can be checked there.
const preview = new Map();

/** The value a setting has for a game (null: the default), as its file says. */
export function titleSetting(id, setting, root = ON_CONSOLE ? '' : null) {
  if (!id) return null;
  if (setting.vr) {
    const value = vrValues(ps4Place(id, root || ''), root !== null)[setting.vr];
    return setting.values.find(v => v !== null && Number(v) === value) ?? null;
  }
  if (root === null) return preview.get(`${id}/${setting.file}`) ?? null;
  const path = pathOf(id, setting.file, root);
  try {
    if (!FileSystem.exists(path)) return null;
    const text = String(FileSystem.readFile(path) || '').trim().toLowerCase();
    return setting.values.find(v => v !== null && v.toLowerCase() === text) ?? null;
  } catch { return null; }
}

/** Sets a value (null: the default, the file removed). Back: the value it now has. */
export function setTitleSetting(id, setting, value, root = ON_CONSOLE ? '' : null) {
  if (!id) return null;
  if (setting.vr) {
    const place = ps4Place(id, root || '');
    setVrValues(place, {...vrValues(place, root !== null), [setting.vr]: Number(value ?? 0)}, root !== null);
    return titleSetting(id, setting, root);
  }
  if (root === null) {
    if (value === null) preview.delete(`${id}/${setting.file}`);
    else preview.set(`${id}/${setting.file}`, value);
    return titleSetting(id, setting, root);
  }
  const dir = `${root}${TITLES}/${id}`;
  const path = `${dir}/${setting.file}`;
  if (value === null) {
    if (FileSystem.exists(path)) FileSystem.remove(path);
  } else {
    FileSystem.mkdir(dir, {recursive: true});
    FileSystem.writeFile(path, `${value}\n`, {sync: true});
  }
  note(`title setting: ${id} ${setting.file} ${value ?? 'default'}`);
  return titleSetting(id, setting, root);
}

/** The value `by` along (-1: back; past the ends it comes round). Back: the value it now has. */
export function nextTitleSetting(id, setting, by = 1, root = ON_CONSOLE ? '' : null) {
  const now = titleSetting(id, setting, root);
  const at = setting.values.indexOf(now);
  return setTitleSetting(id, setting, setting.values[(at + by + setting.values.length) % setting.values.length], root);
}

/** A value in words: "50%". */
export const settingWords = (setting, value) => setting.words[value === null ? 'null' : value];
/** With the setting's name: "Sharpen: 50%". */
export const settingLabel = (setting, value) => `${setting.label}: ${settingWords(setting, value)}`;
