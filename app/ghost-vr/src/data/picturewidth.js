// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Picture width per PC game: how much of the headset's width the game draws, set by the player on the game's page. Some
// games put their crosshair and HUD by the size of the picture and not by the view, and are right only at the shape they
// were made for: Borderlands 2 VR's crosshair sits right of where the gun shoots (/gvr 690, 699). On a Quest its players
// line it up with Virtual Desktop's Horizontal FOV Tangent (88%, another number at another picture size); this is that for
// PS VR2. The tile's [env] gets PW_PS5XR_VIEW_WIDTH (xr_instance.c view_width: both sides of each eye and the picture's
// width by the same share), read at every start; the player steps it until the crosshair is where the gun shoots.
import {FileSystem} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {envWith} from './remote.js';

const GAMES = `${DATA_DIR}/games`;
const KEY = 'PW_PS5XR_VIEW_WIDTH=';
/** Shares of the headset's width; null = all of it. PS5XR takes 0.6 and up. */
export const PICTURE_WIDTHS = [null, 0.96, 0.94, 0.92, 0.9, 0.88, 0.86, 0.84, 0.82, 0.8, 0.75];

const entryOf = title => `${GAMES}/${title}/entry.ini`;
const textOf = path => { try { return FileSystem.exists(path) ? FileSystem.readFile(path) : ''; } catch { return ''; } };

/** The share an entry.ini sets, or null. */
export function pictureWidthIn(text) {
  const line = String(text || '').split('\n').map(l => l.trim()).find(l => l.startsWith(KEY));
  const share = line ? Number(line.slice(KEY.length)) : NaN;
  return share >= 0.6 && share < 1 ? share : null;
}

export const pictureWidth = title => (title ? pictureWidthIn(textOf(entryOf(title))) : null);

/** entry.ini text with this share (null: no line). */
export function withPictureWidth(text, share) {
  const rest = String(text || '').split('\n').filter(l => !l.trim().startsWith(KEY)).join('\n');
  return share ? envWith(rest, `${KEY}${share}`, true) : rest;
}

/** The share `by` steps along from the tile's current one (-1: back), written for its next start. Returns the new share. */
export function nextPictureWidth(title, by = 1) {
  const path = entryOf(title);
  const text = textOf(path);
  if (!text) throw new Error('This game’s tile has no start file yet. Press Reinstall VR first.');
  const at = PICTURE_WIDTHS.indexOf(pictureWidthIn(text));
  const next = PICTURE_WIDTHS[(at + by + PICTURE_WIDTHS.length) % PICTURE_WIDTHS.length];
  FileSystem.writeFile(path, withPictureWidth(text, next), {sync: true});
  note(`picture width: ${title} ${next ? pictureWidthWords(next) : 'full'}`);
  return next;
}

/** The game page's words for a share. */
export const pictureWidthWords = share => (share ? `${Math.round(share * 100)}%` : 'full');
