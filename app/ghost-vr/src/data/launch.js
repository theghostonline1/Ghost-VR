// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Starting a game. A PC game starts its Home tile and a PS5 game starts as itself (it needs no tile):
// this app closes and gv-tool, which outlives it, starts the title once it has gone, since a big app
// can't start another from in front of it. A PS4 game will start as itself once TGOVR can be asked
// for its status without disturbing it. The desktop preview only pretends.
import {BackHandler} from '@ps5-react/core';
import {ON_CONSOLE, installInfo} from './console.js';
import {markPlayed} from './state.js';
import {tool} from './engine.js';

const APP_TITLE = 'PPSA99480';

/** Resolves when the console accepted the launch; rejects with a message to show. */
export async function launch(game) {
  const info = installInfo(game);
  if (!info) throw new Error(`${game.n} isn’t on this console`);
  if (ON_CONSOLE) {
    if (info.kind === 'ps4') throw new Error('PS4 games start from Home for now, with TGOVR running');
    const title = info.kind === 'ps5' ? info.id : info.tile;
    if (!title) throw new Error(`${game.n} has no Home tile yet`);
    markPlayed(game.k);
    await tool('launch', {title, wait: APP_TITLE}, {onReady: () => BackHandler.exitApp()});
    return;
  }
  markPlayed(game.k);
}

/** TGOVR's state for the game page: 'running', 'stopped' or 'unknown' (no engine). */
export function tgovrState() {
  return ON_CONSOLE ? 'unknown' : 'running';
}
