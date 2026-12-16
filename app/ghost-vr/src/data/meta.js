// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Meta account for Quest games. Store games (Batman: Arkham Shadow) start Meta's platform, which in
// Venture works only with a signed-in account: without one its init fails ("unauthenticated") and the game
// stops before its menus. This is Venture's own sign-in (its common/meta/auth.cpp and Store::identity, the
// same four calls), done on the console:
//   1. webview_tokens_query gives a challenge and the address of Meta's page;
//   2. the page opens in the system browser (Linking.openURL), where the player signs in or makes an
//      account and presses Continue. That sends the browser to oculus://...?token=&blob=, which the
//      console can't open; gv-tool's `meta` reads that address from the browser's network process
//      (engine/gv_tool.c), matched by token = the first 16 hex of sha256(challenge), Venture's check;
//   3. webview_blobs_decrypt turns the blob into a token, graphql gives the Quest profile token;
//   4. graph.oculus.com/me names the account.
// The session goes to <data>/meta: session.json (Venture's SecretStore v2 contents), index.json (its account
// index) and account (the key). ghostvr_jitmap.dll copies them into the Venture data of whichever Quest
// tile starts (quest/jitmap/jitmap.c), so one sign-in covers every Quest game; signing out removes them.
import {FileSystem, Http, Linking} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';
import {tool} from './engine.js';

const APP = '512466987071624';
const FRL = `FRL|${APP}|01d4a1f7fd0682aea7ee8ae987704d63`;
const UA = 'Venture/0.3 native';
export const META_DIR = `${DATA_DIR}/meta`;
const WAIT_SECONDS = 600;

const listeners = new Set();
let cached;
const emit = () => { cached = undefined; listeners.forEach(fn => fn()); };
export const subscribeMeta = fn => { listeners.add(fn); return () => listeners.delete(fn); };

/** The signed-in account, {alias, accountId}, or null. */
export function metaState() {
  if (cached !== undefined) return cached;
  try {
    const session = JSON.parse(FileSystem.readFile(`${META_DIR}/session.json`));
    cached = session.accessToken && session.accountId ? {alias: session.alias || session.displayName || session.accountId,
      accountId: session.accountId} : null;
  } catch {
    cached = null;
  }
  return cached;
}

const form = fields => Object.entries(fields).map(([k, v]) => `${encodeURIComponent(k)}=${encodeURIComponent(v)}`).join('&');

async function post(url, fields) {
  const response = await Http.request(url, {method: 'POST', body: form(fields), maxBytes: 1024 * 1024,
    headers: {'Content-Type': 'application/x-www-form-urlencoded', 'User-Agent': UA}});
  let json = null;
  try { json = await response.json(); } catch { json = null; }
  const error = json?.error || (Array.isArray(json?.errors) && json.errors[0]);
  if (!response.ok || !json || error) {
    const code = error?.code ? ` code ${error.code}` : '';
    throw new Error(`Meta’s ${url.split('/').pop()} failed (HTTP ${response.status}${code})`);
  }
  return json;
}

/** One query value of an address, decoded the way a form is (+ is a space). */
export function queryValue(url, key) {
  const query = url.slice(url.indexOf('?') + 1).split('#')[0];
  for (const part of query.split('&')) {
    const at = part.indexOf('=');
    if (at > 0 && part.slice(0, at) === key) return decodeURIComponent(part.slice(at + 1).replace(/\+/g, ' '));
  }
  return '';
}

/** Signs in. onStep(name) follows it: 'start', 'browser' (Meta's page is open), 'verify', then resolves
 * with {alias}. */
export async function signInMeta({onStep = () => {}} = {}) {
  try {
    return await signIn(onStep);
  } catch (error) {
    // The reason goes in the app's log, so a report from the player shows where it stopped.
    note(`meta: sign-in stopped: ${error?.message || error}`);
    throw error;
  }
}

