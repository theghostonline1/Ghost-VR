// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Meta sign-in (app data/meta.js) on node, with Meta, the browser and gv-tool's `meta` stood in for:
// Venture's four calls in order with its fields, the callback matched by sha256(challenge)[:16], the files
// the Quest shim copies into a tile (quest/jitmap/jitmap.c meta_sync), and signing out.
import {createHash} from 'node:crypto';
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-meta-'));
let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };

const calls = [];
let callback = null;          // what the stand-in gv-tool answers
let opened = null;
globalThis.__metaFs = {
  exists: existsSync, mkdir: (p, o) => mkdirSync(p, o), chmod: chmodSync, remove: p => rmSync(p, {force: true}),
  readFile: p => readFileSync(p, 'utf8'), writeFile: (p, b) => writeFileSync(p, b),
};
globalThis.__metaHttp = {request: async (url, options) => {
  const fields = Object.fromEntries(new URLSearchParams(options.body));
  calls.push({url, fields, headers: options.headers, method: options.method});
  const reply = body => ({ok: true, status: 200, json: async () => body});
  if (url.endsWith('/webview_tokens_query')) return reply({native_sso_token: 'CHALLENGE-123', native_sso_etoken: 'ETOKEN-456'});
  if (url.endsWith('/webview_blobs_decrypt')) return reply({access_token: 'SSO-TOKEN'});
  if (url.endsWith('/graphql')) return reply({data: {xfr_create_profile_token: {profile_tokens: [{access_token: 'PROFILE-TOKEN', profile_id: '777'}]}}});
  if (url.endsWith('/me')) return reply({id: '1000000000000001', alias: 'tester', display_name: 'Test Er'});
  return {ok: false, status: 404, json: async () => ({})};
}};
globalThis.__metaLinking = {openURL: url => { opened = url; calls.push({url: 'browser'}); return true; }};
globalThis.__metaTool = async (verb, args) => {
  calls.push({url: `tool:${verb}`, args});
  await new Promise(resolve => setTimeout(resolve, 5));
  return {url: callback(args.token)};
};

const stubs = join(temp, 'stubs');
mkdirSync(stubs);
const url = name => pathToFileURL(join(stubs, name)).href;
writeFileSync(join(stubs, 'core.mjs'), 'export const FileSystem = globalThis.__metaFs, Http = globalThis.__metaHttp, Linking = globalThis.__metaLinking;');
writeFileSync(join(stubs, 'state.mjs'), `export const DATA_DIR = ${JSON.stringify(join(temp, 'data'))}, note = () => {};`);
writeFileSync(join(stubs, 'engine.mjs'), 'export const tool = (verb, args) => globalThis.__metaTool(verb, args);');
writeFileSync(join(stubs, 'meta.mjs'), readFileSync(join(source, 'meta.js'), 'utf8')
  .replace("'@ps5-react/core'", `'${url('core.mjs')}'`).replace("'./state.js'", `'${url('state.mjs')}'`)
  .replace("'./engine.js'", `'${url('engine.mjs')}'`));
const meta = await import(url('meta.mjs'));

// SHA-256 against node's
const sha = text => createHash('sha256').update(text, 'utf8').digest('hex');
expect('sha256 matches node for empty, short, 55/56/64-byte and non-ASCII text',
  ['', 'abc', 'a'.repeat(55), 'b'.repeat(56), 'c'.repeat(64), 'd'.repeat(1000), 'Arkham — Shadow ✓'].every(t => meta.sha256(t) === sha(t)));

// The callback's values, decoded as a form is
expect('queryValue decodes %xx and +', meta.queryValue('oculus://x?token=ab&blob=A%2BB+C%3D', 'blob') === 'A+B C=' &&
  meta.queryValue('oculus://x?token=ab&blob=Q', 'token') === 'ab' && meta.queryValue('oculus://x?a=1', 'blob') === '');

