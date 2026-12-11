// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A PS5 with Payload Manager and VIVR, on the Mac, for Ghost VR's payload mods (app/ghost-vr/src/data/payloadmods.js).
// The console's files sit under `root` (root + "/data/..."). Payload Manager 0.6.1 as the console answers it:
// POST /loadpayload:<path> needs X-PLDMGR-Request: 1 and an Origin that matches the Host (else 403), and loads only an
// ELF inside its own folder /data/pldmgr/payloads. It answers 200 once the payload is started, not when it ends.
// "Starting" a payload runs what it stands in for:
//   vr-enable.elf       VIVR's real vr_enable.c (tests/app/vivr), built for the Mac with its two absolute paths under
//                       root, against a stand-in /system_data/priv/mms/appinfo.db (makeAppinfo)
//   ps5-vi-vr-auto.elf  VIVR's resident launcher (native/auto/ps5fg_auto.c): log removed and rewritten, the lock
//                       "<pid> <start>", a running launcher asked to stop through ps5-fg-auto-stop and replaced,
//                       "resident (payload N bytes embedded)"; a launcher exits when the stop file is there and the
//                       lock is not its own (check_stop)
// Used by tests/app/test_payloadmods.mjs, and for the desktop preview:  node tests/app/vivr/sim_pm.mjs <root> [port]
import {execFileSync, spawn} from 'node:child_process';
import {appendFileSync, copyFileSync, existsSync, mkdirSync, mkdtempSync, openSync, readFileSync, readSync, closeSync,
  rmSync, unlinkSync, writeFileSync} from 'node:fs';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {basename, dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';

const HERE = dirname(fileURLToPath(import.meta.url));
const VIVR = '/data/vivr';
const AUTO_LOG = `${VIVR}/ps5-fg-auto.txt`;
const AUTO_LOCK = `${VIVR}/ps5-fg-auto.pid`;
const AUTO_STOP = `${VIVR}/ps5-fg-auto-stop`;
const PAYLOADS = '/data/pldmgr/payloads/';

/** Builds VIVR's vr_enable.c for the Mac with its paths under `root`; returns the program's path. */
export function buildVrEnable(root, out = mkdtempSync(join(tmpdir(), 'gv-vrenable-'))) {
  mkdirSync(join(out, 'native/vr-enable'), {recursive: true});
  const swap = (text, from, to) => {
    if (text.split(from).length !== 2) throw new Error(`vr_enable build: expected one ${from}`);
    return text.replace(from, to);
  };
  let source = readFileSync(join(HERE, 'vr_enable.c'), 'utf8');
  source = swap(source, '#define DB_PATH "/system_data/', '#define DB_PATH SIM_ROOT "/system_data/');
  let dir = readFileSync(join(HERE, 'vivr_dir.h'), 'utf8');
  dir = swap(dir, '#define VIVR_DIR "/data/vivr/"', '#define VIVR_DIR SIM_ROOT "/data/vivr/"');
  dir = swap(dir, '#define VIVR_DIR_NAME "/data/vivr"', '#define VIVR_DIR_NAME SIM_ROOT "/data/vivr"');
  writeFileSync(join(out, 'native/vr-enable/vr_enable.c'), source);
  writeFileSync(join(out, 'native/vivr_dir.h'), dir);
  copyFileSync(join(HERE, 'notify_stub.c'), join(out, 'native/vr-enable/notify_stub.c'));
  const program = join(out, 'vr-enable');
  execFileSync('cc', ['-O1', '-w', `-DSIM_ROOT="${root}"`, `-DSIM_NOTIFY="${root}/notifications.txt"`,
    join(out, 'native/vr-enable/vr_enable.c'), join(out, 'native/vr-enable/notify_stub.c'), '-lsqlite3', '-o', program]);
  return program;
}

/** The system's app database as far as vr-enable reads it: tbl_appinfo rows of titleId, key, val. */
export function makeAppinfo(root, rows) {
  const path = join(root, 'system_data/priv/mms/appinfo.db');
  mkdirSync(dirname(path), {recursive: true});
  if (existsSync(path)) unlinkSync(path);
  const sql = ['CREATE TABLE tbl_appinfo (titleId TEXT NOT NULL, key TEXT NOT NULL, val TEXT, PRIMARY KEY (titleId, key));',
    ...rows.map(([title, key, val]) => `INSERT INTO tbl_appinfo VALUES ('${title}', '${key}', '${val}');`)].join('\n');
  execFileSync('sqlite3', [path], {input: sql});
  return path;
}

/** One title's ATTRIBUTE3 values in the stand-in database. */
export function attribute3(root, title) {
  const out = execFileSync('sqlite3', [join(root, 'system_data/priv/mms/appinfo.db'),
    `SELECT val FROM tbl_appinfo WHERE titleId = '${title}' AND key = 'ATTRIBUTE3';`], {encoding: 'utf8'});
  return out.split('\n').filter(Boolean).map(Number);
}

const stamp = () => new Date().toTimeString().slice(0, 8);

function isElf(path) {
  const fd = openSync(path, 'r');
  const head = Buffer.alloc(4);
  try { readSync(fd, head, 0, 4, 0); } finally { closeSync(fd); }
  return head.equals(Buffer.from([0x7f, 0x45, 0x4c, 0x46]));
}

/** Starts the simulated Payload Manager; resolves with {port, loads, launchers, tick(), close()}. */
export function startSimPm({root, port = 0, vrEnable = buildVrEnable(root)} = {}) {
  const at = path => join(root, path);
  const loads = [];
  const launchers = [];   // {pid, start, running}
  let nextPid = 700;
  const log = line => {
    mkdirSync(at(VIVR), {recursive: true});
    appendFileSync(at(AUTO_LOG), `${stamp()} ${line}\n`);
  };
  const lockPid = () => { try { return parseInt(readFileSync(at(AUTO_LOCK), 'utf8'), 10) || 0; } catch { return 0; } };

  // ps5fg_auto.c check_stop(), which every wait of a running launcher calls
  function tick() {
    for (const launcher of launchers) {
      if (launcher.running && existsSync(at(AUTO_STOP)) && lockPid() !== launcher.pid) {
        launcher.running = false;
        log('a newer launcher took over - exiting');
      }
    }
  }
  const ticker = setInterval(tick, 100);

  // ps5fg_auto.c main(): unlink(LOG_PATH), take_auto_lock(), then "resident"
  function startLauncher(elf) {
    mkdirSync(at(VIVR), {recursive: true});
    if (existsSync(at(AUTO_LOG))) unlinkSync(at(AUTO_LOG));
    const pid = nextPid++;
    const start = Date.now() * 1000;
    const old = launchers.find(launcher => launcher.running && launcher.pid === lockPid());
    writeFileSync(at(AUTO_LOCK), `${pid} ${start}\n`);
    if (old) {
      writeFileSync(at(AUTO_STOP), '');
      tick();
      log(`replaced the running launcher (pid ${old.pid})`);
    }
    if (existsSync(at(AUTO_STOP))) unlinkSync(at(AUTO_STOP));
    launchers.push({pid, start, running: true, elf});
    // the real launcher counts the payload built into it; the stand-in has none, so it gives the file's size
    log(`resident (payload ${readFileSync(elf).length} bytes embedded)`);
  }

  const server = createServer((req, res) => {
    const answer = (status, text) => { res.writeHead(status, {'Content-Type': 'text/plain', 'Content-Length': Buffer.byteLength(text)}); res.end(text); };
    const host = req.headers.host || '';
    if (req.method !== 'POST' || !req.url.startsWith('/loadpayload:')) return answer(405, 'Method Not Allowed');
    if (req.headers['x-pldmgr-request'] !== '1' || req.headers.origin !== `http://${host}`) return answer(403, 'Forbidden');
    const path = decodeURIComponent(req.url.slice('/loadpayload:'.length));
    if (!path.startsWith(PAYLOADS) || path.split('/').includes('..')) return answer(403, 'Forbidden');
    if (!existsSync(at(path))) return answer(404, 'Not Found');
    if (!isElf(at(path))) return answer(400, 'not an ELF');
    loads.push(path);
    const name = basename(path);
    if (name === 'vr-enable.elf') {
      spawn(vrEnable, [], {stdio: 'ignore'});
    } else if (name === 'ps5-vi-vr-auto.elf') {
      startLauncher(at(path));
    }
    return answer(200, 'OK');
  });
  return new Promise(resolve => {
    server.listen(port, '127.0.0.1', () => {
      resolve({
        port: server.address().port, loads, launchers, tick,
        running: () => launchers.filter(launcher => launcher.running),
        close: () => new Promise(done => { clearInterval(ticker); server.close(() => done()); server.closeAllConnections?.(); }),
      });
    });
  });
}

// The desktop preview's console: node tests/app/vivr/sim_pm.mjs <root> [port]. A console with Payload Manager (its
// folder and autoload list, TGOVR in it) and GTA VI PPSA38500 in its app database, unless they are there already.
if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  const root = process.argv[2];
  if (!root) { console.error('usage: node tests/app/vivr/sim_pm.mjs <root> [port]'); process.exit(2); }
  mkdirSync(join(root, 'data/pldmgr/payloads/local/tgovr'), {recursive: true});
  if (!existsSync(join(root, 'data/pldmgr/autoload.txt'))) writeFileSync(join(root, 'data/pldmgr/autoload.txt'), 'local/kstuff\n!3000\nlocal/tgovr\n');
  if (!existsSync(join(root, 'system_data/priv/mms/appinfo.db'))) {
    makeAppinfo(root, [['PPSA38500', 'TITLE', 'Grand Theft Auto VI'], ['PPSA38500', 'ATTRIBUTE3', '8192']]);
  }
  const pm = await startSimPm({root, port: Number(process.argv[3] || 18084)});
  console.log(`simulated Payload Manager on 127.0.0.1:${pm.port}, console files under ${root}`);
  process.on('SIGINT', () => { pm.close().then(() => process.exit(0)); });
  process.on('SIGTERM', () => { pm.close().then(() => process.exit(0)); });
  if (process.env.SIM_CLEAN) process.on('exit', () => rmSync(root, {recursive: true, force: true}));
}
