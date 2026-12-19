// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What each button does in one game: buttons.txt beside its vr.ini, read by PS5XR and TGOVR while the game runs.
// core/buttons.h has the rule and the same names (tests/app/test_buttons.mjs compares the two on real files).
import {FileSystem} from '@ps5-react/core';
import {ON_CONSOLE} from './console.js';
import {note} from './state.js';

export const OFF = 'off';
/** Every button: its name in the file, on the page, and which group of the page it's in. */
export const BUTTONS = [
  ['cross', 'Cross', 'right'], ['circle', 'Circle', 'right'], ['square', 'Square', 'left'], ['triangle', 'Triangle', 'left'],
  ['l1', 'L1', 'left'], ['r1', 'R1', 'right'], ['l2', 'L2', 'left'], ['r2', 'R2', 'right'], ['l3', 'L3', 'left'], ['r3', 'R3', 'right'],
  ['up', 'Up', 'pad'], ['down', 'Down', 'pad'], ['left', 'Left', 'pad'], ['right', 'Right', 'pad'],
  ['options', 'Options', 'right'], ['create', 'Create', 'left'], ['touchpad', 'Touchpad', 'pad'],
].map(([key, label, group]) => ({key, label, group}));
/** Whether a game takes the DualSense, with the buttons a Sense pair hasn't (catalog `c`). */
export const takesPad = game => (game?.c?.length ? game.c.some(c => ['ds4', 'pad', 'aim'].includes(c)) : !['openvr', 'openxr', 'quest'].includes(game?.t));

const KEYS = BUTTONS.map(b => b.key);
export const buttonLabel = key => (key === OFF ? 'nothing' : BUTTONS.find(b => b.key === key).label);

/** {to: {button: target}, second: {button: target where it differs}, stays: [buttons], shift, dpad}, as they come. */
export const plainMap = () => ({to: Object.fromEntries(KEYS.map(k => [k, k])), second: {}, stays: [], shift: OFF, dpad: false});

/** buttons.txt as core/buttons.h btn_parse reads it: the last line about a button counts, what it doesn't know is left out. */
export function parseButtons(text) {
  const map = plainMap();
  const word = '([a-z0-9]+)', line = new RegExp(`^[ \\t\\r]*(?:(shift)[ \\t\\r]*\\+[ \\t\\r]*)?${word}[ \\t\\r]*=[ \\t\\r]*${word}(?:[ \\t\\r]+(stays))?[ \\t\\r]*(?:[#;].*)?$`, 'i');
  for (const raw of String(text || '').split('\n')) {
    const found = line.exec(raw)?.map(w => w?.toLowerCase());
    if (!found) continue;
    const [, second, from, to, stays] = found;
    if (second && from === 'stick') map.dpad = to === 'dpad';
    else if (to !== OFF && !KEYS.includes(to)) continue;
    else if (!second && from === 'shift') map.shift = to;
    else if (!KEYS.includes(from)) continue;
    else if (second) map.second[from] = to;
    else {
      map.to[from] = to;
      if (stays && !map.stays.includes(from)) map.stays.push(from);
    }
  }
  return tidy(map);
}

/** Without what says nothing: a second set nothing switches to, one that's the plain one's, a switch that stays on. */
function tidy(map) {
  const second = map.shift === OFF ? {} : Object.fromEntries(KEYS.filter(k => k !== map.shift && map.second[k] !== undefined && map.second[k] !== map.to[k]).map(k => [k, map.second[k]]));
  return {...map, second, dpad: map.shift !== OFF && map.dpad, stays: KEYS.filter(k => map.stays.includes(k) && k !== map.shift)};
}

export function buttonsText(map) {
  const {to, second, stays, shift, dpad} = tidy(map);
  return [
    ...KEYS.filter(k => to[k] !== k || stays.includes(k)).map(k => `${k} = ${to[k]}${stays.includes(k) ? ' stays' : ''}`),
    ...(shift === OFF ? [] : [`shift = ${shift}`, ...Object.entries(second).map(([k, t]) => `shift+${k} = ${t}`), ...(dpad ? ['shift+stick = dpad'] : [])]),
  ].map(l => `${l}\n`).join('');
}

