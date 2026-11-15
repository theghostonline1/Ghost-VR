// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Stream to headset (app/ghost-vr/src/data/remote.js): the files the app shares with PS5XR's remote backend.
// remote.ini is read with the same rules as remote_settings.h (remote/tests/test_settings.cpp uses the same
// sample), and the status texts come from status.json files the backend wrote in remote/tests/run_pairing_mac.sh.
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const temp = mkdtempSync(join(tmpdir(), 'gv-remote-'));
const files = new Map();
globalThis.__gv = {
  prefs: {},
  FileSystem: {
    exists: path => files.has(path),
    readFile: path => { if (!files.has(path)) throw new Error('none'); return files.get(path); },
    writeFile: (path, text) => { files.set(path, text); },
    mkdir: () => {},
    readDir: path => [...new Set([...files.keys()].filter(f => f.startsWith(`${path}/`)).map(f => f.slice(path.length + 1).split('/')[0]))]
      .map(name => ({name, isDirectory: true})),
  },
  notes: [],
};
writeFileSync(join(temp, 'remote.mjs'), readFileSync(join(here, '../../app/ghost-vr/src/data/remote.js'), 'utf8')
  .replace("import {FileSystem} from '@ps5-react/core';", 'const {FileSystem} = globalThis.__gv;')
  .replace("import {DATA_DIR, note, prefs} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = text => globalThis.__gv.notes.push(text), prefs = globalThis.__gv.prefs;"));
const R = await import(join(temp, 'remote.mjs'));

let failed = 0;
const expect = (name, ok) => { if (!ok) failed += 1; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); };
const INI = '/data/ghostvr/remote/remote.ini';
const KEYS = '/data/ghostvr/remote/known_keys';
const STATUS = '/data/ghostvr/remote/status.json';

// remote.ini, as test_settings.cpp has it
const sample = '# Ghost VR: Stream to headset\npin = 042917\npair_until = 1794000000\n\n[stream]\neye=1440x1600\n; old\nname =  Living room PS5 \n';
const ini = R.parseIni(sample);
expect('ini: pin, window, a line without spaces, trimmed values', ini.pin === '042917' && ini.pair_until === '1794000000' && ini.eye === '1440x1600' && ini.name === 'Living room PS5');
expect('ini: comments and sections are no keys', !('; old' in ini) && Object.keys(ini).length === 4);
const closed = R.iniWith(sample, 'pair_until', '0');
expect('ini: one line set, the rest as it was', R.parseIni(closed).pair_until === '0' && closed.startsWith('# Ghost VR: Stream to headset\npin = 042917\n') && closed.includes('; old\n'));
expect('ini: a missing key goes on the end', R.iniWith('', 'pin', '123456') === 'pin = 123456\n');
expect('ini: no blank lines pile up', R.iniWith('pin = 1\n', 'pin', '654321') === 'pin = 654321\n');

// PIN
expect('makePin: six digits, zeros kept', R.makePin(() => 0.000042) === '000042' && R.makePin(() => 0.9999999) === '999999');
expect('validPin', R.validPin('000000') && !R.validPin('12345') && !R.validPin('12a456') && !R.validPin(''));
expect('no file: no PIN, pairing closed', R.remoteSettings().pin === '' && R.remoteSettings().pairUntil === 0);
const pin = R.ensurePin();
expect('ensurePin makes one and keeps it', R.validPin(pin) && R.ensurePin() === pin && files.get(INI).startsWith('# Ghost VR: Stream to headset.'));
const other = R.changePin();
expect('changePin replaces it in place', R.validPin(other) && R.remoteSettings().pin === other && files.get(INI).split('\n').filter(l => l.startsWith('pin')).length === 1);
files.set(INI, 'pin = 12345\n');
expect('a PIN that isn\'t six digits counts as none', R.remoteSettings().pin === '' && R.validPin(R.ensurePin()));

