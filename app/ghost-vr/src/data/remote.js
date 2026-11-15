// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Stream to headset: a PC game plays on a Quest instead of PS VR2, over the home network. The PS5 runs the
// game; PS5XR's remote backend (remote/backend/psvr2_remote.cpp, inside the game's wineopenxr.prx) sends both
// eyes as one picture to Ghost VR Wireless, our build of WiVRn's headset app. What this app and the backend
// share, in /data/ghostvr/remote (the backend's side: remote/backend/remote_settings.h):
//   remote.ini   this app writes it: the console's PIN, and until when another headset may pair. The
//                backend reads it when a game starts; it writes it only to make a PIN when there is none
//                and to close the pairing window once a headset has used it.
//   known_keys   paired headsets, one per line: last connection (unix seconds), name, public key.
//   status.json  the backend writes it while a game streams; this app doesn't run beside a game, so it
//                shows it as the last stream.
// A game streams when its tile's [env] has PW_GV_REMOTE=1, read at every start like PW_VR_AUDIO.
// Who may pair: the first headset, with the PIN; after that only paired headsets, unless Pair another
// headset is open (PAIR_MINUTES, one headset). Five wrong PINs close pairing until the game starts again.
import {FileSystem} from '@ps5-react/core';
import {DATA_DIR, note, prefs} from './state.js';

export const REMOTE_DIR = `${DATA_DIR}/remote`;
const INI = `${REMOTE_DIR}/remote.ini`;
const KEYS = `${REMOTE_DIR}/known_keys`;
const STATUS = `${REMOTE_DIR}/status.json`;
const GAMES = `${DATA_DIR}/games`;
// prospero-win takes [env] names only from its own families (PW_, DXVK_, MESA_, ...); any other name
// refuses the whole profile (pw_game_profile.c debug_env_field), so the switch is a PW_ name.
export const STREAM_ENV = 'PW_GV_REMOTE=1';
// The capture encoder takes the system's main mix: a streaming game's sound stays on the main port (the
// shell's PW_VR_AUDIO=tv, tiles.js TV_SOUND), else it plays on the DualSense with no PS VR2 plugged in.
export const STREAM_SOUND = 'PW_VR_AUDIO=tv';
export const PAIR_MINUTES = 30;
export const CLIENT_NAME = 'Ghost VR Wireless';
const INI_HEAD = '# Ghost VR: Stream to headset. The Ghost VR app writes this; a game that streams reads it as it starts.\n';

const textOf = path => { try { return FileSystem.exists(path) ? FileSystem.readFile(path) : ''; } catch { return ''; } };
const nowSeconds = () => Math.floor(Date.now() / 1000);

// --- remote.ini (the same rules as remote_settings.h's parse_ini and ini_with) ---------------------------

/** "key = value" per line; # and ; start comments, [sections] are skipped. */
export function parseIni(text) {
  const out = {};
  for (const raw of String(text || '').split('\n')) {
    const line = raw.trim();
    if (!line || line[0] === '#' || line[0] === ';' || line[0] === '[') continue;
    const eq = line.indexOf('=');
    if (eq < 0) continue;
    const key = line.slice(0, eq).trim();
    if (key) out[key] = line.slice(eq + 1).trim();
  }
  return out;
}

/** The text with one key's line set (or added at the end), every other line as it was. */
export function iniWith(text, key, value) {
  const lines = String(text || '').split('\n');
  if (lines.length && lines[lines.length - 1] === '') lines.pop();
  let done = false;
  const out = lines.map(line => {
    const parsed = parseIni(line);
    if (!done && Object.keys(parsed).length === 1 && key in parsed) {
      done = true;
      return `${key} = ${value}`;
    }
    return line;
  });
  if (!done) out.push(`${key} = ${value}`);
  return `${out.join('\n')}\n`;
}

export const validPin = pin => /^\d{6}$/.test(pin || '');
export const makePin = (random = Math.random) => String(Math.floor(random() * 1e6) % 1e6).padStart(6, '0');