/** How many buttons aren't as they come. */
export function buttonsChanged(map) {
  const {to, second, stays, shift} = tidy(map);
  return KEYS.filter(k => k === shift || to[k] !== k || second[k] !== undefined || stays.includes(k)).length;
}

/** What a press of a button does on a set of buttons (0 plain, 1 second). */
export const doesOn = (map, key, set = 0) => (set && map.second[key] !== undefined ? map.second[key] : map.to[key]);

/** The targets in the order the page steps through them: itself, nothing, then the rest. */
const order = key => [key, OFF, ...KEYS.filter(k => k !== key)];
export function stepButton(map, key, set = 0, by = 1) {
  const all = order(key), next = all[(all.indexOf(doesOn(map, key, set)) + by + all.length) % all.length];
  return tidy(set ? {...map, second: {...map.second, [key]: next}} : {...map, to: {...map.to, [key]: next}});
}
export const toggleStays = (map, key) => tidy({...map, stays: map.stays.includes(key) ? map.stays.filter(k => k !== key) : [...map.stays, key]});
/** The button that switches to the second set while it's held; again: none. */
export const toggleShift = (map, key) => tidy({...map, shift: map.shift === key ? OFF : key});
export const toggleDpad = map => tidy({...map, dpad: !map.dpad});

/**
 * What the player may not want, in words, the worst first. `values` are the game's settings (data/vrset.js), `pad`
 * whether the game takes a controller with a D-pad and a touchpad (a Sense pair has none to lose).
 */
export function buttonConflicts(map, values = {}, pad = true) {
  const crouch = values.crouch === 2 ? 'r3' : values.crouch ? 'l3' : OFF;
  const out = [], own = KEYS.filter(k => pad || BUTTONS.find(b => b.key === k).group !== 'pad');
  const live = own.filter(k => k !== map.shift && k !== crouch);
  if (crouch !== OFF && crouch === map.shift) out.push(`${buttonLabel(crouch)} crouches and switches`);
  const pressed = new Set();
  for (const set of map.shift === OFF ? [0] : [0, 1]) for (const k of live) pressed.add(doesOn(map, k, set));
  if (map.dpad) for (const k of ['up', 'down', 'left', 'right']) pressed.add(k);
  const lost = own.filter(k => !pressed.has(k));
  if (lost.length) out.push(`Nothing presses ${words(lost.map(buttonLabel), 'or')}`);
  for (const target of KEYS) {
    const from = live.filter(k => map.to[k] === target);
    if (from.length > 1) out.push(`${words(from.map(buttonLabel))} both press ${buttonLabel(target)}`.replace('both', from.length > 2 ? 'all' : 'both'));
  }
  if ((values.turn || values.turnback) && map.dpad && values.hands) out.push('The D-pad and turning share a stick');
  return out;
}
const words = (list, last = 'and') => (list.length < 2 ? list.join('') : `${list.slice(0, -1).join(', ')} ${last} ${list.at(-1)}`);

const preview = new Map();   // the desktop preview has no console
const FILE = 'buttons.txt';
export function gameButtons(place, console_ = ON_CONSOLE) {
  if (!place) return plainMap();
  if (!console_) return preview.get(place.dir) || plainMap();
  const path = `${place.dir}/${FILE}`;
  try { return FileSystem.exists(path) ? parseButtons(FileSystem.readFile(path)) : plainMap(); } catch { return plainMap(); }
}
/** Writes them (all as they come: no file). Back: the map as read again. */
export function setGameButtons(place, map, console_ = ON_CONSOLE) {
  if (!console_) {
    preview.set(place.dir, tidy(map));
    return gameButtons(place, console_);
  }
  const path = `${place.dir}/${FILE}`, text = buttonsText(map);
  if (text) {
    FileSystem.mkdir(place.dir, {recursive: true});
    FileSystem.writeFile(path, text, {sync: true});
  } else if (FileSystem.exists(path)) {
    FileSystem.remove(path);
  }
  note(`buttons: ${place.dir} ${text.trim().replace(/\n/g, ', ') || 'as they come'}`);
  return gameButtons(place, console_);
}
