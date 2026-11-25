// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A report's evidence (user 11-24: "each report needs manual input before sending of the exact issue ... have the
// keyboard prompt + an area to select a screenshot", then "screenshots and/or video"). The player's own words are
// required (NOTE_MIN letters, as tools/compat_server.py checks from app 1.0.12 on), and the report can carry up to
// SHOTS_MAX screenshots and one clip from this game's own captures:
//  - screenshots: gv-tool `shots` lists the game's (the PS5 files them under its title, as clips) with a small JPEG
//    each, beside the clips' in the showcase's cache so thumbUrl serves both; `shot` makes the picked one a JPEG
//    to send, as base64 (the app reads files only as text), posted to /reports/<id>/screenshot;
//  - a clip: the showcase's own upload (sendClip), filed under the report (private, never posted), in the
//    background once the report is in.
// Only the console that sent the report can add to it, and only within two hours (the server checks both).
import {FileSystem, Http} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {ON_CONSOLE} from './console.js';
import {tool} from './engine.js';
import {consoleId} from './works.js';
import {MAX_BYTES, MAX_SECONDS, listClips, sendClip, titlesOf} from './showcase.js';

const LIVE = 'https://theghostonline.dev/gvr/v1';
const THUMBS = `${DATA_DIR}/cache/clips`;
const readText = path => { try { return FileSystem.readFile(path); } catch { return null; } };
// The desktop preview can point at a local server, as the showcase does.
const SERVER = ON_CONSOLE ? LIVE : (readText(`${DATA_DIR}/dev-showcase-server`) || LIVE).trim();

export const NOTE_MIN = 10;
export const SHOTS_MAX = 4;
/** Letters and digits in what the player wrote (the server counts the same). */
export const noteLetters = text => String(text || '').replace(/[^\p{L}\p{N}_]/gu, '').length;
export const noteEnough = text => noteLetters(text) >= NOTE_MIN;
/** A clip the server takes as evidence (the showcase's limits). */
export const clipFits = clip => clip.bytes <= MAX_BYTES && clip.seconds <= MAX_SECONDS;

/** This game's screenshots, newest first: {path, title, name, bytes, thumb, when}. */
export async function listShots(game) {
  const titles = titlesOf(game);
  if (!titles.length) return [];
  const list = `${THUMBS}/shots.json`;
  FileSystem.mkdir(THUMBS, {recursive: true});
  await tool('shots', {titles: titles.join(' '), out: THUMBS, list, ...(ON_CONSOLE ? {} : {root: `${DATA_DIR}/dev-av`})});
  const shots = JSON.parse(readText(list) || '[]');
  for (const shot of shots) {
    const [, y, mo, d, h, mi] = /^(\d{4})(\d\d)(\d\d)_(\d\d)(\d\d)/.exec(shot.name) || [];
    shot.when = y ? new Date(+y, mo - 1, +d, +h, +mi) : null;
  }
  return shots.sort((a, b) => (a.name < b.name ? 1 : -1));
}

/** Screenshots and clips together, newest first, each with its kind: what the report's picker shows. */
export async function listEvidence(game, most = 12) {
  const [shots, clips] = await Promise.all([
    listShots(game).catch(error => { note(`evidence: screenshots: ${error.message}`); return []; }),
    listClips(game).catch(error => { note(`evidence: clips: ${error.message}`); return []; }),
  ]);
  return [...shots.map(s => ({...s, kind: 'shot'})), ...clips.map(c => ({...c, kind: 'clip'}))]
    .sort((a, b) => (a.name < b.name ? 1 : -1)).slice(0, most);
}

/** What the picker allows next: up to SHOTS_MAX screenshots and one clip that fits. */
export function pick(picked, item) {
  const has = picked.some(p => p.path === item.path);
  if (has) return picked.filter(p => p.path !== item.path);
  if (item.kind === 'clip') return clipFits(item) ? [...picked.filter(p => p.kind !== 'clip'), item] : picked;
  return picked.filter(p => p.kind === 'shot').length < SHOTS_MAX ? [...picked, item] : picked;
}

async function sendShot(game, id, shot) {
  const out = `${THUMBS}/send.b64`;
  await tool('shot', {path: shot.path, titles: titlesOf(game).join(' '), out, ...(ON_CONSOLE ? {} : {root: `${DATA_DIR}/dev-av`})});
  const data = readText(out);
  try { FileSystem.remove(out); } catch { /* gone already */ }
  if (!data) throw new Error('the screenshot couldn’t be read');
  const response = await Http.request(`${SERVER}/reports/${id}/screenshot?console=${consoleId()}`, {method: 'POST',
    body: JSON.stringify({data}), maxBytes: 16 * 1024, headers: {'Content-Type': 'application/json'}});
  let reply = {};
  try { reply = await response.json(); } catch { /* not JSON */ }
  if (!response.ok) throw new Error(reply.error || `the server answered ${response.status}`);
  note(`evidence: report ${id} ${reply.name} from ${shot.name}`);
}

/** Sends the picked evidence for report `id`: the screenshots now, the clip after them in the background
 * (onClip(fraction) while it goes, onClip(1) when it's there, onClip(-1, message) if it stopped). */
export async function sendEvidence(game, id, picked, onClip = () => {}) {
  let sent = 0;
  for (const shot of picked.filter(p => p.kind === 'shot')) {
    try {
      await sendShot(game, id, shot);
      sent++;
    } catch (error) {
      note(`evidence: report ${id} screenshot ${shot.name}: ${error.message}`);
    }
  }
  const clip = picked.find(p => p.kind === 'clip');
  if (clip) {
    sendClip(game, clip, fraction => onClip(fraction), {}, id)
      .then(() => { note(`evidence: report ${id} clip ${clip.name} sent`); onClip(1); })
      .catch(error => { note(`evidence: report ${id} clip ${clip.name}: ${error.message}`); onClip(-1, error.message); });
  }
  return {shots: sent, clip: Boolean(clip)};
}
