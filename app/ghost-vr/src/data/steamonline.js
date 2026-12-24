// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Steam online (G3, research/13-steam-host-g3.md): Valve's own Steam client, signed in as the player, beside a PC game,
// as Playden's Steam features = Online (experimental, docs/online-play.md there). A game set to it keeps its own
// steam_api(64).dll; the tile's title starts Ghost VR's steam.exe (engine/steam-host) in a second process on the game's
// Wine server and holds the game until it is signed in and knows the account owns the game (60 s at most). Every Steam
// answer then comes from Valve's code: SteamStub-wrapped copies, login and web-API tickets, owned DLC, online play.
//
// It is off until /data/ghostvr/features.txt (FTP) has a line `online-steam`, and per game after that (game page,
// Steam features), because the game's own bottle holds the account's session while it runs: anything running there
// (a mod) can read it. Online needs a runtime whose Wine and shell can run that second process (entry.js runsHelper).
//
// At Play the app: brings Valve's client up to date (Valve's manifest, its bins_win64 package from Valve over HTTPS,
// SHA-256 checked; Ghost VR never ships Valve's files), writes the session into the game's bottle (gv_steam.cpp
// steam.online.write: C:\ghostvr\online-session.txt, 0600, read once and deleted by the host; the token never reaches
// this code) and makes sure the tile's entry.ini says `steam = online` with its [helper]. A game set back to Offline,
// and every game at the app's start that isn't set to Online, has the handoff and the client's saved sign-in removed.
import {Downloads, FileSystem, Http} from '@ps5-react/core';
import {ON_CONSOLE, installInfo, installedGames} from './console.js';
import {DATA_DIR, note, prefs, setPref} from './state.js';
import {makesDirectCalls, runsHelper, steamOnlineIni} from './entry.js';
import {steamState} from './steam.js';
import {usesEac} from './console.js';

export const FEATURES_FILE = `${DATA_DIR}/features.txt`;
export const STEAM_CLIENT_MANIFEST = 'https://client-update.akamai.steamstatic.com/steam_client_win64';
const GAMES = `${DATA_DIR}/games`;
const textOf = path => { try { return FileSystem.readFile(path); } catch { return ''; } };
const engine = globalThis.__ghostvr?.call ? globalThis.__ghostvr : null;

/** The bridge call's answer; throws its error text. */
function call(name, args = {}) {
  if (!engine) throw new Error('Steam online needs the console');
  const reply = JSON.parse(engine.call(name, JSON.stringify(args)));
  if (reply && reply.error) throw new Error(reply.error);
  return reply;
}

/** features.txt's switches: one per line, blank lines and # comments skipped (Playden's file, same rules). */
export function featuresOf(text) {
  return new Set(String(text || '').split(/\r?\n/).map(line => line.trim()).filter(line => line && !line.startsWith('#')));
}
let features = null;
/** Read once per app start, as Playden does: a change needs the app started again. */
export const onlineFeature = () => (features ??= featuresOf(textOf(FEATURES_FILE))).has('online-steam');

const onlineSet = () => prefs.steamOnline || {};
/** The game is set to Steam online (and the feature is on). */
export const isOnline = game => Boolean(game && onlineFeature() && onlineSet()[game.k]);

/** The value of a [game] key in an entry.ini text. */
export const iniValue = (text, key) => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text || '')?.[1]?.trim() || '';

/** Why a game can't be set to Steam online, in the player's words, or '' when it can. entry: its entry.ini text. */
export function onlineBlocker(game, info, entryText, {signedIn = steamState().signedIn, eac = usesEac(game)} = {}) {
  if (!info || info.kind !== 'pc' || !info.tile) return 'Steam online is for PC games with a Home tile.';
  if (!iniValue(entryText, 'steam_appid')) return 'This copy has no Steam app ID.';
  if (iniValue(entryText, 'method') === 'quest') return 'Quest games don\u2019t use Steam.';
  const runtime = iniValue(entryText, 'runtime');
  if (!runsHelper(runtime)) return `This game\u2019s runtime (${runtime || 'none'}) can\u2019t run Steam beside it yet.`;
  if (eac) return 'Easy Anti-Cheat still won\u2019t run, Steam or not.';
  if (!signedIn) return 'Sign in to Steam first (Get from Steam).';
  return '';
}

const entryPath = title => `${GAMES}/${title}/entry.ini`;
/** The tile's entry.ini text ('' when there is none). */
export const entryTextOf = title => textOf(entryPath(title));

/** The game makes its own system calls and this copy may have them carried over (entry.js DIRECT_CALLS). */
export const directCalls = (game, info = installInfo(game)) => makesDirectCalls(game, info?.source);

/** The tile's entry.ini set to Steam online or back; true when it changed. */
export function applyOnlineEntry(title, on, direct = false) {
  const path = entryPath(title);
  const text = textOf(path);
  if (!text) return false;
  const next = steamOnlineIni(text, on, direct);
  if (next === text) return false;
  FileSystem.writeFile(path, next, {sync: true});
  return true;
}

/** The game's bottle name (entry.ini profile), which the handoff goes into. */
export const profileOf = title => iniValue(textOf(entryPath(title)), 'profile');

/** Sets a game to Steam online or back to offline emulation; off removes what signs its bottle in. */
export function setOnline(game, on) {
  const next = {...onlineSet()};
  if (on) next[game.k] = true;
  else delete next[game.k];
  setPref('steamOnline', next);
  const info = installInfo(game);
  if (!info?.tile) return;
  const changed = applyOnlineEntry(info.tile, on, directCalls(game, info));
  if (!on && ON_CONSOLE) clearHandoff(info.tile);
  note(`steam online ${on ? 'on' : 'off'}: ${game.k} ${info.tile}${changed ? ' (entry)' : ''}`);
}

