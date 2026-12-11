// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Steam account. Sign-in, the owned-games list and depot downloads run in the app's engine
// (globalThis.__ghostvr), which keeps the sign-in token on the console; the interface only ever sees
// the account name, whether it is signed in and the QR code to show. The desktop preview signs in as
// a pretend account so the screens can be checked.
import {ON_CONSOLE} from './console.js';

const engine = globalThis.__ghostvr?.call ? globalThis.__ghostvr : null;

let state = {signedIn: false, account: null, owned: null, available: Boolean(engine) || !ON_CONSOLE};
const listeners = new Set();
const set = next => { state = {...state, ...next}; for (const listener of listeners) listener(); };

export const steamState = () => state;
export const subscribeSteam = listener => { listeners.add(listener); return () => listeners.delete(listener); };

function call(name, args = {}) {
  const reply = JSON.parse(engine.call(name, JSON.stringify(args)));
  if (reply.error) throw new Error(reply.error);
  return reply;
}

/** Reads the saved session at start; the engine renews it in the background, so this looks again. */
export function restoreSteam() {
  if (!engine) return;
  try {
    const {signedIn, account, restoring} = call('steam.status');
    set({signedIn, account});
    if (restoring) setTimeout(restoreSteam, 1000);
  } catch { /* signed out */ }
}

/** Starts a QR sign-in; pollQrSignIn gives the code to draw. */
export function startQrSignIn() {
  if (!ON_CONSOLE) return Promise.resolve();
  if (!engine) return Promise.reject(new Error('Steam sign-in needs the console'));
  call('steam.qr.start');
  return Promise.resolve();
}

export function stopQrSignIn() {
  if (engine) call('steam.qr.stop');
}

const PREVIEW_CODE = {version: 1, size: 21, modules: Array.from({length: 441}, (_, i) => ((i % 21) * Math.floor(i / 21) % 3 === 0 ? '1' : '0')).join('')};
let previewPolls = 0;

/** One poll of the QR sign-in: {done, account} once the phone approved it, else {version, size,
 * modules} with the code to draw (Steam replaces it now and then), or nothing yet. */
export function pollQrSignIn() {
  if (!ON_CONSOLE) {
    previewPolls += 1;
    if (previewPolls < 3) return {done: false, ...PREVIEW_CODE};
    previewPolls = 0;
    set({signedIn: true, account: 'preview', owned: [546560, 418370, 3764200, 739630]});
    return {done: true, account: 'preview'};
  }
  const reply = call('steam.qr.poll');
  if (reply.done) set({signedIn: true, account: reply.account});
  return reply;
}

export function signOutSteam() {
  if (engine) {
    try { call('steam.signout'); } catch { /* already out */ }
  }
  set({signedIn: false, account: null, owned: null});
}

/** Whether the account owns the app (unknown lists count as owned; Steam says no at download). */
export function ownsApp(appid) {
  return !state.owned || state.owned.includes(Number(appid));
}

const pause = ms => new Promise(resolve => { setTimeout(resolve, ms); });

/** The signed-in account's games as Steam itself lists them (its active licences), as a Set, or null when
 * that can't be known (signed out, Steam unreachable, no engine). Only for one question: is a copy from a
 * folder or a link the player's own, so Steam's DRM may come off it (install.js stubIsTheirs). ownsApp is
 * the shop's lenient answer and stays so: its list is never loaded on the console. The engine fetches the
 * list once per sign-in. The desktop preview answers from its pretend account. */
export async function verifiedOwned({timeoutMs = 30000} = {}) {
  if (!state.signedIn) return null;
  if (!engine) return ON_CONSOLE ? null : new Set(state.owned || []);
  try {
    call('steam.owned.start');
    for (const until = Date.now() + timeoutMs; Date.now() < until;) {
      const reply = call('steam.owned.poll');
      if (reply.done) return new Set((reply.apps || []).map(Number));
      await pause(250);
    }
  } catch { /* signed out or Steam unreachable: not known */ }
  return null;
}

/** Downloads an app's depots into `path` and checks them, on the engine's worker, then writes Steam's
 * program for it (.ghostvr-launch.json, with the versions Steam lists for it); launchOnly writes only that.
 * A second run picks up where a stopped one ended. `branch`: a Steam version (Properties > Betas) instead
 * of the public one; a finished install in `path` moves to it by downloading only what differs. */
export async function downloadApp(job, appid, path, report, {launchOnly = false, branch = ''} = {}) {
  call('steam.install.start', {appid: Number(appid), path, launchOnly, ...(branch ? {branch} : {})});
  job.stop = () => call('steam.install.stop');
  try {
    for (;;) {
      const reply = call('steam.install.poll');
      if (reply.done) return;
      report(reply.step, reply.total ? reply.bytes / reply.total : 0, {bytes: reply.bytes, total: reply.total});
      await pause(500);
    }
  } finally {
    job.stop = null;
  }
}