// pairing
const now = 1794000000;
files.delete(KEYS);
expect('nothing paired: the first headset pairs', R.pairingNow(R.remoteSettings(), R.pairedHeadsets(), now) === 'first');
files.set(KEYS, '1794426412\tUnknown headset\tMEIwBQYDK2VvAzkAb0NscjJL\n1794426476\tQuest 3\tMEIwBQYDK2VvAzkAJTuW\n');
expect('known_keys: newest first', R.pairedHeadsets().map(h => h.name).join() === 'Quest 3,Unknown headset');
expect('one paired: only paired headsets', R.pairingNow(R.remoteSettings(), R.pairedHeadsets(), now) === 'paired-only');
const until = R.openPairing(now);
expect('Pair another headset: 30 minutes', until === now + 1800 && R.remoteSettings().pairUntil === until && R.pairingNow(R.remoteSettings(), R.pairedHeadsets(), now + 60) === 'window');
expect('the window ends', R.pairingNow(R.remoteSettings(), R.pairedHeadsets(), until) === 'paired-only');
R.closePairing();
expect('closePairing', R.remoteSettings().pairUntil === 0);
R.forgetHeadset('MEIwBQYDK2VvAzkAJTuW');
expect('forgetHeadset takes just that one', R.pairedHeadsets().length === 1 && R.pairedHeadsets()[0].name === 'Unknown headset');
R.forgetHeadset('MEIwBQYDK2VvAzkAb0NscjJL');
expect('the last one gone: the first headset pairs again', files.get(KEYS) === '' && R.pairingNow() === 'first');

// the per-game switch in the tile's entry.ini
globalThis.__gv.prefs.tvSound = true; // FAKE79001's PW_VR_AUDIO=tv comes from Settings > Game sound on the TV
const entry = '[game]\nid = FAKE79001\nname = Half-Life: Alyx\n\n[env]\nMESA_VK_WSI_HEADLESS_SWAPCHAIN=true\nPW_VR_AUDIO=tv\n\n[settings]\n';
files.set('/data/ghostvr/games/FAKE79001/entry.ini', entry);
files.set('/data/ghostvr/games/FAKE79002/entry.ini', '[game]\nid = FAKE79002\nname = Google Earth VR\n');
expect('off at first', !R.streams('FAKE79001'));
R.setStreams('FAKE79001', true);
const on = files.get('/data/ghostvr/games/FAKE79001/entry.ini');
expect('on: one line, first in [env], the rest kept', on.split('\n').filter(l => l === 'PW_GV_REMOTE=1').length === 1
  && on.includes('[env]\nPW_GV_REMOTE=1\nMESA_VK') && on.endsWith('[settings]\n') && R.streams('FAKE79001'));
R.setStreams('FAKE79001', true);
expect('on twice: still one line', files.get('/data/ghostvr/games/FAKE79001/entry.ini') === on);
R.setStreams('FAKE79002', true);
expect('a tile without [env] gets one, with its sound on the main port', files.get('/data/ghostvr/games/FAKE79002/entry.ini').endsWith('\n[env]\nPW_GV_REMOTE=1\nPW_VR_AUDIO=tv\n') && R.streams('FAKE79002'));
expect('streamingGames: names from entry.ini', R.streamingGames().map(g => g.name).join() === 'Half-Life: Alyx,Google Earth VR');
R.setStreams('FAKE79001', false);
expect('off: back to the same text', files.get('/data/ghostvr/games/FAKE79001/entry.ini') === entry && !R.streams('FAKE79001'));
let threw = false;
try { R.setStreams('FAKE79009', true); } catch { threw = true; }
expect('a tile with no entry.ini: says so', threw);
// the env line counts against prospero-win's cap (12 since the shell patch): the class lines plus this stay well under
expect('switching on adds just its two lines', files.get('/data/ghostvr/games/FAKE79002/entry.ini').split('\n').filter(l => l.includes('=') && !l.includes(' = ')).length === 2);
globalThis.__gv.prefs.tvSound = false;
R.setStreams('FAKE79002', false);
expect('off with TV sound off in Settings: both lines go', !/GV_REMOTE|PW_VR_AUDIO/.test(files.get('/data/ghostvr/games/FAKE79002/entry.ini')));

