// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Picture size per PC game (Imperfect, #suggestions 11-15: heavy games hold 30 fps at the size every game
// gets, 3392x3456 or so). PS5XR picks each game's size by itself (xr_instance.c: the largest it still
// renders, up to 3400x3468); a fixed size is its render_scale, a fraction of that target, which a tile's
// [env] sets as PW_PS5XR_RENDER_SCALE (it wins over the shared ps5xr.ini). Read at every start, like
// streaming (remote.js); a tile made again keeps it (tiles.js).
import {FileSystem} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {envWith} from './remote.js';

const GAMES = `${DATA_DIR}/games`;

const KEY = 'PW_PS5XR_RENDER_SCALE=';
/** null = Ghost VR picks (the size learner); else PS5XR's render_scale. 0.5882 is the panel's 2000x2040. */
export const PICTURE_SIZES = [null, 1, 0.85, 0.72, 0.5882, 0.5];

const entryOf = title => `${GAMES}/${title}/entry.ini`;
const textOf = path => { try { return FileSystem.exists(path) ? FileSystem.readFile(path) : ''; } catch { return ''; } };

/** The size each eye renders at for a scale, as PS5XR works it out (probe_size: 2000x2040 x 1.7 x scale). */
export function pictureSize(scale) {
  return `${Math.round(2000 * 1.7 * scale)}x${Math.round(2040 * 1.7 * scale)}`;
}

/** What a tile's entry.ini says: a scale, or null for Ghost VR's own pick. */
export function pictureScaleIn(text) {
  const line = String(text || '').split('\n').map(l => l.trim()).find(l => l.startsWith(KEY));
  const scale = line ? Number(line.slice(KEY.length)) : NaN;
  return scale > 0 ? scale : null;
}

export const pictureScale = title => (title ? pictureScaleIn(textOf(entryOf(title))) : null);

/** entry.ini text with this scale (null: no line). */
export function withPictureScale(text, scale) {
  const lines = String(text || '').split('\n').filter(l => !l.trim().startsWith(KEY)).join('\n');
  return scale ? envWith(lines, `${KEY}${scale}`, true) : lines;
}

/** The size `by` steps along from the tile's current one (-1: back), written for its next start. Returns the new scale. */
export function nextPictureSize(title, by = 1) {
  const path = entryOf(title);
  const text = textOf(path);
  if (!text) throw new Error('This game’s tile has no start file yet. Press Reinstall VR first.');
  const now = pictureScaleIn(text);
  const at = PICTURE_SIZES.findIndex(s => s === now);
  const next = PICTURE_SIZES[(at + by + PICTURE_SIZES.length) % PICTURE_SIZES.length];
  FileSystem.writeFile(path, withPictureScale(text, next), {sync: true});
  note(`picture size: ${title} ${next ? `${next} (${pictureSize(next)})` : 'Ghost VR picks'}`);
  return next;
}

/** The game page's words for a scale. */
export const pictureWords = scale => (scale ? `${Math.round(scale * 100)}%` : 'auto');