// Venture's files: the key from the account id, the index naming it active and signed in
const files = meta.ventureFiles({accountId: '42', alias: 'a', displayName: 'A', profileId: '7', accessToken: 'T'}, new Date('2026-11-09T06:11:33.512Z'));
expect('key = first 12 hex of sha256("ghostvr:<id>")', files.key === sha('ghostvr:42').slice(0, 12) && /^[0-9a-f]{12}$/.test(files.key));
expect('session is Venture SecretStore v2', files.session.version === 2 && files.session.key === files.key &&
  files.session.accessToken === 'T' && files.session.accountId === '42' && files.session.source === 'native-sso' &&
  files.session.savedAt === '2026-11-09T06:11:33Z');
expect('index is Venture v2 with the account active', files.index.version === 2 && files.index.active === files.key &&
  files.index.primary === files.key && files.index.accounts.length === 1 && files.index.accounts[0].signedIn === true &&
  files.index.accounts[0].needsReauth === false && files.index.accounts[0].accountId === '42');

// The whole sign-in
expect('signed out at first', meta.metaState() === null);
callback = token => `oculus://native-sso?token=${token}&blob=BLOB%2Bvalue`;
const steps = [];
const result = await meta.signInMeta({onStep: s => steps.push(s)});
const expectedToken = sha('CHALLENGE-123').slice(0, 16);
const order = calls.map(c => c.url.replace('https://', ''));
expect('Venture’s calls in order, waiting before the browser opens', JSON.stringify(order) === JSON.stringify([
  'meta.graph.meta.com/webview_tokens_query', 'tool:meta', 'browser', 'meta.graph.meta.com/webview_blobs_decrypt',
  'meta.graph.meta.com/graphql', 'graph.oculus.com/me']));
expect('tool waits for this sign-in’s token', calls[1].args.token === expectedToken && calls[1].args.seconds === 600);
expect('Meta’s page with Venture’s app ids', opened.startsWith('https://auth.meta.com/native_sso/confirm?') &&
  opened.includes('native_app_id=512466987071624') && opened.includes('native_sso_etoken=ETOKEN-456'));
const decrypt = calls[3].fields;
expect('blob decrypted with the challenge as request_token', decrypt.blob === 'BLOB+value' && decrypt.request_token === 'CHALLENGE-123' &&
  decrypt.access_token.startsWith('FRL|512466987071624|'));
expect('profile token asked with Venture’s doc id', calls[4].fields.doc_id === '24112177345042346' && calls[4].fields.access_token === 'SSO-TOKEN');
expect('form posts with Venture’s user agent', calls.filter(c => c.method).every(c => c.method === 'POST' &&
  c.headers['User-Agent'] === 'Venture/0.3 native' && c.headers['Content-Type'] === 'application/x-www-form-urlencoded'));
expect('steps start, browser, verify', JSON.stringify(steps) === '["start","browser","verify"]');
expect('signed in as the alias', result.alias === 'tester' && meta.metaState()?.alias === 'tester');
const dir = join(temp, 'data', 'meta');
const saved = JSON.parse(readFileSync(join(dir, 'session.json'), 'utf8'));
const key = readFileSync(join(dir, 'account'), 'utf8').trim();
expect('files for the shim: account key, session with the profile token, index', key === sha('ghostvr:1000000000000001').slice(0, 12) &&
  saved.accessToken === 'PROFILE-TOKEN' && saved.profileId === '777' && saved.key === key &&
  JSON.parse(readFileSync(join(dir, 'index.json'), 'utf8')).active === key);

// A callback from another attempt is refused
callback = () => 'oculus://native-sso?token=0000000000000000&blob=X';
let error = '';
try { await meta.signInMeta(); } catch (e) { error = e.message; }
expect('another attempt’s callback is refused', /another attempt/.test(error));

// Sign out
meta.signOutMeta();
expect('signing out removes the files', meta.metaState() === null && !existsSync(join(dir, 'account')) && !existsSync(join(dir, 'session.json')));

rmSync(temp, {recursive: true, force: true});
console.log(failed ? `test_meta: ${failed} FAILED` : 'test_meta: all ok');
process.exit(failed ? 1 : 0);