// status.json as the backend wrote it in the pairing tests
const T = 1794426550;
const last = R.describeStatus({state: 'left', name: 'Ghost VR', address: '192.168.1.20', port: 9757, mdns: true, started: T - 40,
  headset: 'Quest 3', connected: T - 30, fps: 60, mbps: 48.2, latency_ms: 68, updated: T - 5, error: 'Error on control socket'}, T);
expect(`after a stream: ${last.lines[0]}`, last.tone === 'good' && last.lines[0] === 'Last stream: Quest 3 · 60 fps · 48.2 Mbit/s · 68 ms to the eyes · just now'
  && last.lines.length === 2 && last.lines[1] === 'This PS5 is 192.168.1.20 on your network.');
const live = R.describeStatus({state: 'streaming', headset: 'Quest 3', connected: T - 30, fps: 60, updated: T - 1, address: '10.0.0.5', port: 9800}, T);
expect('while streaming, with a port that isn\'t the default', live.lines[0] === 'Streaming now to Quest 3 · 60 fps' && live.lines[1].endsWith(', port 9800.'));
const stale = R.describeStatus({state: 'streaming', headset: 'Quest 3', connected: T - 7200, fps: 60, updated: T - 3600}, T);
expect('a run that never said goodbye counts as ended', stale.lines[0].startsWith('Last stream: Quest 3') && stale.lines[0].endsWith('an hour ago'));
const nobody = R.describeStatus({state: 'stopped', started: T - 600, updated: T - 300, address: '192.168.1.20'}, T);
expect(`no headset came: ${nobody.lines[0]}`, nobody.tone === 'warn' && nobody.lines[0].startsWith('The last game waited for a headset'));
const wrong = R.describeStatus({state: 'waiting', started: T - 60, updated: T, refused: 1, refused_name: 'Quest 3', refused_reason: 'wrong-pin', refused_at: T}, T);
expect(`wrong PIN: ${wrong.lines[1]}`, wrong.lines[1] === 'Quest 3 typed a wrong PIN.' && wrong.tone === 'warn');
const closedOut = R.describeStatus({state: 'waiting', started: T - 60, updated: T, refused: 2, refused_name: 'Quest 3', refused_reason: 'paired-only', refused_at: T}, T);
expect('not paired: says what to press', closedOut.lines[1].includes('Pair another headset'));
const version = R.describeStatus({state: 'waiting', started: T - 60, updated: T, refused: 1, refused_name: 'Quest 3', refused_reason: 'version', refused_at: T}, T);
expect('another version: says which app', version.lines[1].includes('Ghost VR Wireless'));
const old = R.describeStatus({state: 'left', started: T - 60, headset: 'Quest 3', connected: T - 50, fps: 60, updated: T, refused: 1, refused_reason: 'wrong-pin', refused_name: 'Quest 2', refused_at: T - 3600}, T);
expect('a refusal from an earlier run isn\'t shown', old.lines.length === 1);
const error = R.describeStatus({state: 'error', error: "can't listen on port 9757: Address already in use"}, T);
expect('an error is said', error.tone === 'bad' && error.lines[0].includes('Address already in use'));
expect('no file: nothing to say', R.describeStatus(null) === null && R.streamStatus() === null);
files.set(STATUS, '{"state": "left", "headset": "Quest 3"');
expect('a half-written file reads as none', R.streamStatus() === null);
files.set(STATUS, '{\n "state": "waiting",\n "started": 1794426502\n}\n');
expect('the backend\'s text parses', R.streamStatus().state === 'waiting');
expect('ago', R.ago(T - 30, T) === 'just now' && R.ago(T - 600, T) === '10 minutes ago' && R.ago(T - 5 * 3600, T) === '5 hours ago' && R.ago(T - 3 * 86400, T) === '3 days ago');

console.log(failed ? `${failed} FAILED` : 'all passed');
process.exit(failed ? 1 : 0);