function writeIni(key, value) {
  FileSystem.mkdir(REMOTE_DIR, {recursive: true});
  FileSystem.writeFile(INI, iniWith(textOf(INI) || INI_HEAD, key, value), {sync: true});
}

/** {pin ('' when none), pairUntil (unix seconds, 0 = closed)} */
export function remoteSettings() {
  const ini = parseIni(textOf(INI));
  return {pin: validPin(ini.pin) ? ini.pin : '', pairUntil: Number(ini.pair_until) || 0};
}

/** The console's PIN, made the first time anything needs it. */
export function ensurePin() {
  const {pin} = remoteSettings();
  if (pin) return pin;
  const made = makePin();
  writeIni('pin', made);
  note('stream: PIN made');
  return made;
}

/** A new PIN; headsets already paired keep working (they never type it again). */
export function changePin() {
  const made = makePin();
  writeIni('pin', made);
  note('stream: new PIN');
  return made;
}

/** Pair another headset: the next PAIR_MINUTES, for one headset. Returns the end (unix seconds). */
export function openPairing(now = nowSeconds()) {
  ensurePin();
  const until = now + PAIR_MINUTES * 60;
  writeIni('pair_until', String(until));
  note(`stream: pairing open for ${PAIR_MINUTES} minutes`);
  return until;
}

export function closePairing() {
  writeIni('pair_until', '0');
  note('stream: pairing closed');
}

// --- paired headsets -------------------------------------------------------------------------------------

/** known_keys lines: "<last connection>\t<name>\t<public key>" (gv_keys.h). Newest first. */
export function parseKeys(text) {
  const out = [];
  for (const line of String(text || '').split('\n')) {
    const [last, name, key] = line.split('\t');
    if (!key || !key.trim()) continue;
    out.push({last: Number(last) || 0, name: (name || '').trim() || 'Headset', key: key.trim()});
  }
  return out.sort((a, b) => b.last - a.last);
}

export const pairedHeadsets = () => parseKeys(textOf(KEYS));

/** Takes one headset off the list: it has to pair again with the PIN. */
export function forgetHeadset(key) {
  const lines = textOf(KEYS).split('\n').filter(line => line.trim() && line.split('\t')[2]?.trim() !== key);
  FileSystem.writeFile(KEYS, lines.length ? `${lines.join('\n')}\n` : '', {sync: true});
  note('stream: a paired headset removed');
  return pairedHeadsets();
}

/** Who may pair at the next game start, as the backend decides it (wrong PINs only count within a run). */
export function pairingNow(settings = remoteSettings(), headsets = pairedHeadsets(), now = nowSeconds()) {
  if (!settings.pin) return headsets.length ? 'paired-only' : 'first';   // the backend makes a PIN on start
  if (!headsets.length) return 'first';
  return now < settings.pairUntil ? 'window' : 'paired-only';
}

// --- which games stream ----------------------------------------------------------------------------------

/** entry.ini text with `line` in [env] (on) or without it (off); refreshSound's rule. */
export function envWith(text, line, on) {
  const lines = String(text || '').split('\n');
  const has = lines.some(l => l.trim() === line);
  if (has === on) return text;
  if (!on) return lines.filter(l => l.trim() !== line).join('\n');
  const at = lines.findIndex(l => l.trim() === '[env]');
  if (at >= 0) return [...lines.slice(0, at + 1), line, ...lines.slice(at + 1)].join('\n');
  const body = lines[lines.length - 1] === '' ? lines.slice(0, -1) : lines;
  return [...body, '', '[env]', line, ''].join('\n');
}

const entryOf = title => `${GAMES}/${title}/entry.ini`;
export const streams = title => Boolean(title) && textOf(entryOf(title)).split('\n').some(line => line.trim() === STREAM_ENV);

/** Turns streaming on or off for a tile, from its next start. Makes the PIN when it goes on. */
export function setStreams(title, on) {
  const path = entryOf(title);
  const text = textOf(path);
  if (!text) throw new Error('This game’s tile has no start file yet. Press Reinstall VR first.');
  // sound on the main port while it streams; off again only if Settings > Game sound on the TV is off
  const next = envWith(envWith(text, STREAM_SOUND, on || !!prefs.tvSound), STREAM_ENV, on); // GV_REMOTE first in [env]
  if (next !== text) FileSystem.writeFile(path, next, {sync: true});
  if (on) ensurePin();
  note(`stream: ${title} ${on ? 'on' : 'off'}`);
  return streams(title);
}

