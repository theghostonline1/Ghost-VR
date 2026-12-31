// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Starting a game. A PC game starts its Home tile and a PS5 game starts as itself (it needs no tile):
// this app closes and gv-tool, which outlives it, starts the title once it has gone, since a big app
// can't start another from in front of it. A PS4 game will start as itself once TGOVR can be asked
// for its status without disturbing it. The desktop preview only pretends.
import {BackHandler, FileSystem} from '@ps5-react/core';
import {ON_CONSOLE, installInfo} from './console.js';
import {DATA_DIR, markPlayed, note} from './state.js';
import {tool} from './engine.js';
import {SFPC_TITLE, fixBeforeStart, installStreamFromPc} from './tiles.js';
import {prepareOnline} from './steamonline.js';
import {syncEyes} from './eyes.js';
import {syncFirstPerson} from './firstperson.js';
import {syncGraphics} from './graphics.js';
import {readyFileMod} from './ps5files.js';

const APP_TITLE = 'PPSA99480';

let starting = null;

/** Resolves when the console accepted the launch (with a note to show, or ''); rejects with a message to show.
 * A game set to Steam online gets Valve's client and its session first (steamonline.js prepareOnline).
 * `say` shows a line meanwhile: an update still laying its files is finished first (tiles.js fixBeforeStart).
 * A second press while the first is on its way is the same start. */
export function launch(game, say = () => {}) {
  if (starting?.key === game.k) return starting.done;
  const done = start(game, say).finally(() => { starting = null; });
  starting = {key: game.k, done};
  return done;
}

async function start(game, say) {
  const info = installInfo(game);
  if (!info) throw new Error(`${game.n} isn’t on this console`);
  if (ON_CONSOLE) {
    if (info.kind === 'ps4') throw new Error('Start PS4 games from Home, with TGOVR running');
    const title = info.kind === 'ps5' ? info.id : info.tile;
    if (!title) throw new Error(`${game.n} has no Home tile yet`);
    if (info.kind === 'pc' && await fixBeforeStart(() => say('Finishing the update first'))) note(`launch ${title}: after the fix`);
    const online = info.kind === 'pc' ? await prepareOnline(game) : '';
    if (info.kind === 'pc') for (const [what, sync] of [['eyes', syncEyes], ['graphics', syncGraphics], ['first person', syncFirstPerson]]) {
      try { sync(title); } catch (error) { note(`${what}: ${title}: ${error?.message || error}`); }
    }
    if (info.kind === 'ps5') await readyFileMod(title).catch(error => note(`ps5files: ${title}: ${error.message}`));
    markPlayed(game.k);
    if (online) note(`launch ${title}: ${online}`);
    // an app put in just now gets its place on Home when this one closes: gv-tool waits for that
    await tool('launch', {title, wait: APP_TITLE, ...(info.fresh ? {fresh: 1} : {})}, {onReady: () => BackHandler.exitApp()});
    return online;
  }
  markPlayed(game.k);
  return info.kind === 'pc' ? prepareOnline(game) : '';
}

/** TGOVR's state for the game page: 'running', 'stopped' or 'unknown' (no engine). */
export function tgovrState() {
  return ON_CONSOLE ? 'unknown' : 'running';
}

// Stream from PC: the console becomes a WiVRn headset for a PC running the stock WiVRn server.
// It starts the "Ghost VR Stream from PC" title (tiles.js installs it), which has no tile on this app's Home.
// The title connects to the address in server.uri; without one it lists the servers it finds and asks.
const SFPC_URI = `${DATA_DIR}/sfpc/server.uri`;

/** The title's server.uri for what the player typed: an address, address:port or a whole wivrn:// link. */
export function serverUri(address) {
  let text = String(address || '').trim();
  if (/^wivrn(\+tcp)?:\/\//i.test(text)) return text;
  // what a browser habit adds (console 11-15: "https://192.168.1.20" became wivrn://[https://192.168.1.20]:9757)
  text = text.replace(/^[a-z][a-z0-9+.-]*:\/\//i, '').replace(/\/.*$/, '').trim();
  if (!text) return '';
  const v6 = text.startsWith('[') || (text.match(/:/g) || []).length > 1;
  if (v6) {
    const host = text.replace(/^\[|\](:\d+)?$/g, '');
    const port = /\]:(\d+)$/.exec(text)?.[1] || '9757';
    return `wivrn://[${host}]:${port}`;
  }
  return /:\d+$/.test(text) ? `wivrn://${text}` : `wivrn://${text.replace(/:$/, '')}:9757`;
}

/** Writes the PC's address for the title, installs the title if needed and starts it (closes this app). */
export async function streamFromPc(address) {
  const uri = serverUri(address);
  FileSystem.mkdir(`${DATA_DIR}/sfpc`, {recursive: true});
  if (uri) FileSystem.writeFile(SFPC_URI, `${uri}\n`, {sync: true});
  else if (FileSystem.exists(SFPC_URI)) FileSystem.remove(SFPC_URI);
  note(`stream from pc: ${uri || 'no address, the headset lists what it finds'}`);
  if (!ON_CONSOLE) return;
  const state = await installStreamFromPc();
  if (state !== 'ready') throw new Error('The console is still adding Ghost VR Stream from PC. Try again in a moment');
  await tool('launch', {title: SFPC_TITLE, wait: APP_TITLE}, {onReady: () => BackHandler.exitApp()});
}