function clearHandoff(title) {
  const profile = profileOf(title);
  if (!profile) return;
  try {
    const reply = call('steam.online.clear', {profile});
    if (reply.removed) note(`steam online: sign-in removed from ${profile}`);
  } catch (error) {
    note(`steam online clear ${profile}: ${error.message}`);
  }
}

const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

/** Valve's client on the console at the version Valve serves now (downloaded when newer or missing); a failed
 * check keeps a whole installed client. Resolves to the version in place. */
export async function ensureSteamClient(progress = () => {}) {
  const state = call('steam.client.state');
  if (!state.host) throw new Error('This Ghost VR has no Steam host. Update Ghost VR.');
  let manifest;
  try {
    const response = await Http.request(STEAM_CLIENT_MANIFEST, {maxBytes: 256 * 1024, headers: {'User-Agent': 'ghost-vr'}});
    if (!response.ok) throw new Error(`Valve answered ${response.status}`);
    manifest = call('steam.client.manifest', {text: await response.text()});
  } catch (error) {
    if (state.ready) {
      note(`steam client: Valve's list unreachable (${error.message}), keeping ${state.installed}`);
      return state.installed;
    }
    throw new Error(`Valve's Steam client couldn't be checked: ${error.message}`);
  }
  if (state.ready && state.installed === manifest.version) return manifest.version;
  note(`steam client: ${state.installed || 'none'} -> ${manifest.version} (${manifest.bytes} bytes)`);
  FileSystem.mkdir(manifest.downloads, {recursive: true});
  const task = Downloads.enqueue({url: manifest.url, destination: `${manifest.downloads}/${manifest.file}`, rejectHtml: true,
    recoverCompleted: true, expectedBytes: manifest.bytes, sha256: manifest.sha256});
  const off = task.subscribe?.(snap => {
    const total = snap?.total || manifest.bytes;
    if (total && snap?.written >= 0) progress(0.8 * (snap.written / total));
  });
  try {
    await task.done;
  } catch (error) {
    if (state.ready) {
      note(`steam client: download failed (${error.message}), keeping ${state.installed}`);
      return state.installed;
    }
    throw new Error(`Valve's Steam client didn't download: ${error.message}`);
  } finally {
    off?.();
  }
  progress(0.85);
  call('steam.client.unpack.start', {version: manifest.version, file: manifest.file, sha256: manifest.sha256, bytes: manifest.bytes});
  for (;;) {
    const reply = call('steam.client.unpack.poll');
    if (reply.done) {
      progress(1);
      note(`steam client ${reply.version}: ${reply.files} files`);
      return reply.version;
    }
    await sleep(250);
  }
}

/** Before a Play of a game set to Steam online: Valve's client, the tile's entry and the session in its bottle. A
 * game that can't go online starts offline and the message says why. Returns '' or that message. */
export async function prepareOnline(game, progress = () => {}) {
  const info = installInfo(game);
  if (!isOnline(game) || !info?.tile) return '';
  const text = textOf(entryPath(info.tile));
  const blocker = onlineBlocker(game, info, text);
  if (blocker) {
    applyOnlineEntry(info.tile, false);
    clearHandoff(info.tile);
    return `${blocker} It starts offline.`;
  }
  applyOnlineEntry(info.tile, true, directCalls(game, info));
  if (!ON_CONSOLE) return '';
  try {
    await ensureSteamClient(progress);
    const profile = profileOf(info.tile);
    call('steam.online.write', {profile, appid: Number(iniValue(text, 'steam_appid')), keep: Boolean(prefs.steamKeep),
      notice: prefs.steamNotice !== false, invisible: Boolean(prefs.steamInvisible), verbose: false});
    note(`steam online: session handed to ${profile}`);
    return '';
  } catch (error) {
    // This start goes offline (gbe_fork), so the game doesn't wait for a Steam that can't come; the next Play tries again.
    applyOnlineEntry(info.tile, false);
    clearHandoff(info.tile);
    note(`steam online: ${error.message}`);
    return `Steam didn’t start: ${error.message} The game starts offline.`;
  }
}

/** The account list Valve's client keeps in its own folder, shared by every game. */
function clientSignOut() {
  try {
    call('steam.client.signout');
  } catch (error) {
    note(`steam client signout: ${error.message}`);
  }
}

/** At the app's start: every tile that isn't set to Steam online (the feature off included) gets its entry back to
 * offline. Every bottle loses a handoff or a sign-in Valve's client saved there, unless its game is set to online and
 * Settings keeps the sign-in for Home starts (prefs.steamKeep); with that off, the client's account list goes too, as
 * Playden's next start does for "At each Play". */
export function sweepOnline(titles, gameOfTitle = title => installedGames().find(game => installInfo(game)?.tile === title) || null) {
  const done = [];
  const keep = Boolean(prefs.steamKeep);
  for (const title of titles) {
    const game = gameOfTitle(title);
    const on = Boolean(game && isOnline(game));
    if (applyOnlineEntry(title, on, on && directCalls(game))) done.push(`${title} ${on ? 'on' : 'off'}`);
    if ((!on || !keep) && ON_CONSOLE) clearHandoff(title);
  }
  if (!keep && ON_CONSOLE) clientSignOut();
  if (done.length) note(`steam online entries: ${done.join(', ')}`);
  return done;
}

/** At a Steam sign-out, or when Settings stops keeping the sign-in for Home starts: nothing that signs the account in
 * stays in any game's bottle or in Valve's client folder. */
export function clearAllSignIns(titles) {
  if (!ON_CONSOLE) return;
  for (const title of titles) clearHandoff(title);
  clientSignOut();
  note(`steam online: sign-ins cleared from ${titles.length} tile(s)`);
}