async function signIn(onStep) {
  onStep('start');
  note('meta: sign-in started');
  const begin = await post('https://meta.graph.meta.com/webview_tokens_query', {access_token: FRL});
  const challenge = begin.native_sso_token, etoken = begin.native_sso_etoken;
  if (!challenge || !etoken) throw new Error('Meta’s reply had no sign-in challenge');
  const token = sha256(challenge).slice(0, 16);
  const page = `https://auth.meta.com/native_sso/confirm?${form({native_app_id: APP, source_app_id: APP,
    native_sso_etoken: etoken, utm_source: 'venture'})}`;
  // Waiting first, so the address is caught however fast the player is.
  const waiting = tool('meta', {token, seconds: WAIT_SECONDS});
  if (!Linking.openURL(page)) throw new Error('The console’s browser didn’t open');
  onStep('browser');
  const {url} = await waiting;
  note(`meta: the browser's callback arrived (${url.length} characters)`);
  if (queryValue(url, 'token') !== token) throw new Error('That sign-in belongs to another attempt. Start again');
  const blob = queryValue(url, 'blob');
  if (!blob) throw new Error('Meta’s answer had no sign-in in it. Start again');
  onStep('verify');
  const decrypted = await post('https://meta.graph.meta.com/webview_blobs_decrypt',
    {access_token: FRL, blob, request_token: challenge});
  if (!decrypted.access_token) throw new Error('Meta didn’t return a sign-in token');
  const profiles = await post('https://meta.graph.meta.com/graphql', {access_token: decrypted.access_token,
    doc_id: '24112177345042346', variables: JSON.stringify({app_id: '1582076955407037'})});
  const profile = profiles?.data?.xfr_create_profile_token?.profile_tokens?.[0];
  if (!profile?.access_token) throw new Error('Meta gave no Quest account for this sign-in');
  const me = await post('https://graph.oculus.com/me', {access_token: profile.access_token,
    fields: 'id,alias,display_name', method: 'GET'});
  const accountId = String(me.id || '');
  if (!/^\d+$/.test(accountId)) throw new Error('Meta didn’t name the account');
  saveMeta({accountId, alias: me.alias || me.display_name || '', displayName: me.display_name || '',
    profileId: profile.profile_id || '', accessToken: profile.access_token});
  return {alias: metaState().alias};
}

/** Venture's files for an account: the key (12 hex, the same for the same account every time, so its
 * Venture data and expansion-file copy stay put), the session and the account index. */
export function ventureFiles({accountId, alias, displayName, profileId, accessToken}, now = new Date()) {
  const key = sha256(`ghostvr:${accountId}`).slice(0, 12);
  const at = now.toISOString().replace(/\.\d+Z$/, 'Z');
  const session = {version: 2, key, accessToken, accountId, alias, displayName, profileId, savedAt: at, source: 'native-sso'};
  const index = {version: 2, primary: key, active: key, appSharing: false,
    accounts: [{key, accountId, signedIn: true, needsReauth: false, addedAt: at, lastUsedAt: at}]};
  return {key, session, index};
}

function saveMeta(account) {
  const {key, session, index} = ventureFiles(account);
  FileSystem.mkdir(META_DIR, {recursive: true});
  // The tile reads them, so they stay readable; the session first, the key last (the shim goes by the key).
  for (const [name, body] of [['session.json', JSON.stringify(session)], ['index.json', JSON.stringify(index)], ['account', `${key}\n`]]) {
    FileSystem.writeFile(`${META_DIR}/${name}`, body, {sync: true});
    FileSystem.chmod(`${META_DIR}/${name}`, 0o644);
  }
  note(`meta: signed in (key ${key})`);   // no name or number: app.log goes with some reports
  emit();
}

export function signOutMeta() {
  for (const name of ['account', 'index.json', 'session.json']) {
    try { FileSystem.remove(`${META_DIR}/${name}`); } catch { /* gone */ }
  }
  note('meta: signed out');
  emit();
}

// --- SHA-256 (Venture's sign-in check and the account key) -------------------------------------------
const K = [
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
  0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
  0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
  0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
  0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
  0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2];

/** Lowercase hex SHA-256 of a string's UTF-8 bytes. */
export function sha256(text) {
  const bytes = [];
  for (const ch of unescape(encodeURIComponent(text))) bytes.push(ch.charCodeAt(0));
  const bits = bytes.length * 8;
  bytes.push(0x80);
  while (bytes.length % 64 !== 56) bytes.push(0);
  for (let i = 7; i >= 0; i--) bytes.push(i > 3 ? 0 : (bits >>> (i * 8)) & 0xff);
  const h = [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19];
  const w = new Array(64);
  const rotr = (x, n) => (x >>> n) | (x << (32 - n));
  for (let at = 0; at < bytes.length; at += 64) {
    for (let i = 0; i < 16; i++) w[i] = (bytes[at + i * 4] << 24) | (bytes[at + i * 4 + 1] << 16) | (bytes[at + i * 4 + 2] << 8) | bytes[at + i * 4 + 3];
    for (let i = 16; i < 64; i++) {
      const s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >>> 3);
      const s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >>> 10);
      w[i] = (w[i - 16] + s0 + w[i - 7] + s1) | 0;
    }
    let [a, b, c, d, e, f, g, hh] = h;
    for (let i = 0; i < 64; i++) {
      const t1 = (hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i]) | 0;
      const t2 = ((rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c))) | 0;
      hh = g; g = f; f = e; e = (d + t1) | 0; d = c; c = b; b = a; a = (t1 + t2) | 0;
    }
    [a, b, c, d, e, f, g, hh].forEach((v, i) => { h[i] = (h[i] + v) | 0; });
  }
  return h.map(v => (v >>> 0).toString(16).padStart(8, '0')).join('');
}