/** Tiles that stream, with the game's name from their entry.ini. */
export function streamingGames() {
  let names = [];
  try { names = FileSystem.readDir(GAMES).map(entry => entry.name).filter(name => /^FAKE79\d{3}$/.test(name)); } catch { names = []; }
  return names.filter(streams).map(title => ({title, name: parseIni(textOf(entryOf(title))).name || title}));
}

// --- the last stream -------------------------------------------------------------------------------------

export function streamStatus() {
  try {
    const status = JSON.parse(textOf(STATUS));
    return status && typeof status === 'object' ? status : null;
  } catch {
    return null;
  }
}

export function ago(seconds, now = nowSeconds()) {
  const s = Math.max(0, now - seconds);
  if (s < 90) return 'just now';
  if (s < 3600) return `${Math.round(s / 60)} minutes ago`;
  if (s < 2 * 3600) return 'an hour ago';
  if (s < 86400) return `${Math.round(s / 3600)} hours ago`;
  if (s < 2 * 86400) return 'yesterday';
  return `${Math.round(s / 86400)} days ago`;
}

const REFUSED = {
  'wrong-pin': name => `${name} typed a wrong PIN.`,
  'wrong-pin-closed': name => `${name} typed a wrong PIN five times, so pairing closed until the game started again.`,
  'wrong-pins': () => 'Five wrong PINs, so pairing closed until the game started again.',
  'paired-only': name => `${name} isn’t paired. Press Pair another headset, then start the game again.`,
  'no-pin': name => `${name} isn’t paired. Press Pair another headset, then start the game again.`,
  version: name => `${name} runs another version of ${CLIENT_NAME}. Install the one from this Ghost VR release.`,
};

/**
 * What the page says about the last game that streamed: {lines: [text], tone: 'good' | 'warn' | 'bad' | null},
 * or null when nothing has streamed on this console yet.
 */
export function describeStatus(status, now = nowSeconds()) {
  if (!status || !status.state) return null;
  const lines = [];
  let tone = null;
  const live = status.state === 'streaming' && now - (status.updated || 0) < 10;
  if (status.state === 'error') {
    lines.push(`The last game couldn’t stream: ${status.error || 'unknown error'}.`);
    tone = 'bad';
  } else if (status.connected && status.headset) {
    const numbers = [status.fps ? `${status.fps} fps` : '', status.mbps ? `${status.mbps} Mbit/s` : '',
      status.latency_ms ? `${status.latency_ms} ms to the eyes` : ''].filter(Boolean);
    lines.push(live ? `Streaming now to ${status.headset}${numbers.length ? ` · ${numbers.join(' · ')}` : ''}`
      : `Last stream: ${status.headset}${numbers.length ? ` · ${numbers.join(' · ')}` : ''} · ${ago(status.updated || status.connected, now)}`);
    if (status.error && status.state !== 'streaming' && !/control socket|backend stopping/i.test(status.error)) lines.push(`It ended with: ${status.error}`);
    tone = 'good';
  } else if (status.started) {
    lines.push(`The last game waited for a headset and none connected (${ago(status.updated || status.started, now)}).`);
    tone = 'warn';
  }
  if (status.refused && status.refused_at && status.refused_at >= (status.started || 0)) {
    const say = REFUSED[status.refused_reason] || (name => `${name} couldn’t connect.`);
    lines.push(say(status.refused_name || 'A headset'));
    tone = tone === 'good' ? 'good' : 'warn';
  }
  if (status.address) lines.push(`This PS5 is ${status.address} on your network${status.port && status.port !== 9757 ? `, port ${status.port}` : ''}.`);
  if (status.mdns === false) lines.push('The headset couldn’t find the PS5 by itself: type that address in the headset app.');
  return {lines, tone};
}
