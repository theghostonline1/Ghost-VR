// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What's known of AI upscaling on a tile (upscaling.js), in a file of the tile's: {on, has: ['DLSS', ...] (what the game has of
// its own, null before anyone looked), left: a crash took it out, trial: the run before it went in}.
import {FileSystem} from '@ps5-react/core';
import {DATA_DIR} from './state.js';

const stateOf = title => `${DATA_DIR}/games/${title}/upscaler.ini`;
export const textOf = path => { try { return FileSystem.exists(path) ? FileSystem.readFile(path) : ''; } catch { return ''; } };
const valueOf = (text, key) => new RegExp(`^${key} = (.*)$`, 'm').exec(text)?.[1]?.trim();

export function upscalingOf(title) {
  const text = title ? textOf(stateOf(title)) : '', has = valueOf(text, 'has');
  return {on: valueOf(text, 'on') === '1', has: has === undefined ? null : has.split(' ').filter(Boolean), left: valueOf(text, 'left') === '1', trial: valueOf(text, 'trial') || ''};
}
export function keepUpscaling(title, now) {
  FileSystem.writeFile(stateOf(title), `${now.has ? `has = ${now.has.join(' ')}\n` : ''}on = ${now.on ? 1 : 0}\nleft = ${now.left ? 1 : 0}\ntrial = ${now.trial || ''}\n`, {sync: true});
}
export const clearUpscaling = title => { if (FileSystem.exists(stateOf(title))) FileSystem.remove(stateOf(title)); };

/** The game page's words. */
export const upscalingWords = now => (now.on ? 'on' : now.left ? 'off after a crash' : 'off');
