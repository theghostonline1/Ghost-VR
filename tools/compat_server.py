#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""What players say about each game, sent from Ghost VR on the console: the games that work and the
ones that need fixing. The logs of the run that went wrong are private: only the theghostonline account
reads them, signed in on theghostonline.dev (the session cookie) or with its API token.

usage: compat_server.py --data <folder> [--port 8791] [--fixes-repo <GitHub repo URL>] [--discord <bot.json>]
       compat_server.py --data <folder> --takeback <key> [--console <hash prefix>]   take a false Works back
       compat_server.py --data <folder> --works <key>                                 who said it works (hashes)
       compat_server.py --data <folder> --fixed <version> --reports 10,11            a release fixed these reports
       compat_server.py --data <folder> --fixed - --reports 10                       not fixed after all
       compat_server.py --data <folder> --hide --reports 80                          off the public list (kept for the owner)
       compat_server.py --data <folder> --unhide --reports 80                        back on it

  GET  /gvr/                                     the list as a page
  GET  /gvr/v1/works.json                        {schema, games: {key: consoles}}
  GET  /gvr/v1/confirm.json                      {schema, games: {key: {state, since}}}: games whose fix or ask waits
                                                 for a Works from release `since` or newer (the app asks "did it work?")
  GET  /gvr/v1/charts.json                       {schema, trending: [key], fixed: [[key, version, day]]} for the app's Home:
                                                 the games with most Works presses in seven days, and the ones a release
                                                 fixed. An order and dates only, never how many
  POST /gvr/v1/works?key=steam:450390&console=<id>&name=The%20Lab&type=openvr  it works on a console, also with
                                                 &mod=<id,id>&fw=13.60 for the mods and the fix it's played with
  POST /gvr/v1/report                            JSON {key, name, type, problem, console, app, logs}, also {mod: "id,id",
                                                 share}: with share, the mod's own log (mod*.log) and the player's
                                                 words go to its maker's thread on Discord, and nothing else does
  DELETE /gvr/v1/reports/<id>?console=<id>       the sender takes its own report down (logs and evidence too)
  POST /gvr/v1/reports/<id>/screenshot?console=<id>  JSON {data: base64 JPEG}: a screenshot the player picked as
                                                 evidence, from the console that sent the report, within 2 hours,
                                                 up to 4 (shot-1.jpg ...); a clip as evidence goes through the
                                                 showcase's upload with {report: <id>} and stays private (clip)
  GET  /gvr/v1/reports.json                      every report, newest first, without the logs, with the
                                                 release that fixed it (fixed_in) once there is one
                                                 (hidden ones only for the owner, marked hidden)
  GET  /gvr/v1/reports/<id>/<log name>           one log of a report, as text: owner only (theghostonline's
                                                 Forgejo session); shot-N.jpg and clip (clip.preview.mp4) the same
                                                 Forgejo session cookie, or Authorization: token <its token>)
  PUT  /gvr/v1/eboots/<sha256>/data?offset=N     X-Token; the next part of a PS4 game's eboot.bin, when a
                                                 report's answer asked for it ({eboot: {url, token, received,
                                                 bytes, chunk}}; {eboot: {kept: true}} when it is here already)
  GET  /gvr/v1/eboots/<sha256>.bin               that eboot.bin, whole and checked: owner only (as the logs)
  GET  /gvr/v1/fixes.json                        {schema, version, gamedata, modrecipes, uevrpacks, payloadmods,
                                                 titlemods, nexusapp, nexusgames, nexusrecipes}: the community fixes as merged on the public repo's main
                                                 branch
  GET  /gvr/v1/mods.json, /gvr/mods...           the community mods: gvr_mods.py, beside this file
  /gvr/v1/mods/submit, /gvr/v1/mods/fix, /gvr/v1/link, /gvr/v1/discord
                                                 how mods and shared fixes come in: gvr_desk.py, beside this file
                                                 (and the buttons under #rules on Discord: gvr_rules.py)
  GET  /gvr/v1/health

  Showcase (clips players send from the app, posted on Discord once the owner approves them):
  POST   /gvr/v1/showcase                        JSON {key, name, type, title, clip, bytes, seconds, console, app}
                                                 -> {id, token, chunk}
  PUT    /gvr/v1/showcase/<id>/data?offset=N     X-Token; the next part of the file (at most `chunk` bytes)
  POST   /gvr/v1/showcase/<id>/done              X-Token; the whole file is here, it goes to review
  GET    /gvr/v1/showcase/<id>                   X-Token; {state, received, page}
  DELETE /gvr/v1/showcase/<id>                   X-Token; removed from here and from Discord
  GET    /gvr/showcase/<id>                      the clip's page (what Discord embeds)
  GET    /gvr/showcase/<id>.webm|.mp4            the clip itself, with ranges
  GET    /gvr/showcase/<id>.preview.mp4          what Discord plays: 720p SDR H.264, small enough for it

The app's It works button is trusted as it is. A report has to carry the log that the game's kind of
run writes (a PC game's session log from the start of the run, a PS4 game's TGOVR log from its launch)
and one of the listed problems, so it can be acted on. `console` is a random id the app makes once,
stored only as a hash. Addresses and e-mail addresses are taken out of the logs; nothing about the
sender is stored or logged. The logs hold a player's installed games and what they did in the app, so the
public page and API never show them. Forgejo itself says who is asking (the name on its /user/settings page
for a session, /api/v1/user for a token); only OWNER gets in, other signed-in users don't, and the answer is
kept for two minutes.

A clip is kept here first and only then announced: a post in the private review channel that mentions
the owner, with ✅ and ❌ on it, made once ffmpeg has the clip's preview. ✅ from anyone who can see that channel posts it in
the public showcase channel (its title and the preview playing, no link), ❌ deletes it.
Every Discord call is retried until it works, so a clip is never lost between the two.

The fixes file is built here, from the public repo's main branch on this server's own Forgejo, so the
app makes one request and gets one version (the commit) that reports then carry. Only merged data gets
in: the app downloads files and sets DLL overrides from it, so it never comes from reports.

A report is fixed when --fixed marks it with the release that fixed it, or when the game's entry in the
fixes file changed after it was sent (the server notes when each entry changes). A game with no open
report then shows the release to try again. After a game's first fix, a new report only counts when it
comes from the newest Ghost VR at the time it was sent: an older app hasn't got the fix. The releases
and their dates come from the same Forgejo.
"""
import argparse
import base64
import concurrent.futures
import http.client
import gzip
import hashlib
import html
import json
import os
import re
import secrets
import shutil
import sqlite3
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.path.append(str(Path(__file__).resolve().parent))   # python3 -I leaves this file's own folder out
from gvr_desk import Desk  # noqa: E402
from gvr_mods import GITHUB, Mods, Stats  # noqa: E402
from gvr_rules import Rules  # noqa: E402

RATE_WINDOW = 3600
RATE_MAX = {'works': 30, 'report': 10, 'showcase': 20, 'evidence': 30, 'submit': 20, 'link': 20}   # per client per hour
KEY = re.compile(r'(steam|ps4|ps5|vive|meta|quest|mod|pc):[\w.-]{1,80}')   # the catalog's keys; pc: a game the player added by name
CONSOLE = re.compile(r'[0-9a-f]{32}')
LOG_NAME = re.compile(r'[\w.-]{1,40}')
MOD_ID = re.compile(r'[a-z0-9][a-z0-9-]{1,60}')   # a community mod's id (gvr_mods.py)
FIRMWARE = re.compile(r'\d{1,2}\.\d{2}')
MOD_LOG = re.compile(r'mod(-\w{1,20})?\.log')    # the log a mod writes itself: its maker's, when the player says so
MAX_BODY = 3 * 1024 * 1024
# Evidence (user 11-24: "each report needs manual input before sending of the exact issue ... a screenshot"):
# what the player wrote is required from the app that asks for it, and screenshots or a clip of the game go
# with the report, from the console that sent it and soon after.
NOTE_MIN = 10                     # letters at least, in note.txt
NOTE_FROM = (1, 0, 12)            # the app that asks for them (older apps' reports are taken as they were)
SHOTS_MAX = 4
SHOT_BYTES = 768 * 1024           # a JPEG gv-tool makes (shot: 1600 wide, under 700 KB)
EVIDENCE_WINDOW = 2 * 3600
MAX_LOG = 1024 * 1024
LOGS_BUDGET = 300 * 1024 * 1024   # the server's disk is small

PROBLEMS = {
    'start': 'Doesn’t start, or goes back to Home',
    'black': 'Nothing in the headset',
    'picture': 'Wrong picture in the headset',
    'controls': 'Controllers don’t work',
    'crash': 'Crashes or freezes while playing',
    'tweak': 'Plays, but needs a tweak',
    'install': 'The install stopped',
}
# The log each kind of game writes and what proves it is that game's run.
PC = ('openvr', 'openxr', 'uevr', 'refw', 'realvr', 'mod', 'quest', 'other')
NEEDS = {kind: ('session.log', 'tile entry:') for kind in PC}
NEEDS['psvr'] = ('agent.log', 'PS VR game:')
TYPE_NAMES = {'psvr': 'PS4 · PS VR', 'ps5vr': 'PS5 · PS VR2', 'openvr': 'PC · SteamVR', 'openxr': 'PC · OpenXR',
              'uevr': 'PC · UEVR', 'refw': 'PC · REFramework', 'realvr': 'PC · R.E.A.L. VR', 'mod': 'PC · VR mod',
              'quest': 'Quest', 'other': 'PC'}
# An "other" game's kind, from why the catalog holds it back (the app's band, theme.js OTHER_BAND)
OTHER_NAMES = {'libovr': 'PC · Meta', 'viveport': 'PC · Viveport', 'mod': 'PC · VR mod'}
# The app's statuses for a game no player has sent anything on (theme.js STATUS and WHY). Works is
# Community tested, as the app's list of them is called.
STATUS_PILLS = {'works': '<span class="pill ok">Community tested</span>', 'untested': '<span class="pill un">Not tried yet</span>',
                'fails': '<span class="pill bad">Doesn’t work</span>', 'parked': '<span class="pill wait">On hold</span>'}
WHY = {'libovr': 'Uses the Oculus SDK only', 'quest': 'Quest game, needs the Quest emulator',
       'viveport': 'Viveport game, add your own copy', 'mod': 'Uses a community mod Ghost VR doesn’t install',
       'noid': 'Not in the PlayStation title list'}

SHOWCASE_MAX = 600 * 1024 * 1024
SHOWCASE_SECONDS = 15 * 60
SHOWCASE_BUDGET = 4 * 1024 ** 3   # clips on disk, waiting or posted (DISK_FLOOR may stop them sooner)
SHOWCASE_PER_DAY = 6              # per console
SHOWCASE_CHUNK = 8 * 1024 * 1024     # the most a part may hold (apps that started with 8 MB parts resume with them)
SHOWCASE_PART = 2 * 1024 * 1024      # what a new upload is told: a slow uplink loses less when a part breaks
SHOWCASE_STALE = 24 * 3600        # an upload that stops for this long is dropped
SHOWCASE_TYPES = set(NEEDS)
SITE = 'https://theghostonline.dev'
REPO = 'https://github.com/theghostonline1/Ghost-VR'   # the code, the releases and the recipe files
MANUAL = 'https://theghostonline1.github.io/Ghost-VR/'
OWNER = 'theghostonline'   # the one Forgejo account that reads report logs and hidden reports
TITLE = re.compile(r'(CUSA|PPSA|FAKE)\d{5}')       # PS4, PS5 and Ghost VR's PC tiles
CLIP = re.compile(r'\d{8}_\d{6}_\d{8}\.(webm|mp4)')   # as the PS5 names a clip
SHOW_ID = re.compile(r'[0-9a-f]{16}')
MAGIC = {'webm': (0, b'\x1a\x45\xdf\xa3'), 'mp4': (4, b'ftyp')}
# What Discord plays in a post: it shows no player for a big file (32 MB played, 98 MB didn't) and phones
# can't play the PS5's HDR10 VP9, so every clip gets a 720p30 H.264 SDR preview of at most this size,
# cut to its first few minutes when the clip is long (the server's one core decodes at about 2x real time).
PREVIEW_BYTES = 36 * 1024 * 1024
PREVIEW_SECONDS = 180
PREVIEW_KBPS = 3500
HIDDEN = '\u2800'   # a masked link's text: Discord shows the video and not the link
EBOOT_MAX = 512 * 1024 * 1024      # TGOVR keeps none bigger
EBOOTS_BUDGET = 1536 * 1024 ** 2   # beside the showcase's 4 GB (DISK_FLOOR may stop them sooner)
EBOOT_STALE = 7 * 24 * 3600        # a part-sent eboot nobody carries on with
# The free space clips and eboots never take. The disk is shared with Forgejo, whose releases keep growing,
# so the budgets above can't promise room: a full disk takes the whole site down (Forgejo's SQLite can't
# write; 2026-11-10, a clip upload filled it). A new clip or eboot needs this much left after it, a part
# of one already let in needs half of it (else 503, and the app sends the part again later).
DISK_FLOOR = 2 * 1024 ** 3


def disk_free(folder):
    return shutil.disk_usage(folder).free

IPV4 = re.compile(r'\b(?!127\.0\.0\.1\b)(?:\d{1,3}\.){3}\d{1,3}\b')
EMAIL = re.compile(r'[\w.+-]+@[\w-]+\.[\w.-]+')


def scrub(text):
    return EMAIL.sub('<e-mail>', IPV4.sub('x.x.x.x', text))


class Store:
    def __init__(self, folder):
        self.folder = Path(folder)
        self.logs = self.folder / 'logs'
        self.logs.mkdir(parents=True, exist_ok=True)
        self.db = sqlite3.connect(self.folder / 'compat.db', check_same_thread=False)
        self.lock = threading.Lock()
        with self.lock:
            self.db.execute('CREATE TABLE IF NOT EXISTS works (key TEXT, console TEXT, added INTEGER, '
                            'PRIMARY KEY (key, console))')
            self.db.execute('CREATE TABLE IF NOT EXISTS names (key TEXT PRIMARY KEY, name TEXT, type TEXT)')
            self.db.execute('CREATE TABLE IF NOT EXISTS reports (id INTEGER PRIMARY KEY, key TEXT, name TEXT, type TEXT, '
                            'problem TEXT, app TEXT, console TEXT, added INTEGER, logs TEXT)')
            columns = [row[1] for row in self.db.execute('PRAGMA table_info(reports)')]
            if 'fixes' not in columns:
                self.db.execute('ALTER TABLE reports ADD COLUMN fixes TEXT')
            if 'fixed_in' not in columns:
                self.db.execute('ALTER TABLE reports ADD COLUMN fixed_in TEXT')
            if 'hidden' not in columns:
                self.db.execute('ALTER TABLE reports ADD COLUMN hidden INTEGER DEFAULT 0')
            if 'waiting' not in columns:   # the release whose logs would answer it (we asked for a new report)
                self.db.execute('ALTER TABLE reports ADD COLUMN waiting TEXT')
            if 'ask' not in columns:   # what the player is asked to do before that new report
                self.db.execute('ALTER TABLE reports ADD COLUMN ask TEXT')
            if 'blocked' not in columns:   # why Ghost VR can't fix it (outside what it changes)
                self.db.execute('ALTER TABLE reports ADD COLUMN blocked TEXT')
            if 'evidence' not in columns:   # what the player sent besides the logs: shot-1.jpg, ..., clip.webm
                self.db.execute('ALTER TABLE reports ADD COLUMN evidence TEXT')
            for name in ('mod', 'fw'):   # the community mod it was played with, and the console's firmware (1.1 on)
                if name not in columns:
                    self.db.execute(f'ALTER TABLE reports ADD COLUMN {name} TEXT')
            # A Works for a game played with a community mod counts for the mod too, by firmware
            self.db.execute('CREATE TABLE IF NOT EXISTS mod_works (mod TEXT, console TEXT, fw TEXT, added INTEGER, PRIMARY KEY (mod, console))')
            if 'app' not in [row[1] for row in self.db.execute('PRAGMA table_info(works)')]:
                # the app version a Works came from (1.0.10 on; '' before): it confirms fixes up to that version
                self.db.execute("ALTER TABLE works ADD COLUMN app TEXT DEFAULT ''")
            self.db.execute('CREATE TABLE IF NOT EXISTS showcase (id TEXT PRIMARY KEY, token TEXT, console TEXT, '
                            'key TEXT, name TEXT, type TEXT, title TEXT, clip TEXT, bytes INTEGER, seconds REAL, '
                            'app TEXT, added INTEGER, state TEXT, review_msg TEXT, public_msg TEXT, report INTEGER)')
            if 'report' not in [row[1] for row in self.db.execute('PRAGMA table_info(showcase)')]:
                # a clip sent as a report's evidence (private: never reviewed or posted)
                self.db.execute('ALTER TABLE showcase ADD COLUMN report INTEGER')
            self.db.commit()

    def add_works(self, key, console, name, kind, app=''):
        """A console's Works for a game. Pressed again (the app's "did it work?" after a fix), its time and app
        version move on: that is what confirms a fix (report_states). True only for a new console."""
        with self.lock:
            hashed = _hash(console)
            new = self.db.execute('SELECT 1 FROM works WHERE key = ? AND console = ?', (key, hashed)).fetchone() is None
            self.db.execute('INSERT INTO works (key, console, added, app) VALUES (?, ?, ?, ?) ON CONFLICT(key, console) '
                            'DO UPDATE SET added = excluded.added, app = excluded.app',
                            (key, hashed, int(time.time()), app))
            if name:
                self.db.execute('INSERT OR REPLACE INTO names VALUES (?, ?, ?)', (key, name, kind))
            self.db.commit()
            return new

    def add_mod_works(self, mod, console, fw):
        with self.lock:
            self.db.execute('INSERT OR REPLACE INTO mod_works VALUES (?, ?, ?, ?)', (mod, _hash(console), fw, int(time.time())))
            self.db.commit()

    def mod_works(self):
        """The consoles a mod works on: id -> [their hashes]"""
        with self.lock:
            out = {}
            for mod, console in self.db.execute('SELECT mod, console FROM mod_works'):
                out.setdefault(mod, []).append(console)
            return out

    def mod_results(self):
        """What players say of each mod, by firmware: id -> [{fw, works, fails}]. A console's newest word counts, once."""
        with self.lock:
            said = {(mod, console): (added, fw or '', True) for mod, console, fw, added in self.db.execute('SELECT mod, console, fw, added FROM mod_works')}
            for mod, console, fw, added in self.db.execute("SELECT mod, console, fw, added FROM reports WHERE mod != '' AND NOT hidden AND fixed_in IS NULL"):
                for mid in mod.split(','):
                    if added > said.get((mid, console), (0,))[0]:
                        said[(mid, console)] = (added, fw or '', False)
        out = {}
        for (mod, _), (_, fw, good) in said.items():
            if fw:
                row = out.setdefault(mod, {}).setdefault(fw, {'fw': fw, 'works': 0, 'fails': 0})
                row['works' if good else 'fails'] += 1
        return {mod: sorted(rows.values(), key=lambda row: [int(n) for n in row['fw'].split('.')], reverse=True) for mod, rows in out.items()}

    def presses(self):
        """Every Works press: key -> [(when, app version)]"""
        with self.lock:
            out = {}
            for key, added, app in self.db.execute('SELECT key, added, app FROM works'):
                out.setdefault(key, []).append((added, app or ''))
            return out

    def names(self):
        with self.lock:
            return {key: (name, kind) for key, name, kind in self.db.execute('SELECT key, name, type FROM names')}

    def works(self):
        with self.lock:
            return dict(self.db.execute('SELECT key, COUNT(*) FROM works GROUP BY key ORDER BY key').fetchall())

    def logs_size(self):
        return sum(path.stat().st_size for path in self.logs.iterdir())

    def add_report(self, report, logs):
        with self.lock:
            cur = self.db.execute('INSERT INTO reports (key, name, type, problem, app, console, added, logs, fixes, mod, fw) '
                                  'VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)',
                                  (report['key'], report['name'], report['type'], report['problem'], report['app'],
                                   _hash(report['console']), int(time.time()), ','.join(sorted(logs)), report['fixes'], report['mod'], report['fw']))
            self.db.commit()
            rid = cur.lastrowid
        (self.logs / f'{rid}.json.gz').write_bytes(gzip.compress(json.dumps(logs).encode(), 6))
        return rid

    def reports(self, hidden=False):
        """Every report, newest first; hidden ones (taken off the public list) only when asked for."""
        with self.lock:
            rows = self.db.execute('SELECT id, key, name, type, problem, app, added, logs, fixes, fixed_in, hidden, waiting, '
                                   'ask, blocked, evidence '
                                   'FROM reports ' + ('' if hidden else 'WHERE NOT hidden ') +
                                   'ORDER BY id DESC').fetchall()
        out = []
        for r in rows:
            report = {'id': r[0], 'key': r[1], 'name': r[2], 'type': r[3], 'problem': r[4], 'app': r[5], 'added': r[6],
                      'logs': r[7].split(',') if r[7] else [], 'fixes': r[8] or '', 'fixed_in': r[9] or '',
                      'waiting': r[11] or '', 'ask': r[12] or '', 'blocked': r[13] or '',
                      'evidence': r[14].split(',') if r[14] else []}
            if r[10]:
                report['hidden'] = True
            out.append(report)
        return out

    def remove_report(self, rid, console):
        """The sender takes its report down: only the console that sent it (by its hash). Returns True if it went."""
        with self.lock:
            cur = self.db.execute('DELETE FROM reports WHERE id = ? AND console = ?', (rid, _hash(console)))
            self.db.commit()
            gone = cur.rowcount == 1
        if gone:
            for path in [self.logs / f'{rid}.json.gz'] + [self.shot_path(rid, n) for n in range(1, SHOTS_MAX + 1)]:
                try:
                    path.unlink()
                except OSError:
                    pass
        return gone

    def report_row(self, rid):
        """{id, console (its hash), added, evidence} of a report, or None."""
        with self.lock:
            r = self.db.execute('SELECT id, console, added, evidence FROM reports WHERE id = ?', (rid,)).fetchone()
        return {'id': r[0], 'console': r[1], 'added': r[2], 'evidence': r[3].split(',') if r[3] else []} if r else None

    def add_evidence(self, rid, name):
        with self.lock:
            r = self.db.execute('SELECT evidence FROM reports WHERE id = ?', (rid,)).fetchone()
            if r is None:
                return
            names = r[0].split(',') if r[0] else []
            if name not in names:
                self.db.execute('UPDATE reports SET evidence = ? WHERE id = ?', (','.join(names + [name]), rid))
                self.db.commit()

    def shot_path(self, rid, n):
        return self.logs / f'{rid}.shot-{n}.jpg'

    def add_shot(self, rid, console, data):
        """A screenshot the sender picked: (its name, None) or (None, why not)."""
        r = self.report_row(rid)
        if not r or r['console'] != _hash(console):
            return None, 'no such report from this console'
        if r['added'] < time.time() - EVIDENCE_WINDOW:
            return None, 'that report is too old to add to'
        shots = [n for n in r['evidence'] if n.startswith('shot-')]
        if len(shots) >= SHOTS_MAX:
            return None, f'up to {SHOTS_MAX} screenshots a report'
        if not 0 < len(data) <= SHOT_BYTES or data[:3] != b'\xff\xd8\xff':
            return None, 'that isn’t a screenshot gv-tool made'
        name = f'shot-{len(shots) + 1}.jpg'
        self.shot_path(rid, len(shots) + 1).write_bytes(data)
        self.add_evidence(rid, name)
        return name, None

    def hide(self, ids, hidden=True):
        with self.lock:
            cur = self.db.executemany('UPDATE reports SET hidden = ? WHERE id = ?', [(int(hidden), i) for i in ids])
            self.db.commit()
            return cur.rowcount

    def mark_fixed(self, version, ids):
        """Marks reports as fixed by a release ('' clears it). Returns how many there were."""
        with self.lock:
            cur = self.db.executemany('UPDATE reports SET fixed_in = ? WHERE id = ?', [(version or None, i) for i in ids])
            self.db.commit()
            return cur.rowcount

    def mark_waiting(self, version, ids, ask=''):
        """Marks reports as waiting for a new report from a release that logs what they didn't show ('' clears it),
        with what the player is asked to do first (ask, may be empty). Returns how many there were."""
        with self.lock:
            cur = self.db.executemany('UPDATE reports SET waiting = ?, ask = ? WHERE id = ?',
                                      [(version or None, (ask or None) if version else None, i) for i in ids])
            self.db.commit()
            return cur.rowcount

    def mark_blocked(self, why, ids):
        """Marks reports as something Ghost VR can't fix, with why ('' clears it). Returns how many there were."""
        with self.lock:
            cur = self.db.executemany('UPDATE reports SET blocked = ? WHERE id = ?', [(why or None, i) for i in ids])
            self.db.commit()
            return cur.rowcount

    def works_by(self, key):
        with self.lock:
            return [row[0] for row in self.db.execute('SELECT console FROM works WHERE key = ?', (key,))]

    def takeback(self, key, console=''):
        """Removes a game's Works, or one console's (a prefix of its hash). Returns how many went."""
        with self.lock:
            cur = self.db.execute('DELETE FROM works WHERE key = ? AND console LIKE ?', (key, console + '%'))
            self.db.commit()
            return cur.rowcount

    def log(self, rid, name):
        path = self.logs / f'{rid}.json.gz'
        if not path.exists():
            return None
        return json.loads(gzip.decompress(path.read_bytes())).get(name)


class Admin:
    """Whether a request comes from OWNER's Forgejo account and no other: Forgejo is asked with the request's
    own session cookie (/user/settings carries the signed-in name) or API token (/api/v1/user login)."""
    def __init__(self, host='127.0.0.1', port=3000, ttl=120):
        self.host, self.port, self.ttl = host, port, ttl
        self.cache, self.lock = {}, threading.Lock()

    def _ask(self, path, headers):
        conn = http.client.HTTPConnection(self.host, self.port, timeout=4)   # never follows a redirect
        try:
            conn.request('GET', path, headers={**headers, 'Host': 'theghostonline.dev', 'User-Agent': 'gvr-compat'})
            res = conn.getresponse()
            return res.status, res.read(64 * 1024)
        finally:
            conn.close()

    def check(self, headers):
        auth, cookie = headers.get('Authorization') or '', headers.get('Cookie') or ''
        if auth.lower().startswith('token '):
            kind, cred = 'token', auth
        elif cookie:
            kind, cred = 'cookie', cookie
        else:
            return False
        key = hashlib.sha256(f'{kind}\0{cred}'.encode()).hexdigest()
        now = time.time()
        with self.lock:
            hit = self.cache.get(key)
            if hit and hit[0] > now:
                return hit[1]
        try:
            if kind == 'token':
                status, body = self._ask('/api/v1/user', {'Authorization': cred})
                ok = status == 200 and json.loads(body).get('login') == OWNER
            else:
                status, body = self._ask('/user/settings', {'Cookie': cred})   # 303 to the login page when signed out
                m = re.search(rb'<input name="name" value="([^"]*)"', body) if status == 200 else None
                ok = bool(m) and m.group(1).decode() == OWNER
        except (OSError, http.client.HTTPException, ValueError):
            return False   # not cached: Forgejo was down, ask again next time
        with self.lock:
            if len(self.cache) > 256:
                self.cache = {k: v for k, v in self.cache.items() if v[0] > now}
            self.cache[key] = (now + self.ttl, ok)
        return ok


def _hash(console):
    return hashlib.sha256(console.encode()).hexdigest()


class Limits:
    """Per-client counts, kept in memory only."""
    def __init__(self):
        self.lock = threading.Lock()
        self.hits = {}

    def allow(self, client, kind):
        now = time.time()
        with self.lock:
            if len(self.hits) > 50000:
                self.hits = {k: v for k, v in self.hits.items() if v and v[-1] > now - RATE_WINDOW}
            recent = [t for t in self.hits.get((client, kind), []) if t > now - RATE_WINDOW]
            if len(recent) >= RATE_MAX[kind]:
                self.hits[(client, kind)] = recent
                return False
            recent.append(now)
            self.hits[(client, kind)] = recent
            return True


def mod_ids(text):
    """The community mods a game was played with, from "vivr,fix-gta-vi-1": the mod itself, and a shared fix on top."""
    return [mid for mid in dict.fromkeys(text.split(',')) if MOD_ID.fullmatch(mid)][:3] if isinstance(text, str) else []


def check_report(body):
    """The report as stored, or the reason it is refused."""
    if not isinstance(body, dict):
        return None, 'not a report'
    key, kind, problem = body.get('key', ''), body.get('type', ''), body.get('problem', '')
    if not isinstance(key, str) or not KEY.fullmatch(key):
        return None, 'unknown game'
    if not isinstance(body.get('console'), str) or not CONSOLE.fullmatch(body['console']):
        return None, 'console required'
    mod = ','.join(mod_ids(body.get('mod')))
    modded = kind == 'ps5vr' and mod   # a PS5 game plays by itself: there's only a report when a mod runs in it
    if kind not in NEEDS and not modded:
        return None, 'Ghost VR doesn’t take reports for this kind of game'
    if problem not in PROBLEMS:
        return None, 'pick what went wrong'
    logs = body.get('logs')
    if not isinstance(logs, dict) or not logs:
        return None, 'a report needs the logs of the run'
    clean = {}
    for name, text in logs.items():
        if not isinstance(name, str) or not LOG_NAME.fullmatch(name) or not isinstance(text, str):
            return None, 'bad log'
        clean[name] = scrub(text[-MAX_LOG:])
    app = str(body.get('app', ''))[:20]
    version = tuple(int(x) for x in re.findall(r'\d+', app)[:3]) if re.fullmatch(r'\d+\.\d+\.\d+', app) else ()
    if version >= NOTE_FROM and len(re.sub(r'\W', '', clean.get('note.txt', ''))) < NOTE_MIN:
        return None, 'say what happened, in your own words'
    # A stopped install has no run yet: the app's log line for that job is the proof.
    need, proof = ('app.log', f' {key}: ') if problem == 'install' else ('mod.log', '\n') if modded else NEEDS[kind]
    if proof not in clean.get(need, ''):
        return None, f'the report needs {need} from a run of this game'
    name = str(body.get('name', ''))[:120]
    app = str(body.get('app', ''))[:20]
    fixes = str(body.get('fixes', ''))[:40]
    fw = str(body.get('fw', ''))
    return {'key': key, 'name': name, 'type': kind, 'problem': problem, 'console': body['console'], 'app': app,
            'fixes': fixes, 'mod': mod, 'fw': fw if FIRMWARE.fullmatch(fw) else '', 'share': body.get('share') is True}, clean


FIX_FILES = ('gamedata', 'modrecipes', 'uevrpacks', 'payloadmods', 'titlemods', 'diskmods', 'nexusapp', 'nexusgames', 'nexusrecipes')
NEW_FILES = ('diskmods', 'nexusapp', 'nexusgames', 'nexusrecipes')   # not on main until the app that reads them is: none is fine
PAGE_FILES = ('modabout', 'uevrcredits', 'apps')   # what the mod pages say about the app's own mods (gvr_mods.py); not in fixes.json
FIX_PATH = 'app/ghost-vr/src/data'
FIX_EVERY = 300
# The page's game art, as the app finds it (app/ghost-vr/src/art.js), from its catalog on the same commit.
CATALOG_PATH = 'app/ghost-vr/src/catalog/catalog.json'
SONY = 'https://gs2-sec.ww.prod.dl.playstation.net/gs2-sec/appkgo/prod/'
STEAM = 'https://shared.steamstatic.com/store_item_assets/steam/apps/'
STEAM_API = 'https://api.steampowered.com/IStoreBrowseService/GetItems/v1/'
PS_STORE = 'https://image.api.playstation.com/vulcan/'
VIVE = 'https://www.viveport.com/media/catalog/product/cache/dd44ab9591c40efc99bce320df9a7888/'
OCULUSDB = 'oculusdb.rui2015.me/cdn/images/'
VRDB = 'static2.vrdb.app/images/'
RESIZE = 'https://wsrv.nl/?'
# Each kind's colour, as the app and the Discord feed show it (app/ghost-vr/src/theme.js).
TYPE_COLOURS = {'psvr': '#3d7dff', 'ps5vr': '#ffffff', 'openvr': '#2bd46b', 'openxr': '#18c6d0', 'uevr': '#ff8a1f',
                'refw': '#f04848', 'realvr': '#f0479a', 'mod': '#c6e03a', 'quest': '#a77bff', 'other': '#f5b82e'}
# Steam's own names for a game's pictures (its store API), asked for every Steam game in the catalog and
# again after a month, a few batches a pass: the catalog's guess of a capsule's name goes stale when a
# game's art changes, and newer games' heroes have hashed names.
STEAM_ART_AGE = 30 * 86400
STEAM_ASK_MAX = 1000
# Each picture is fetched once to see it is there, and again after a month; a few hundred a pass. A host's
# "not there" answers: a gone picture is passed over (S3-like hosts say 403 for one they don't have).
CHECK_AGE = 30 * 86400
CHECK_MAX = 600
GONE = (403, 404, 410)
# A picture's address in the games list, shortened by its store's prefix (the page's script puts it back)
SHORT = (('s', STEAM), ('p', PS_STORE), ('g', SONY), ('v', VIVE), ('o', 'https://' + OCULUSDB), ('q', 'https://' + VRDB))


def version(text):
    """'0.9.4' from an app version or a tag like v0.9.4-beta, as numbers; None when there is none."""
    m = re.search(r'(\d+)\.(\d+)\.(\d+)', text or '')
    return tuple(int(part) for part in m.groups()) if m else None


class Fixes:
    """The community fixes file, rebuilt from the repo's main branch every few minutes. The last good
    build is kept on disk, so GitHub being away never empties it. GitHub's API allows 60 calls an hour, so
    this reads what git, raw files and the releases feed say, which have no such limit. So are the times games' entries changed
    and the app's releases with their dates, which say which reports a fix covers."""
    def __init__(self, folder, repo, every=FIX_EVERY):
        self.path = Path(folder) / 'fixes.json'
        self.changes_path = Path(folder) / 'fix-changes.json'
        self.releases_path = Path(folder) / 'releases.json'
        self.repo = repo.rstrip('/')
        self.every = every
        self.lock = threading.Lock()
        self.extra_path = Path(folder) / 'mod-about.json'
        self.data = self._load(self.path, {'schema': 1, 'version': '', **{name: {} for name in FIX_FILES}})
        self.about = self._load(self.extra_path, {})        # PAGE_FILES, from the same commit
        self.changes = self._load(self.changes_path, {})    # key -> when its entry last changed
        self.release_dates = self._load(self.releases_path, {})   # '0.9.4' -> when it was published

    @staticmethod
    def _load(path, empty):
        try:
            return json.loads(path.read_text())
        except (OSError, ValueError):
            return empty

    @staticmethod
    def _save(path, data):
        tmp = path.with_suffix('.tmp')
        tmp.write_text(json.dumps(data, separators=(',', ':')))
        tmp.replace(path)

    def get(self):
        with self.lock:
            return self.data

    def extra(self):
        with self.lock:
            return self.about

    def changed(self):
        with self.lock:
            return dict(self.changes)

    def releases(self):
        with self.lock:
            return dict(self.release_dates)

    def _read(self, url, limit=8 * 1024 * 1024):
        with urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'gvr-compat'}), timeout=30) as response:
            return response.read(limit)

    def _fetch(self, url, limit=8 * 1024 * 1024):
        return json.loads(self._read(url, limit))

    def raw(self, commit, path):
        """Where a file of one commit is read."""
        if self.repo.startswith('https://github.com/'):
            return f'https://raw.githubusercontent.com/{self.repo[19:]}/{commit}/{path}'
        return f'{self.repo}/raw/{commit}/{path}'

    def head(self):
        """The commit main is at, as git asks for it."""
        refs = self._read(f'{self.repo}/info/refs?service=git-upload-pack')
        found = re.search(rb'([0-9a-f]{40}) refs/heads/main\n', refs)
        if not found:
            raise ValueError('main was not in the list of branches')
        return found[1].decode()

    def refresh(self):
        sha = self.head()
        old = self.get()
        if sha == old.get('commit') and all(name in old for name in FIX_FILES) and all(name in self.about for name in PAGE_FILES):
            return False
        built = {'schema': 1, 'version': sha[:12], 'commit': sha}
        for name in FIX_FILES:
            try:
                data = self._fetch(self.raw(sha, f'{FIX_PATH}/{name}.json'))
            except urllib.error.HTTPError as error:
                if error.code != 404 or name not in NEW_FILES:
                    raise
                data = {}
            if not isinstance(data, dict):
                raise ValueError(f'{name}.json is not an object')
            built[name] = data
        about = {}
        for name in PAGE_FILES:
            try:
                about[name] = self._fetch(self.raw(sha, f'{FIX_PATH}/{name}.json'))
            except (OSError, ValueError):   # not in this commit: the pages say less
                about[name] = {}
        changes = self.changed()
        if old.get('commit'):   # the first build is where the record starts, not a change
            now = int(time.time())
            for name in FIX_FILES:
                if name not in old:   # a file this server didn't serve before: its entries are where the record starts
                    continue
                before, after = old[name], built[name]
                changes.update({key: now for key in before.keys() | after.keys() if before.get(key) != after.get(key)})
        self._save(self.path, built)
        self._save(self.changes_path, changes)
        self._save(self.extra_path, about)
        with self.lock:
            self.data, self.changes, self.about = built, changes, about
        print(f'fixes {sha[:12]}', flush=True)
        return True

    def refresh_releases(self):
        # The feed has the newest ten and a date that moves when a release is edited: the first date seen stays.
        dates = self.releases()
        for entry in re.findall(r'<entry>.*?</entry>', self._read(f'{self.repo}/releases.atom').decode(), re.S):
            tag = re.search(r'/releases/tag/([^"/]+)"', entry)
            at = re.search(r'<updated>([^<]+)</updated>', entry)
            number = version(urllib.parse.unquote(tag[1])) if tag and at else None
            if number:
                stamp = datetime.fromisoformat(at[1].replace('Z', '+00:00')).timestamp()
                dates.setdefault('.'.join(map(str, number)), int(stamp))
        if dates != self.releases():
            self._save(self.releases_path, dates)
            with self.lock:
                self.release_dates = dates

    def run(self):
        while True:
            for step in (self.refresh, self.refresh_releases):
                try:
                    step()
                except Exception as error:   # keep the last good build; say why once per try
                    print(f'fixes: {error}', flush=True)
            time.sleep(self.every)


def norm(name):
    return re.sub(r'[^a-z0-9]', '', (name or '').lower())


def sized(url, width):
    """A picture at the width the page shows it. The PlayStation Store sizes its own; the rest come through
    wsrv.nl as WebP, since Sony's title PNGs are megabytes and Steam's heroes 3840 wide."""
    if url.startswith(PS_STORE):
        return f'{url}?w={width}&thumb=false'
    return f'{RESIZE}url={urllib.parse.quote(url.split("://", 1)[-1], safe="/:")}&w={width}&output=webp&q=80'


class Art:
    """Each game's pictures for the page, found as the app finds them (app/ghost-vr/src/art.js): a cover and
    a wide picture, from the app's catalog at the commit the fixes come from. A game added by name takes
    the art of a catalog game with the same name. A Steam game's pictures come by the names Steam's store
    API gives (asked for in batches and kept), since a capsule's name changes when its art does and newer
    games' heroes have hashed names. gvr_art.json, beside this file, has the art found by hand for games the
    catalog has none or the wrong art for (tools/gvr_art_audit.py). Every picture is fetched once (and again
    after a month) to see it is there: a gone one is passed over for the game's next one, or its initials.
    The catalog's every game is kept too, for the page's list of all of them. The last good copies are kept
    on disk, so a restart shows the art at once."""
    BATCH = 50
    sized = staticmethod(sized)

    def __init__(self, folder, repo, fixes, steam_api=STEAM_API, every=FIX_EVERY, by_hand=None, check=True):
        self.path = Path(folder) / 'art.json'
        self.steam_path = Path(folder) / 'steam-art.json'
        self.checked_path = Path(folder) / 'art-checked.json'
        self.repo, self.fixes, self.steam_api, self.every, self.check = repo.rstrip('/'), fixes, steam_api, every, check
        self.lock = threading.Lock()
        saved = Fixes._load(self.path, {})
        self.commit = saved.get('commit', '') if 'titles' in saved else ''   # a copy from before the titles: built again
        self.titles = saved.get('titles', {})  # a PS4 or PS5 title id -> its game's key
        self.games = saved.get('games', {})    # key -> [type, art, steam id, viveport sku, Meta or Quest id]
        self.names = saved.get('names', {})    # name without spaces or marks -> the key of a game with art
        self.list = saved.get('list', [])      # every game the app lists: [key, name, type, status, popularity, why held]
        self.steam = Fixes._load(self.steam_path, {})   # Steam app id -> [capsule, hero, header, when asked] ('' none)
        self.checked = Fixes._load(self.checked_path, {})   # picture URL -> [HTTP status, when fetched]
        by_hand = Path(by_hand) if by_hand else Path(__file__).with_name('gvr_art.json')
        self.by_hand = Fixes._load(by_hand, {}).get('games', {})   # key -> [cover, shape, wide] ('' none)
        # when Steam's answers or a check last changed what the page shows (the games list's version)
        self.changed = max([v[3] for v in self.steam.values()] + [v[1] for v in self.checked.values()], default=0)
        self.listed = (None, b'')   # (what it was built from, the games list as JSON)

    def refresh(self):
        commit = self.fixes.get().get('commit')
        if not commit or commit == self.commit:
            return False
        data = self.fixes._fetch(self.fixes.raw(commit, CATALOG_PATH), 16 * 1024 * 1024)
        games, names, listed, titles = {}, {}, [], {}
        for entry in data['games']:
            for game in [entry] + entry.get('v', []):   # the entry is its best version: its name wins
                ids = game.get('i') or {}
                art = game.get('a') or ''
                games[game['k']] = [game.get('t', ''), art, ids.get('steam') or 0, ids.get('vive') or '',
                                    ids.get('meta') or ids.get('quest') or '']
                titles.update((title, game['k']) for title in [*(ids.get('ps5') or []), *(ids.get('ps4') or [])])
                if art and art != '-':
                    names.setdefault(norm(game.get('n')), game['k'])
                listed.append([game['k'], game.get('n') or game['k'], game.get('t', ''), game.get('s') or 'untested',
                               game.get('p') or 0, game.get('w') or ''])
        Fixes._save(self.path, {'commit': commit, 'games': games, 'names': names, 'list': listed, 'titles': titles})
        with self.lock:
            self.commit, self.games, self.names, self.list, self.titles = commit, games, names, listed, titles
        print(f'art {commit[:12]}: {len(games)} games', flush=True)
        return True

    def find(self, key, name=''):
        """The catalog's entry with the pictures for a game (following '=<key>', a better version's art)."""
        with self.lock:
            game = self.games.get(key)
            if game is None and name:
                game = self.games.get(self.names.get(norm(name), ''))
            for _ in range(3):
                if game and game[1].startswith('='):
                    game = self.games.get(game[1][1:])
        return game

    def steam_wanted(self, first=(), now=None):
        """Steam app ids to ask about: the catalog's games Steam hasn't been asked about, or not for a month,
        the games players sent something on (`first`, keys and names) before the rest."""
        now = now or time.time()
        with self.lock:
            stale = lambda appid: now - (self.steam.get(str(appid)) or [0, 0, 0, 0])[3] > STEAM_ART_AGE
            every = {int(game[2]) for game in self.games.values() if game[2]}
        players = set()
        for key, name in first:
            game = self.find(key, name)
            if game and game[2]:
                players.add(int(game[2]))
        return [appid for appid in sorted(players) + sorted(every - players) if stale(appid)][:STEAM_ASK_MAX]

    def ask_steam(self, appids):
        for start in range(0, len(appids), self.BATCH):
            batch = appids[start:start + self.BATCH]
            query = {'ids': [{'appid': appid} for appid in batch], 'data_request': {'include_assets': True},
                     'context': {'language': 'english', 'country_code': 'US', 'steam_realm': 1}}
            items = self.fixes._fetch(f'{self.steam_api}?input_json={urllib.parse.quote(json.dumps(query))}')
            now = int(time.time())
            found = {str(appid): ['', '', '', now] for appid in batch}   # a game Steam doesn't know: the catalog's art
            for item in items.get('response', {}).get('store_items', []):
                if item.get('appid') in batch and item.get('success', 1) == 1:
                    assets = item.get('assets') or {}
                    found[str(item['appid'])] = [assets.get('library_capsule') or '', assets.get('library_hero') or '',
                                                 assets.get('header') or '', now]
            with self.lock:
                if any(self.steam.get(appid, [None])[:3] != names[:3] for appid, names in found.items()):
                    self.changed = now
                self.steam.update(found)
                Fixes._save(self.steam_path, self.steam)

    @staticmethod
    def fetch_status(url):
        """A picture's HTTP status from its first bytes, or None when its host didn't answer (asked again later)."""
        request = urllib.request.Request(url, headers={'Range': 'bytes=0-1023', 'User-Agent': 'Mozilla/5.0 (gvr-compat)'})
        try:
            with urllib.request.urlopen(request, timeout=20) as response:
                response.read(1024)
                return 200
        except urllib.error.HTTPError as error:
            return error.code
        except (OSError, ValueError):
            return None

    def unchecked(self, now):
        """Each game's first picture of a kind (cover, wide) not fetched yet or not for a month, passing over
        the ones found gone: a next picture is only fetched once the one before it is gone."""
        with self.lock:
            rows = list(self.list)
            known = dict(self.checked)
        todo = []
        for key, name, *_ in rows:
            covers, wides = self.pictures(key, name)
            for urls in ([url for url, _ in covers], wides):
                for url in urls:
                    seen = known.get(url)
                    if not seen or now - seen[1] > CHECK_AGE:
                        todo.append(url)
                        break
                    if seen[0] not in GONE:
                        break
        return list(dict.fromkeys(todo))

    def check_pictures(self, now=None, limit=CHECK_MAX, workers=6):
        """Fetches pictures to see they are there (unchecked), at most `limit`; how many it fetched."""
        now = now or time.time()
        total = 0
        while total < limit:
            todo = self.unchecked(now)[:limit - total]
            if not todo:
                break
            with concurrent.futures.ThreadPoolExecutor(workers) as pool:
                statuses = list(pool.map(self.fetch_status, todo))
            when = int(now)
            with self.lock:
                for url, status in zip(todo, statuses):
                    if ((self.checked.get(url) or [None])[0] in GONE) != (status in GONE):
                        self.changed = when
                    # a host that didn't answer: asked again in a day
                    self.checked[url] = [status, when] if status is not None else [0, when - CHECK_AGE + 86400]
                Fixes._save(self.checked_path, self.checked)
            total += len(todo)
        return total

    def run(self, store):
        while True:
            try:
                self.refresh()
                names = store.names()
                keys = {(r['key'], r['name']) for r in store.reports(hidden=True)}
                keys |= {(key, names.get(key, ('', ''))[0]) for key in store.works()}
                self.ask_steam(self.steam_wanted(keys))
                if self.check:
                    self.check_pictures()
            except Exception as error:   # keep the last good copies; asked again next pass
                print(f'art: {error}', flush=True)
            time.sleep(self.every)

    def gone(self, url):
        return (self.checked.get(url) or [None])[0] in GONE

    def pictures(self, key, name=''):
        """A game's covers ([(URL, shape: tall, square or wide)]) and wide pictures ([URL]), best first."""
        fix = self.by_hand.get(key)
        if fix:   # found by hand: as it says ('' none)
            return ([(fix[0], fix[1] or 'tall')] if fix[0] else []), ([fix[2]] if fix[2] else [])
        game = self.find(key, name)
        if not game:
            return [], []
        kind, a, steam, vive, meta = game
        covers, wides = [], []
        if kind == 'psvr' and a and not a.startswith('~'):   # Sony's title metadata: icon0 and pic0
            covers, wides = [(f'{SONY}{a}/i/icon0.png', 'square')], [f'{SONY}{a}/i/pic0.png']
        elif kind in ('psvr', 'ps5vr'):   # the PlayStation Store's art
            front, _, back = a.lstrip('~').partition('|')
            full = lambda path: (path if path.startswith('http') else PS_STORE + path) if path else None
            if front.lstrip('#'):
                covers.append((full(front.lstrip('#')), 'square' if front.startswith('#') else 'tall'))
            if back:
                wides.append(full(back))
        elif steam:
            base = f'{STEAM}{steam}/'
            known = self.steam.get(str(steam))
            if known and known[0]:   # Steam's own names: its portrait capsule, its hero, its header
                covers.append((base + known[0], 'tall'))
            if known and known[2]:
                covers.append((base + known[2], 'wide'))
            if known and known[1]:
                wides.append(base + known[1])
            if a.startswith('!'):   # the catalog's names, for a game Steam no longer lists
                covers.append((base + a[1:], 'wide'))
            elif a and a != '-':
                covers.append((base + a, 'tall'))
            # Steam's usual names last: a game it no longer lists often still has them (each is fetched to see)
            covers += [(base + 'library_600x900.jpg', 'tall'), (base + 'header.jpg', 'wide')]
            wides.append(base + 'library_hero.jpg')
        elif a.startswith('u:'):
            covers.append((a[2:], 'square'))
        elif vive and a and a != '-':
            front, _, back = a.partition('|')
            full = lambda part: (part if part.startswith('http') else f'{VIVE}{vive[0]}/{vive[1]}/{vive}.{part}') if part else None
            if front.lstrip('#'):
                covers.append((full(front.lstrip('#')), 'square' if front.startswith('#') else 'wide'))
            if back:
                wides.append(full(back))
        elif a.startswith('q:'):
            front, _, back = a[2:].partition('|')
            if front.lstrip('#'):
                covers.append((f'https://{VRDB}{front.lstrip("#")}.webp', 'square' if front.startswith('#') else 'tall'))
            if back:
                wides.append(f'https://{VRDB}{back}.webp')
        else:
            app = a[2:] if a.startswith('o:') else meta if a == 'o' else ''
            if app:
                covers.append((f'https://{OCULUSDB}{app}', 'square'))
        return list(dict.fromkeys(covers)), list(dict.fromkeys(wides))

    def of(self, key, name=''):
        """{cover, cover_raw, shape (tall, square or wide), wide, wide_raw} as URLs, or None when there is no
        picture of the game. wide is None when it has no wide picture: the page blurs the cover."""
        covers, wides = self.pictures(key, name)
        cover, shape = next(((url, shape) for url, shape in covers if not self.gone(url)), (None, 'tall'))
        wide = next((url for url in wides if url != cover and not self.gone(url)), None)
        if not cover and not wide:
            return None
        return {'cover': cover and sized(cover, 240 if shape != 'wide' else 320), 'cover_raw': cover, 'shape': shape,
                'wide': wide and sized(wide, 720), 'wide_raw': wide}

    def entries(self):
        """key -> [name, type, status, popularity, why held], every game the app lists (each version too)."""
        with self.lock:
            return {row[0]: row[1:] for row in self.list}

    def version(self):
        with self.lock:
            return f'{self.commit[:12]}.{self.changed}'

    def listing(self):
        """Every game the app lists, with its pictures, as the page's script reads it: (version, JSON bytes).
        Each game is [key, name, type, status, popularity, why held, cover, shape, wide], the pictures' addresses
        shortened (SHORT). Built again when the catalog, Steam's answers or a picture's check change it."""
        stamp = self.version()
        with self.lock:
            if self.listed[0] == stamp:
                return stamp, self.listed[1]
            rows = list(self.list)
        games = []
        for key, name, kind, status, popular, why in rows:
            pics = self.of(key, name) or {}
            games.append([key, name, kind, status, popular, why, short(pics.get('cover_raw')), (pics.get('shape') or 't')[0],
                          short(pics.get('wide_raw'))])
        body = json.dumps({'schema': 1, 'version': stamp, 'games': games}, separators=(',', ':'), ensure_ascii=False).encode()
        with self.lock:
            self.listed = (stamp, body)
        return stamp, body


def short(url):
    """A picture's address without its store's prefix: one letter for it (SHORT), '' for no picture."""
    if not url:
        return ''
    for letter, prefix in SHORT:
        if url.startswith(prefix):
            return letter + url[len(prefix):]
    return url


class Showcase:
    """The clips: a row each in compat.db and the file in <data>/showcase. States: uploading, review (on
    disk, waiting for the owner), approved (✅, to be posted), public, removing (to be taken off Discord
    and deleted), removed; evidence: a clip sent with a report (its `report`), private, never posted."""
    FIELDS = ('id', 'token', 'console', 'key', 'name', 'type', 'title', 'clip', 'bytes', 'seconds', 'app', 'added',
              'state', 'review_msg', 'public_msg', 'report')

    def __init__(self, store, budget=SHOWCASE_BUDGET, floor=DISK_FLOOR):
        self.store = store
        self.folder = store.folder / 'showcase'
        self.folder.mkdir(exist_ok=True)
        self.budget, self.floor = budget, floor
        self.cloud = None              # a Cloud: clips' own files go there once their preview is made
        self.lock = threading.Lock()   # one writer per file at a time
        self.ffmpeg = None             # set when a Previewer runs; without one, posts link the clip itself
        self.no_preview = set()        # clips ffmpeg couldn't make a preview of

    def _rows(self, where='', args=()):
        with self.store.lock:
            rows = self.store.db.execute(f'SELECT {", ".join(self.FIELDS)} FROM showcase {where}', args).fetchall()
        return [dict(zip(self.FIELDS, row)) for row in rows]

    def get(self, sid):
        rows = self._rows('WHERE id = ?', (sid,))
        return rows[0] if rows else None

    def with_state(self, *states):
        return self._rows(f'WHERE state IN ({",".join("?" * len(states))}) ORDER BY added', states)

    def set(self, sid, **fields):
        with self.store.lock:
            self.store.db.execute(f'UPDATE showcase SET {", ".join(f"{k} = ?" for k in fields)} WHERE id = ?',
                                  (*fields.values(), sid))
            self.store.db.commit()

    def path(self, row):
        return self.folder / f'{row["id"]}.{row["clip"].rsplit(".", 1)[1]}'

    def preview_path(self, row):
        return self.folder / f'{row["id"]}.preview.mp4'

    def cloud_name(self, row):
        return f'showcase/{self.path(row).name}'

    def in_cloud(self, row):
        return bool(self.cloud) and self.cloud.has(self.cloud_name(row))

    def has_preview(self, row):
        return self.preview_path(row).exists()

    def previewed(self, row):
        """Whether the preview is made or won't be, so the clip can be posted."""
        return not self.ffmpeg or row['id'] in self.no_preview or self.has_preview(row)

    def received(self, row):
        try:
            return self.path(row).stat().st_size
        except OSError:
            return row['bytes'] if self.in_cloud(row) else 0

    def used(self):
        """Bytes of clips on this disk (the cloud's don't count)."""
        return sum(r['bytes'] for r in self._rows("WHERE state NOT IN ('removed')") if not self.in_cloud(r))

    def short(self, length):
        """Whether a part of `length` bytes would leave the disk below half its floor."""
        return disk_free(self.folder) - length < self.floor // 2

    def authorised(self, row, token):
        return row and row['state'] != 'removed' and secrets.compare_digest(row['token'], _hash(token or ''))

    def start(self, body):
        """(id, token) for a new upload, or (None, reason)."""
        if not isinstance(body, dict):
            return None, 'not a clip'
        key, kind, title, clip = (str(body.get(k, '')) for k in ('key', 'type', 'title', 'clip'))
        console = body.get('console')
        if not KEY.fullmatch(key):
            return None, 'unknown game'
        if kind not in SHOWCASE_TYPES:
            return None, 'Ghost VR doesn’t take clips for this kind of game'
        if not TITLE.fullmatch(title) or not CLIP.fullmatch(clip):
            return None, 'that isn’t a clip the PS5 recorded in a game'
        if not isinstance(console, str) or not CONSOLE.fullmatch(console):
            return None, 'console required'
        size, seconds = body.get('bytes'), body.get('seconds')
        if not isinstance(size, int) or not 0 < size <= SHOWCASE_MAX:
            return None, f'clips can be up to {SHOWCASE_MAX >> 20} MB'
        if not isinstance(seconds, (int, float)) or not 0 < seconds <= SHOWCASE_SECONDS:
            return None, f'clips can be up to {SHOWCASE_SECONDS // 60} minutes'
        report = body.get('report')
        if report is not None:   # a report's evidence: the console that sent the report, soon after, one clip
            r = self.store.report_row(report) if isinstance(report, int) else None
            if not r or r['console'] != _hash(console):
                return None, 'no such report from this console'
            if r['added'] < time.time() - EVIDENCE_WINDOW:
                return None, 'that report is too old to add to'
            if self._rows("WHERE report = ? AND state != 'removed'", (report,)):
                return None, 'this report has a clip already'
        mine = self._rows("WHERE console = ? AND state != 'removed' AND report IS NULL", (_hash(console),))
        if report is None and any(r['title'] == title and r['clip'] == clip for r in mine):
            return None, 'this clip was sent already'
        if report is None and sum(1 for r in mine if r['added'] > time.time() - 86400) >= SHOWCASE_PER_DAY:
            return None, f'{SHOWCASE_PER_DAY} clips a day per console, try again tomorrow'
        if self.used() + size > self.budget:
            return None, 'the showcase is full for now, try again later'
        coming = sum(r['bytes'] - self.received(r) for r in self.with_state('uploading'))
        free = disk_free(self.folder)
        if free - coming - size < self.floor:
            print(f'showcase: no room for {size >> 20} MB, {free >> 20} MB free on the disk', flush=True)
            return None, 'the showcase is full for now, try again later'
        sid, token = secrets.token_hex(8), secrets.token_hex(16)
        row = {'id': sid, 'token': _hash(token), 'console': _hash(console), 'key': key, 'name': str(body.get('name', ''))[:120],
               'type': kind, 'title': title, 'clip': clip, 'bytes': size, 'seconds': float(seconds),
               'app': str(body.get('app', ''))[:20], 'added': int(time.time()), 'state': 'uploading',
               'review_msg': None, 'public_msg': None, 'report': report}
        with self.store.lock:
            self.store.db.execute(f'INSERT INTO showcase VALUES ({",".join("?" * len(self.FIELDS))})',
                                  tuple(row[f] for f in self.FIELDS))
            self.store.db.commit()
        self.path(row).touch()
        return sid, token

    def write(self, row, offset, data):
        """Adds a part at `offset`; a part sent again after a lost answer is taken as already there.
        Returns (bytes received, error)."""
        with self.lock:
            have = self.received(row)
            if offset == have:
                if have + len(data) > row['bytes']:
                    return have, 'more than the clip’s size'
                with open(self.path(row), 'ab') as f:
                    f.write(data)
                    f.flush()
                    os.fsync(f.fileno())
                return have + len(data), None
            if offset + len(data) <= have:
                return have, None
            return have, f'expected the part at {have}'

    def finish(self, row):
        """Moves a complete upload to review, or says why not."""
        if row['state'] != 'uploading':
            return None
        if self.received(row) != row['bytes']:
            return f'{self.received(row)} of {row["bytes"]} bytes are here'
        at, magic = MAGIC[row['clip'].rsplit('.', 1)[1]]
        with open(self.path(row), 'rb') as f:
            head = f.read(16)
        if head[at:at + len(magic)] != magic:
            self.remove_file(row)
            self.set(row['id'], state='removed')
            return 'that file isn’t a video'
        if row.get('report'):
            self.set(row['id'], state='evidence')
            self.store.add_evidence(row['report'], f'clip.{row["clip"].rsplit(".", 1)[1]}')
            return None
        self.set(row['id'], state='review')
        return None

    def evidence_of(self, rid):
        rows = self._rows("WHERE report = ? AND state = 'evidence'", (rid,))
        return rows[0] if rows else None

    def remove_file(self, row):
        for path in (self.path(row), self.preview_path(row)):
            try:
                path.unlink()
            except FileNotFoundError:
                pass
        if self.in_cloud(row):
            self.cloud.delete(self.cloud_name(row))

    def drop_stale(self):
        for row in self.with_state('uploading'):
            if row['added'] < time.time() - SHOWCASE_STALE:
                self.remove_file(row)
                self.set(row['id'], state='removed')
                print(f'showcase {row["id"]} dropped: the upload stopped', flush=True)


class Eboots:
    """PS4 games' own programs (eboot.bin), so a report's crash or stall can be read in the game's code. TGOVR
    keeps the eboot of each game it runs; a report carries eboot.txt (title, version, bytes, sha256) and the
    file comes once, only when no copy with that SHA-256 is here: <data>/eboots/<sha256>.bin, whole and
    checked, <sha256>.part while it comes. A later report of the same build sends nothing more. The files
    are the games' code, so only the owner ever gets them back."""

    def __init__(self, store, budget=EBOOTS_BUDGET, floor=DISK_FLOOR):
        self.folder = store.folder / 'eboots'
        self.folder.mkdir(exist_ok=True)
        self.budget, self.floor = budget, floor
        self.cloud = None    # a Cloud: whole eboots go there, so the budget only holds what's on its way
        self.lock = threading.Lock()
        self.tokens = {}   # sha256 -> (hashed token, bytes, title): the upload going on for each

    def path(self, sha):
        return self.folder / f'{sha}.bin'

    def part(self, sha):
        return self.folder / f'{sha}.part'

    def kept(self, sha):
        return self.path(sha).exists() or bool(self.cloud) and self.cloud.has(f'eboots/{sha}.bin')

    def used(self):
        return sum(p.stat().st_size for p in self.folder.iterdir() if p.suffix in ('.bin', '.part'))

    def received(self, sha):
        try:
            return self.part(sha).stat().st_size
        except OSError:
            return 0

    def short(self, length):
        """Whether a part of `length` bytes would leave the disk below half its floor."""
        return disk_free(self.folder) - length < self.floor // 2

    @staticmethod
    def info(text):
        """(title, bytes, sha256) from an eboot.txt, or None."""
        fields = dict(line.split(' ', 1) for line in (text or '').splitlines() if ' ' in line)
        title, size, sha = fields.get('title', ''), fields.get('bytes', ''), fields.get('sha256', '')
        if not re.fullmatch(r'CUSA\d{5}', title) or not size.isdigit() or not re.fullmatch(r'[0-9a-f]{64}', sha):
            return None
        return title, int(size), sha

    def offer(self, text):
        """What the report's answer says about the file: {kept} when it's here, else where and how to send
        it; None when it can't come (no eboot.txt, too big, no room)."""
        info = self.info(text)
        if not info:
            return None
        title, size, sha = info
        if self.kept(sha):
            return {'kept': True}
        if not 0 < size <= EBOOT_MAX:
            return None
        with self.lock:
            for p in self.folder.glob('*.part'):
                if p.stat().st_mtime < time.time() - EBOOT_STALE:
                    p.unlink(missing_ok=True)
                    self.tokens.pop(p.stem, None)
                    print(f'eboot {p.stem[:12]} dropped: the upload stopped', flush=True)
            if self.used() - self.received(sha) + size > self.budget:
                print(f'eboot {sha[:12]} {title} not asked for: the eboot space is full', flush=True)
                return None
            free = disk_free(self.folder)
            if free - (size - self.received(sha)) < self.floor:
                print(f'eboot {sha[:12]} {title} not asked for: {free >> 20} MB free on the disk', flush=True)
                return None
            token = secrets.token_hex(16)
            self.tokens[sha] = (_hash(token), size, title)   # a newer report's upload takes over
            self.part(sha).touch()
        return {'url': f'{SITE}/gvr/v1/eboots/{sha}/data', 'token': token, 'received': self.received(sha),
                'bytes': size, 'chunk': SHOWCASE_PART}

    def authorised(self, sha, token):
        got = self.tokens.get(sha)
        return bool(got) and secrets.compare_digest(got[0], _hash(token or ''))

    def write(self, sha, offset, data):
        """Adds a part at `offset` (one sent again after a lost answer is taken as there); the last part
        checks the whole file against its SHA-256. Returns (bytes received, error)."""
        with self.lock:
            got = self.tokens.get(sha)
            if not got:
                return 0, 'no such upload'
            _, size, title = got
            have = self.received(sha)
            if offset != have:
                return have, None if offset + len(data) <= have else f'expected the part at {have}'
            if have + len(data) > size:
                return have, 'more than the eboot’s size'
            with open(self.part(sha), 'ab') as f:
                f.write(data)
                f.flush()
                os.fsync(f.fileno())
            have += len(data)
            if have < size:
                return have, None
            digest = hashlib.sha256()
            with open(self.part(sha), 'rb') as f:
                for block in iter(lambda: f.read(1 << 20), b''):
                    digest.update(block)
            del self.tokens[sha]
            if digest.hexdigest() != sha:
                self.part(sha).unlink(missing_ok=True)
                return 0, 'the file isn’t the one its sha256 names'
            self.part(sha).rename(self.path(sha))
            print(f'eboot {sha[:12]} {title} kept, {size >> 20} MB', flush=True)
            return have, None


class Cloud:
    """Big files kept in Google Drive through rclone, not on the server's disk (14 GB, shared with Forgejo,
    whose release files keep growing): eboots once whole and checked, and clips' own files once their
    preview (what Discord plays, kept here) is made. A file leaves this disk only after rclone has copied it
    and checked it (size and MD5); the table cloud in compat.db lists what's there. Reading one back is
    `rclone cat`, a range of it when a player asks for one. `remote` is an rclone path
    (gdrive:theghostonline/ghost-vr on the server; a plain folder in the tests)."""

    def __init__(self, store, remote, rclone='rclone'):
        self.store, self.remote, self.rclone = store, remote.rstrip('/'), rclone
        with store.lock:
            store.db.execute('CREATE TABLE IF NOT EXISTS cloud (name TEXT PRIMARY KEY, bytes INTEGER, at INTEGER)')
            store.db.commit()

    def size(self, name):
        """The file's bytes when it's in the cloud, else None."""
        with self.store.lock:
            row = self.store.db.execute('SELECT bytes FROM cloud WHERE name = ?', (name,)).fetchone()
        return row[0] if row else None

    def has(self, name):
        return self.size(name) is not None

    def put(self, path, name):
        """Copies a file up; True once it's there, checked and listed."""
        size = path.stat().st_size
        out = subprocess.run(['nice', '-n', '19', self.rclone, 'copyto', str(path), f'{self.remote}/{name}'],
                             capture_output=True, text=True, timeout=3 * 3600)
        if out.returncode:
            print(f'cloud {name} not copied: {out.stderr.strip()[-300:]}', flush=True)
            return False
        with self.store.lock:
            self.store.db.execute('INSERT OR REPLACE INTO cloud VALUES (?, ?, ?)', (name, size, int(time.time())))
            self.store.db.commit()
        print(f'cloud {name} copied, {size >> 20} MB', flush=True)
        return True

    def delete(self, name):
        out = subprocess.run([self.rclone, 'deletefile', f'{self.remote}/{name}'], capture_output=True, text=True,
                             timeout=600)
        if out.returncode and 'not found' not in out.stderr.lower():
            print(f'cloud {name} not deleted: {out.stderr.strip()[-300:]}', flush=True)
            return False
        with self.store.lock:
            self.store.db.execute('DELETE FROM cloud WHERE name = ?', (name,))
            self.store.db.commit()
        return True

    def open(self, name, start=0, count=None):
        """A process whose stdout is the file from `start`, `count` bytes of it or the rest."""
        return subprocess.Popen([self.rclone, 'cat', '--offset', str(start)] + (['--count', str(count)] if count else [])
                                + [f'{self.remote}/{name}'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)


class Mover:
    """Moves the big files to the cloud, one at a time at the lowest priority: eboots as soon as they're
    whole, clips once their preview is made. A copy that fails stays here and is tried again next round."""

    def __init__(self, cloud, showcase, eboots, every=60):
        self.cloud, self.showcase, self.eboots, self.every = cloud, showcase, eboots, every

    def round(self):
        for path in sorted(self.eboots.folder.glob('*.bin')):
            name = f'eboots/{path.name}'
            if self.cloud.has(name) or self.cloud.put(path, name):
                path.unlink(missing_ok=True)
        for row in self.showcase.with_state('review', 'approved', 'public', 'evidence'):
            path = self.showcase.path(row)
            if not path.exists() or not self.showcase.has_preview(row):
                continue
            name = self.showcase.cloud_name(row)
            if self.cloud.has(name) or self.cloud.put(path, name):
                if (self.showcase.get(row['id']) or {}).get('state') in ('review', 'approved', 'public', 'evidence'):
                    path.unlink(missing_ok=True)
                else:   # taken down while it was being copied
                    self.cloud.delete(name)

    def run(self):
        while True:
            try:
                self.round()
            except Exception as error:   # the next round tries again; the server goes on
                print(f'cloud round: {error!r}', flush=True)
            time.sleep(self.every)


class Previewer:
    """Makes the clips' previews, one at a time at the lowest priority, so the rest of the server keeps its
    core. A clip it can't make one for is posted with its own file."""
    TONEMAP = ',zscale=t=linear:npl=100,format=gbrpf32le,zscale=p=bt709,tonemap=hable:desat=0,zscale=t=bt709:m=bt709:r=tv'

    def __init__(self, showcase, ffmpeg, ffprobe, every=10):
        self.showcase, self.ffmpeg, self.ffprobe, self.every = showcase, ffmpeg, ffprobe, every
        showcase.ffmpeg = ffmpeg

    def hdr(self, src):
        out = subprocess.run([self.ffprobe, '-v', 'error', '-select_streams', 'v:0', '-show_entries',
                              'stream=color_transfer', '-of', 'csv=p=0', str(src)], capture_output=True, text=True, timeout=60)
        return out.stdout.strip() in ('smpte2084', 'arib-std-b67')

    def make(self, row):
        src, out = self.showcase.path(row), self.showcase.preview_path(row)
        part = out.with_name(f'{row["id"]}.preview.part')
        seconds = min(row['seconds'], PREVIEW_SECONDS)
        kbps = min(PREVIEW_KBPS, int(PREVIEW_BYTES * 8 / seconds / 1000) - 128)   # 128k of it is the sound
        vf = 'fps=30,scale=-2:720:flags=bilinear' + (self.TONEMAP if self.hdr(src) else '') + ',format=yuv420p'
        started = time.time()
        try:
            subprocess.run(['nice', '-n', '19', self.ffmpeg, '-nostdin', '-hide_banner', '-loglevel', 'error', '-y',
                            '-threads', '1', '-t', f'{seconds:.2f}', '-i', str(src), '-map', '0:v:0', '-map', '0:a:0?',
                            '-vf', vf, '-c:v', 'libx264', '-preset', 'veryfast', '-rc-lookahead', '10',
                            '-b:v', f'{kbps}k', '-maxrate', f'{kbps}k', '-bufsize', f'{2 * kbps}k',
                            '-colorspace', 'bt709', '-color_primaries', 'bt709', '-color_trc', 'bt709',
                            '-c:a', 'aac', '-b:a', '128k', '-ac', '2', '-movflags', '+faststart', '-f', 'mp4', str(part)],
                           capture_output=True, text=True, check=True, timeout=seconds * 20 + 300)
            if part.stat().st_size > PREVIEW_BYTES * 1.25:
                raise ValueError(f'{part.stat().st_size >> 20} MB is too big for Discord')
        except (OSError, ValueError, subprocess.SubprocessError) as error:
            part.unlink(missing_ok=True)
            self.showcase.no_preview.add(row['id'])
            detail = getattr(error, 'stderr', '') or error
            print(f'showcase {row["id"]} no preview: {str(detail).strip()[-300:]}', flush=True)
            return
        part.rename(out)
        if (self.showcase.get(row['id']) or {}).get('state') not in ('review', 'approved', 'public', 'evidence'):
            out.unlink(missing_ok=True)   # removed while it was being made
            return
        print(f'showcase {row["id"]} preview {out.stat().st_size >> 20} MB in {time.time() - started:.0f} s', flush=True)

    def run(self):
        while True:
            for row in self.showcase.with_state('review', 'approved', 'public', 'evidence'):
                if self.showcase.short(2 * PREVIEW_BYTES):
                    break   # made once there's room again, not given up on
                if not self.showcase.previewed(row):
                    self.make(row)
            time.sleep(self.every)


class Discord:
    """The bot's REST calls. Rate limits and server errors are waited out; anything else raises."""
    def __init__(self, conf, api='https://discord.com/api/v10'):
        self.token, self.api = conf['token'], api.rstrip('/')
        self.review, self.public, self.owner = conf['review'], conf['public'], conf['owner']
        self.tickets = conf.get('tickets')

    def call(self, method, path, body=None, files=None):
        """`files` ({name: text}) go with the message as attachments."""
        data, kind = json.dumps(body).encode() if body is not None else None, 'application/json'
        if files:
            mark = secrets.token_hex(16)
            parts = [('name="payload_json"', 'application/json', data),
                     *((f'name="files[{n}]"; filename="{name}"', 'text/plain', text.encode()) for n, (name, text) in enumerate(files.items()))]
            data = b''.join(f'--{mark}\r\nContent-Disposition: form-data; {what}\r\nContent-Type: {sort}\r\n\r\n'.encode() + part + b'\r\n' for what, sort, part in parts) + f'--{mark}--\r\n'.encode()
            kind = f'multipart/form-data; boundary={mark}'
        for attempt in range(5):
            req = urllib.request.Request(self.api + path, method=method, data=data,
                                         headers={'Authorization': f'Bot {self.token}', 'Content-Type': kind,
                                                  'User-Agent': 'DiscordBot (https://theghostonline.dev, 1)'})
            try:
                with urllib.request.urlopen(req, timeout=30) as r:
                    data = r.read()
                    return json.loads(data) if data else None
            except urllib.error.HTTPError as e:
                text = e.read()[:300]
                if e.code == 429:
                    time.sleep(float(json.loads(text or b'{}').get('retry_after', 2)) + 0.5)
                elif e.code >= 500:
                    time.sleep(2 * (attempt + 1))
                else:
                    raise DiscordError(e.code, text)
        raise DiscordError(0, b'gave up after retries')


class DiscordError(Exception):
    def __init__(self, code, text):
        super().__init__(f'{code} {text.decode(errors="replace")}')
        self.code = code


def length(seconds):
    return f'{int(seconds) // 60}:{int(seconds) % 60:02d}'


def clip_page(row):
    return f'{SITE}/gvr/showcase/{row["id"]}'


def clip_file(row):
    return f'{SITE}/gvr/showcase/{row["id"]}.{row["clip"].rsplit(".", 1)[1]}'


def preview_file(row):
    return f'{SITE}/gvr/showcase/{row["id"]}.preview.mp4'


class Announcer:
    """Takes clips from review to public on Discord. Each step is saved before the next, so a restart or a
    failed call picks up where it stopped on the next pass."""
    def __init__(self, showcase, discord, every=20):
        self.showcase, self.discord, self.every = showcase, discord, every
        self.checked = set()   # posts from before their preview that were looked at since the start

    def media(self, row):
        """What the post plays: the preview, or the clip's page when there's none."""
        return preview_file(row) if self.showcase.has_preview(row) else clip_page(row)

    def public_text(self, row):
        return (f'**{row["name"] or row["key"]}** on PS VR2 with Ghost VR '
                f'({TYPE_NAMES.get(row["type"], row["type"])}), {length(row["seconds"])} [{HIDDEN}]({self.media(row)})')

    def review_text(self, row):
        used = self.showcase.used() >> 20
        return (f'<@{self.discord.owner}> New Ghost VR clip to check: **{row["name"] or row["key"]}** '
                f'({TYPE_NAMES.get(row["type"], row["type"])}, {row["title"]}), {length(row["seconds"])}, '
                f'{row["bytes"] >> 20} MB, app {row["app"] or "?"}, full clip: <{clip_file(row)}>\n'
                f'React ✅ to post it in <#{self.discord.public}>, ❌ to delete it. '
                f'Showcase space: {used} of {self.showcase.budget >> 20} MB. [{HIDDEN}]({self.media(row)})')

    def reacted(self, msg, emoji):
        users = self.discord.call('GET', f'/channels/{self.discord.review}/messages/{msg}/reactions/'
                                  f'{urllib.parse.quote(emoji)}?limit=100')
        # Anyone who can see the review channel decides (the owner and whoever else has it), not
        # just the owner; the bot's own reactions, put there as buttons, don't count.
        return any(not u.get('bot') for u in users or [])

    def note(self, row, text):
        try:
            self.discord.call('PATCH', f'/channels/{self.discord.review}/messages/{row["review_msg"]}',
                              {'content': text, 'allowed_mentions': {'parse': []}})
        except DiscordError as error:
            if error.code != 404:
                raise

    def step(self, row):
        d, sid = self.discord, row['id']
        if row['state'] == 'review':
            if not row['review_msg']:
                if not self.showcase.previewed(row):
                    return   # posted once the preview is made, so Discord plays that
                msg = d.call('POST', f'/channels/{d.review}/messages',
                             {'content': self.review_text(row), 'allowed_mentions': {'users': [d.owner]}})
                self.showcase.set(sid, review_msg=msg['id'])
                for emoji in ('✅', '❌'):
                    d.call('PUT', f'/channels/{d.review}/messages/{msg["id"]}/reactions/{urllib.parse.quote(emoji)}/@me')
                print(f'showcase {sid} in review', flush=True)
                return
            try:
                if self.reacted(row['review_msg'], '❌'):
                    self.showcase.set(sid, state='removing')
                elif self.reacted(row['review_msg'], '✅'):
                    self.showcase.set(sid, state='approved')
            except DiscordError as error:
                if error.code != 404:
                    raise
                # The review post is gone: post it again rather than lose the clip.
                self.showcase.set(sid, review_msg=None)
        elif row['state'] == 'approved':
            if not row['public_msg']:
                if not self.showcase.previewed(row):
                    return
                msg = d.call('POST', f'/channels/{d.public}/messages',
                             {'content': self.public_text(row), 'allowed_mentions': {'parse': []}})
                self.showcase.set(sid, public_msg=msg['id'])
            self.showcase.set(sid, state='public')
            self.note(self.showcase.get(sid), f'✅ Posted in <#{d.public}>: {row["name"] or row["key"]}, {clip_page(row)}')
            print(f'showcase {sid} public', flush=True)
        elif row['state'] == 'removing':
            for channel, msg in ((d.public, row['public_msg']), (d.review, row['review_msg'])):
                if msg:
                    try:
                        d.call('DELETE', f'/channels/{channel}/messages/{msg}')
                    except DiscordError as error:
                        if error.code != 404:
                            raise
            self.showcase.remove_file(row)
            self.showcase.set(sid, state='removed')
            print(f'showcase {sid} removed', flush=True)

    def refresh(self, row):
        """A post made before its clip had a preview (or by an older server) is edited to play the preview."""
        d = self.discord
        if row['id'] in self.checked or not self.showcase.has_preview(row):
            return
        channel, msg = (d.public, row['public_msg']) if row['state'] == 'public' else (d.review, row['review_msg'])
        if msg:
            try:
                if preview_file(row) not in d.call('GET', f'/channels/{channel}/messages/{msg}')['content']:
                    text = self.public_text(row) if row['state'] == 'public' else self.review_text(row)
                    d.call('PATCH', f'/channels/{channel}/messages/{msg}', {'content': text, 'allowed_mentions': {'parse': []}})
                    print(f'showcase {row["id"]} post now plays the preview', flush=True)
            except DiscordError as error:
                if error.code != 404:
                    raise
        self.checked.add(row['id'])

    def tickets(self):
        """Private support threads only show for the owner once they're in them: add the owner to each."""
        d = self.discord
        if not d.tickets:
            return
        guild = d.call('GET', f'/channels/{d.tickets}')['guild_id']
        for thread in d.call('GET', f'/guilds/{guild}/threads/active')['threads']:
            if thread.get('parent_id') == d.tickets and thread['id'] not in self.joined:
                try:
                    d.call('GET', f'/channels/{thread["id"]}/thread-members/{d.owner}')
                except DiscordError as error:
                    if error.code != 404:
                        raise
                    d.call('PUT', f'/channels/{thread["id"]}/thread-members/{d.owner}')
                    print(f'tickets: owner added to {thread["id"]}', flush=True)
                self.joined.add(thread['id'])

    def run(self):
        self.joined = set()
        while True:
            self.showcase.drop_stale()
            for row in self.showcase.with_state('review', 'approved', 'removing'):
                try:
                    self.step(row)
                except Exception as error:   # tried again next pass
                    print(f'showcase {row["id"]} {row["state"]}: {error}', flush=True)
            for row in self.showcase.with_state('review', 'public'):
                try:
                    self.refresh(row)
                except Exception as error:
                    print(f'showcase {row["id"]} refresh: {error}', flush=True)
            try:
                self.tickets()
            except Exception as error:
                print(f'tickets: {error}', flush=True)
            time.sleep(self.every)


def make_handler(store, limits, fixes, showcase, admin=None, eboots=None, art=None, mods=None):
    eboots = eboots or Eboots(store)

    class Handler(BaseHTTPRequestHandler):
        server_version = 'gvr-compat'
        sys_version = ''

        def log_message(self, *args):
            pass  # no request log: nothing about who asked is kept

        def is_admin(self):
            if not hasattr(self, '_admin'):
                self._admin = bool(admin) and admin.check(self.headers)
            return self._admin

        def send(self, code, body, kind='application/json', private=False, cache='public, max-age=60'):
            data = body if isinstance(body, bytes) else (json.dumps(body, separators=(',', ':')).encode()
                                                        if kind == 'application/json' else body.encode())
            self.send_response(code)
            self.send_header('Content-Type', kind if kind != 'text/html' else 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(data)))
            # What the owner sees differs from the public's, so it is never cached anywhere.
            self.send_header('Cache-Control', 'no-store' if self.command == 'POST' or private else cache)
            if private:
                self.send_header('Vary', 'Cookie, Authorization')
            self.send_header('Access-Control-Allow-Origin', '*')
            self.end_headers()
            self.wfile.write(data)

        def client(self):
            return (self.headers.get('X-Forwarded-For') or self.client_address[0]).split(',')[0].strip()

        def route(self):
            u = urllib.parse.urlparse(self.path)
            q = dict(urllib.parse.parse_qsl(u.query))
            if u.path == '/gvr/v1/health':
                return self.send(200, {'ok': True})
            if mods and mods.desk and mods.desk.route(self, u.path, q, limits, _hash):
                return None
            if mods and (u.path == '/gvr/v1/mods.json' or re.match(r'/gvr/mods(/|$)', u.path)):
                return mods.route(self, u.path, q) or self.send(404, {'ok': False, 'error': 'unknown endpoint'})
            if self.command in ('GET', 'HEAD'):
                if u.path in ('/gvr', '/gvr/'):
                    owner = self.is_admin()
                    return self.send(200, page(store, fixes, owner, art), 'text/html', private=owner)
                if u.path == '/gvr/v1/works.json':
                    return self.send(200, {'schema': 1, 'games': store.works()})
                if u.path == '/gvr/v1/games.json':   # every game the app lists, for the page's script
                    if not art:
                        return self.send(200, {'schema': 1, 'version': '', 'games': []})
                    stamp, body = art.listing()
                    # the page asks for it by its version, so that copy never changes
                    return self.send(200, body, cache='public, max-age=86400' if q.get('v') == stamp else 'public, max-age=300')
                if u.path == '/gvr/v1/confirm.json':
                    return self.send(200, {'schema': 1, 'games': confirm_list(store, fixes)})
                if u.path == '/gvr/v1/charts.json':
                    return self.send(200, charts(store, fixes), cache='public, max-age=900')
                if u.path == '/gvr/v1/fixes.json':
                    return self.send(200, fixes.get())
                if u.path == '/gvr/v1/reports.json':
                    owner = self.is_admin()
                    return self.send(200, {'schema': 1, 'problems': PROBLEMS, 'reports': store.reports(hidden=owner)},
                                     private=owner)
                m = re.fullmatch(r'/gvr/showcase/([0-9a-f]{16})(?:\.(webm|mp4)|(\.preview\.mp4))?', u.path)
                if m:
                    row = showcase.get(m.group(1))
                    if not row or row['state'] not in ('review', 'approved', 'public'):
                        return self.send(404, 'That clip isn’t here.', 'text/plain; charset=utf-8')
                    if m.group(3):
                        return self.video(showcase.preview_path(row), 'mp4')
                    if m.group(2):
                        return self.video(showcase.path(row), m.group(2), showcase.cloud_name(row))
                    return self.send(200, clip_html(row, showcase.has_preview(row)), 'text/html')
                m = re.fullmatch(r'/gvr/v1/showcase/([0-9a-f]{16})', u.path)
                if m:
                    row = showcase.get(m.group(1))
                    if not showcase.authorised(row, self.headers.get('X-Token')):
                        return self.send(404, {'ok': False, 'error': 'no such clip'})
                    return self.send(200, {'ok': True, 'state': row['state'], 'received': showcase.received(row),
                                           'page': clip_page(row) if row['state'] == 'public' else ''})
                m = re.fullmatch(r'/gvr/v1/eboots/([0-9a-f]{64})\.bin', u.path)
                if m:
                    if not self.is_admin():
                        return self.send(403, {'ok': False, 'error': 'eboots are private'}, private=True)
                    if not eboots.path(m.group(1)).exists() and eboots.cloud:
                        return self.file(eboots.path(m.group(1)), eboots.cloud, f'eboots/{m.group(1)}.bin')
                    return self.file(eboots.path(m.group(1)))
                m = re.fullmatch(r'/gvr/v1/reports/(\d+)/([\w.-]+)', u.path)
                if m:
                    if not self.is_admin():
                        return self.send(403, {'ok': False, 'error': 'logs are private'}, private=True)
                    rid, name = int(m.group(1)), m.group(2)
                    shot = re.fullmatch(r'shot-(\d)\.jpg', name)
                    if shot:
                        path = store.shot_path(rid, int(shot.group(1)))
                        return self.send(200, path.read_bytes(), 'image/jpeg', private=True) if path.exists() else \
                            self.send(404, {'ok': False, 'error': 'no such screenshot'}, private=True)
                    if name.startswith('clip'):
                        row = showcase.evidence_of(rid)
                        if not row:
                            return self.send(404, {'ok': False, 'error': 'no clip with this report'}, private=True)
                        if name == 'clip.preview.mp4' or (name == 'clip' and showcase.has_preview(row)):
                            return self.video(showcase.preview_path(row), 'mp4', private=True)
                        ext = row['clip'].rsplit('.', 1)[1]
                        return self.video(showcase.path(row), ext, showcase.cloud_name(row), private=True)
                    text = store.log(rid, name)
                    return self.send(200, text, 'text/plain; charset=utf-8', private=True) if text is not None else \
                        self.send(404, {'ok': False, 'error': 'no such log'}, private=True)
                return self.send(404, {'ok': False, 'error': 'unknown endpoint'})
            if u.path == '/gvr/v1/works':
                key, console = q.get('key', ''), q.get('console', '')
                if not KEY.fullmatch(key) or not CONSOLE.fullmatch(console):
                    return self.send(400, {'ok': False, 'error': 'key and console required'})
                if not limits.allow(self.client(), 'works'):
                    return self.send(429, {'ok': False, 'error': 'too many at once, try later'})
                kind = q.get('type', '')
                app = q.get('app', '')
                app = app if re.fullmatch(r'\d+\.\d+\.\d+', app) else ''
                added = store.add_works(key, console, q.get('name', '')[:120], kind if kind in TYPE_NAMES else '', app)
                for mid in mod_ids(q.get('mod')):
                    store.add_mod_works(mid, console, q['fw'] if FIRMWARE.fullmatch(q.get('fw', '')) else '')
                if added:
                    print(f'works {key}', flush=True)
                return self.send(200, {'ok': True, 'added': added})
            if u.path.startswith('/gvr/v1/showcase'):
                return self.showcase_route(u, q)
            if u.path == '/gvr/v1/report':
                length = int(self.headers.get('Content-Length') or 0)
                if not 0 < length <= MAX_BODY:
                    return self.send(413, {'ok': False, 'error': 'report too big'})
                try:
                    body = json.loads(self.rfile.read(length))
                except ValueError:
                    return self.send(400, {'ok': False, 'error': 'not a report'})
                report, logs = check_report(body)
                if report is None:
                    # Said in the journal too: a refused report must never vanish without a trace.
                    print(f'report refused: {logs} ({str(body.get("key", ""))[:60] if isinstance(body, dict) else ""})', flush=True)
                    return self.send(422, {'ok': False, 'error': logs})
                if not limits.allow(self.client(), 'report'):
                    return self.send(429, {'ok': False, 'error': 'too many at once, try later'})
                if store.logs_size() > LOGS_BUDGET:
                    return self.send(507, {'ok': False, 'error': 'the report list is full for now'})
                rid = store.add_report(report, logs)
                print(f'report {rid} {report["key"]} {report["problem"]}', flush=True)
                answer = {'ok': True, 'id': rid}
                own = {name: text for name, text in logs.items() if MOD_LOG.fullmatch(name)}
                if report['share'] and report['mod'] and own and mods and mods.desk:   # the player said its maker may have the mod's log
                    facts = [report['name'], PROBLEMS[report['problem']], *([f'firmware {report["fw"]}'] if report['fw'] else []), f'Ghost VR {report["app"] or "?"}']
                    threading.Thread(target=mods.desk.send_log, args=(report['mod'].split(','), rid, logs.get('note.txt', ''), facts, own), daemon=True).start()
                eboot = eboots.offer(logs.get('eboot.txt')) if report['type'] == 'psvr' else None
                if eboot:
                    answer['eboot'] = eboot
                return self.send(200, answer)
            # The player deletes their own report (Leonard, 11-06): the console that sent it, and only that one.
            m = re.fullmatch(r'/gvr/v1/reports/(\d+)', u.path)
            if m and self.command == 'DELETE':
                console = q.get('console', '')
                if not CONSOLE.fullmatch(console):
                    return self.send(400, {'ok': False, 'error': 'console required'})
                if not store.remove_report(int(m.group(1)), console):
                    return self.send(404, {'ok': False, 'error': 'no such report from this console'})
                for row in showcase._rows("WHERE report = ? AND state != 'removed'", (int(m.group(1)),)):
                    showcase.remove_file(row)
                    showcase.set(row['id'], state='removed')
                print(f'report {m.group(1)} deleted by its sender', flush=True)
                return self.send(200, {'ok': True})
            m = re.fullmatch(r'/gvr/v1/reports/(\d+)/screenshot', u.path)
            if m and self.command == 'POST':
                console = q.get('console', '')
                length = int(self.headers.get('Content-Length') or 0)
                if not CONSOLE.fullmatch(console):
                    return self.send(400, {'ok': False, 'error': 'console required'})
                if not 0 < length <= SHOT_BYTES * 2:
                    return self.send(413, {'ok': False, 'error': 'screenshot too big'})
                if not limits.allow(self.client(), 'evidence'):
                    return self.send(429, {'ok': False, 'error': 'too many at once, try later'})
                try:
                    data = base64.b64decode(json.loads(self.rfile.read(length))['data'], validate=True)
                except (ValueError, KeyError, TypeError):
                    return self.send(400, {'ok': False, 'error': 'not a screenshot'})
                name, error = store.add_shot(int(m.group(1)), console, data)
                if error:
                    return self.send(422, {'ok': False, 'error': error})
                print(f'report {m.group(1)} {name} ({len(data) >> 10} KB)', flush=True)
                return self.send(200, {'ok': True, 'name': name})
            m = re.fullmatch(r'/gvr/v1/eboots/([0-9a-f]{64})/data', u.path)
            if m and self.command == 'PUT':
                return self.eboot_part(m.group(1), q)
            return self.send(404, {'ok': False, 'error': 'unknown endpoint'})

        def eboot_part(self, sha, q):
            length = int(self.headers.get('Content-Length') or 0)
            if not 0 < length <= SHOWCASE_CHUNK or not q.get('offset', '').isdigit():
                return self.refuse(400, 'a part needs an offset and at most 8 MB', 'eboot')
            data = self.rfile.read(length)   # read first: an answer before the body breaks the sender's pipe
            if len(data) != length:
                return self.refuse(503, 'the part was cut off', 'eboot')   # 5xx: the app sends it again
            if not eboots.authorised(sha, self.headers.get('X-Token')):
                return self.refuse(404, 'no such upload', 'eboot')
            if eboots.short(length):
                return self.refuse(503, 'the server is short of space, try again later', 'eboot')
            have, error = eboots.write(sha, int(q['offset']), data)
            if error:
                return self.send(409 if have else 422, {'ok': False, 'error': error, 'received': have})
            return self.send(200, {'ok': True, 'received': have})

        def file(self, path, cloud=None, name=None):
            """A whole file for the owner, sent a part at a time (from the cloud when it's there)."""
            size = cloud.size(name) if cloud else None
            if size is None:
                try:
                    size = path.stat().st_size
                except OSError:
                    return self.send(404, {'ok': False, 'error': 'not here'}, private=True)
                cloud = None
            self.send_response(200)
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Content-Length', str(size))
            self.send_header('Content-Disposition', f'attachment; filename="{path.name}"')
            self.send_header('Cache-Control', 'no-store')
            self.end_headers()
            if self.command == 'HEAD':
                return None
            if cloud:
                return self.pipe(cloud.open(name), size)
            with open(path, 'rb') as f:
                shutil.copyfileobj(f, self.wfile, 1 << 20)
            return None

        def pipe(self, proc, left):
            """Sends `left` bytes of a cloud read; the read stops when the receiver hangs up."""
            try:
                while left:
                    block = proc.stdout.read(min(1 << 20, left))
                    if not block:
                        break
                    self.wfile.write(block)
                    left -= len(block)
            except (BrokenPipeError, ConnectionResetError):
                pass
            finally:
                proc.kill()
                proc.wait()

        def refuse(self, code, error, what='showcase'):
            print(f'{what} refused: {error}', flush=True)
            try:
                return self.send(code, {'ok': False, 'error': error})
            except (BrokenPipeError, ConnectionResetError):
                return None   # the sender is gone; nobody to tell

        def showcase_route(self, u, q):
            length = int(self.headers.get('Content-Length') or 0)
            if u.path == '/gvr/v1/showcase' and self.command == 'POST':
                if not 0 < length <= 64 * 1024:
                    return self.refuse(413, 'not a clip')
                try:
                    body = json.loads(self.rfile.read(length))
                except ValueError:
                    return self.refuse(400, 'not a clip')
                if not limits.allow(self.client(), 'showcase'):
                    return self.refuse(429, 'too many at once, try later')
                sid, token = showcase.start(body)
                if sid is None:
                    return self.refuse(422, token)
                print(f'showcase {sid} started {body["key"]} {body["title"]} {body["bytes"] >> 20} MB', flush=True)
                return self.send(200, {'ok': True, 'id': sid, 'token': token, 'chunk': SHOWCASE_PART})
            m = re.fullmatch(r'/gvr/v1/showcase/([0-9a-f]{16})(/data|/done)?', u.path)
            row = showcase.get(m.group(1)) if m else None
            if not m or not showcase.authorised(row, self.headers.get('X-Token')):
                return self.refuse(404, 'no such clip')
            if m.group(2) == '/data' and self.command == 'PUT':
                if row['state'] != 'uploading':
                    return self.refuse(409, 'this clip is already sent')
                if not 0 < length <= SHOWCASE_CHUNK or not q.get('offset', '').isdigit():
                    return self.refuse(400, 'a part needs an offset and at most 8 MB')
                data = self.rfile.read(length)
                if len(data) != length:
                    # A connection that broke mid-part: 5xx, so an app that still hears it waits and sends
                    # the part again (a 4xx makes it give up the clip).
                    return self.refuse(503, 'the part was cut off')
                if showcase.short(length):
                    return self.refuse(503, 'the server is short of space, try again later')
                have, error = showcase.write(row, int(q['offset']), data)
                if error:
                    return self.send(409, {'ok': False, 'error': error, 'received': have})
                return self.send(200, {'ok': True, 'received': have})
            if m.group(2) == '/done' and self.command == 'POST':
                error = showcase.finish(row)
                if error:
                    return self.refuse(409, error)
                print(f'showcase {row["id"]} complete, ' + (f'evidence for report {row["report"]}' if row.get('report')
                                                             else 'waiting for review'), flush=True)
                return self.send(200, {'ok': True, 'state': showcase.get(row['id'])['state']})
            if not m.group(2) and self.command == 'DELETE':
                showcase.remove_file(row)
                showcase.set(row['id'], state='removing')
                print(f'showcase {row["id"]} removed by its sender', flush=True)
                return self.send(200, {'ok': True, 'state': 'removing'})
            return self.refuse(404, 'unknown endpoint')

        def video(self, path, ext, cloud_name=None, private=False):
            """The clip, whole or a range of it, as browsers and Discord's player ask (from the cloud once
            it's there)."""
            cloud = None
            try:
                size = path.stat().st_size
            except OSError:
                size = showcase.cloud.size(cloud_name) if showcase.cloud and cloud_name else None
                if size is None:
                    return self.send(404, {'ok': False, 'error': 'no such clip'})
                cloud = showcase.cloud
            start, end = 0, size - 1
            m = re.fullmatch(r'bytes=(\d*)-(\d*)', self.headers.get('Range', '').strip())
            if m and (m.group(1) or m.group(2)):
                if m.group(1):
                    start = int(m.group(1))
                    end = min(int(m.group(2)), size - 1) if m.group(2) else size - 1
                else:
                    start = max(0, size - int(m.group(2)))
                if start > end or start >= size:
                    self.send_response(416)
                    self.send_header('Content-Range', f'bytes */{size}')
                    self.end_headers()
                    return
            self.send_response(206 if m and (m.group(1) or m.group(2)) else 200)
            self.send_header('Content-Type', f'video/{ext}')
            self.send_header('Accept-Ranges', 'bytes')
            self.send_header('Content-Length', str(end - start + 1))
            if m and (m.group(1) or m.group(2)):
                self.send_header('Content-Range', f'bytes {start}-{end}/{size}')
            self.send_header('Cache-Control', 'no-store' if private else 'public, max-age=3600')
            self.end_headers()
            if self.command == 'HEAD':
                return
            if cloud:
                return self.pipe(cloud.open(cloud_name, start, end - start + 1), end - start + 1)
            with open(path, 'rb') as f:
                f.seek(start)
                left = end - start + 1
                try:
                    while left:
                        block = f.read(min(1 << 20, left))
                        if not block:
                            break
                        self.wfile.write(block)
                        left -= len(block)
                except (BrokenPipeError, ConnectionResetError):
                    pass   # a player that has what it needs hangs up mid-file; that's normal

        do_GET = do_POST = do_PUT = do_DELETE = do_HEAD = route

    return Handler


def clip_html(row, preview=False):
    """The clip's own page, with the tags Discord reads to play it in the post (the preview when there is one)."""
    name = html.escape(row['name'] or row['key'])
    kind = html.escape(TYPE_NAMES.get(row['type'], ''))
    src = html.escape(clip_file(row))
    shown = html.escape(preview_file(row)) if preview else src
    ext = 'mp4' if preview else row['clip'].rsplit('.', 1)[1]
    w, h = (1280, 720) if preview else (1920, 1080)
    return f"""<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>{name} in Ghost VR</title>
<meta property="og:site_name" content="theghostonline"><meta property="og:title" content="{name} on PS VR2 with Ghost VR">
<meta property="og:description" content="{kind}, {length(row['seconds'])}. Played on a PS5 with Ghost VR.">
<meta property="og:type" content="video.other"><meta property="og:url" content="{html.escape(clip_page(row))}">
<meta property="og:video" content="{shown}"><meta property="og:video:secure_url" content="{shown}">
<meta property="og:video:type" content="video/{ext}"><meta property="og:video:width" content="{w}"><meta property="og:video:height" content="{h}">
<meta name="theme-color" content="#8466ff">
<style>body{{margin:0;background:#0d0c16;color:#f4f2fa;font:15px/1.5 system-ui,-apple-system,"Segoe UI",sans-serif}}
main{{max-width:1100px;margin:0 auto;padding:32px 16px}}h1{{font-size:26px;margin:0 0 4px}}p{{color:#b9b4d6;margin:0 0 18px}}
video{{width:100%;border-radius:14px;background:#000}}a{{color:#8466ff}}</style></head><body><main>
<h1>{name}</h1><p>{kind}, {length(row['seconds'])}. Played on a PS5 with <a href="{REPO}">Ghost VR</a>.</p>
<video src="{src}" controls playsinline preload="metadata"></video></main></body></html>"""


def report_item(report, owner=False):
    when = time.gmtime(report['added'])
    what = html.escape(PROBLEMS.get(report['problem'], report['problem']))
    app = f'<span class="app">{html.escape(report["app"])}</span>' if report['app'] else ''
    tag = {'fixed': f'<span class="tag fix">Fixed in {html.escape(report["fixed_in"])}</span>',
           'fix added': '<span class="tag fix">Fix added</span>',
           'old': '<span class="tag">Older app, sent after the fix</span>',
           'waiting': f'<span class="tag wait">Waiting for a report from {html.escape(report.get("waiting", ""))}</span>',
           'blocked': '<span class="tag no">Can’t be fixed in Ghost VR</span>',
           'confirmed': (f'<span class="tag ok">Works now{" (fixed in " + html.escape(report["fixed_in"]) + ")" if report["fixed_in"] else ""}'
                         '</span>')}.get(report['state'], '')
    said = report.get('blocked') if report['state'] == 'blocked' else report.get('ask') if report['state'] == 'waiting' else ''
    if said:
        tag += f'<span class="ask">{html.escape(said)}</span>'
    if owner:
        tag += (f'<span class="tag">#{report["id"]}</span>' + ('<span class="tag">Hidden</span>' if report.get('hidden') else '') +
                '<span class="logs">' + ''.join(f'<a href="/gvr/v1/reports/{report["id"]}/{html.escape(name)}">{html.escape(name)}</a>'
                                                for name in report['logs']) +
                ''.join(f'<a class="evidence" href="/gvr/v1/reports/{report["id"]}/{"clip" if name.startswith("clip") else html.escape(name)}">'
                        f'{"clip" if name.startswith("clip") else html.escape(name)}</a>' for name in report.get('evidence', [])) + '</span>')
    return (f'<li class="{report["state"].replace(" ", "-")}"><time datetime="{time.strftime("%Y-%m-%d", when)}">'
            f'{time.strftime("%d %b", when)}</time><span class="what">{what}</span>{app}<span class="meta">{tag}</span></li>')


# Apps from this version on send theirs with a Works; a press without one counts for an older fix by its time only
APP_SENDS_VERSION = (1, 0, 10)


def report_states(reports, changed, releases, presses=None):
    """Sets each report's state: fixed (a release fixed it), fix added (its game's fix data changed after it
    was sent), old (sent after its game's first fix from an app older than the newest at the time), waiting (its
    logs didn't show the cause, or the player has something to do first: a new report is asked for), blocked
    (outside what Ghost VR can change), or open. With presses (Store.presses), a fixed, fix added, old or waiting
    report becomes confirmed once a console presses Works for its game on the release it waits for or newer
    (user 11-23: the fixed and waiting counts drain as players confirm)."""
    dates = sorted((when, version(number)) for number, when in releases.items())
    fixed_at = {}   # game -> when its first fix came out
    for r in reports:
        if r['fixed_in']:
            when = releases.get('.'.join(map(str, version(r['fixed_in']) or ())), r['added'])
            fixed_at[r['key']] = min(fixed_at.get(r['key'], when), when)
    for key, when in changed.items():
        fixed_at[key] = min(fixed_at.get(key, when), when)
    for r in reports:
        newest = max((number for when, number in dates if when <= r['added']), default=None)
        app = version(r['app'])
        if r['fixed_in']:
            r['state'] = 'fixed'
        elif r['key'] in changed and r['added'] < changed[r['key']]:
            r['state'] = 'fix added'
        elif r['key'] in fixed_at and r['added'] >= fixed_at[r['key']] and newest and not (app and app >= newest):
            r['state'] = 'old'
        elif r.get('waiting'):
            r['state'] = 'waiting'
        elif r.get('blocked'):
            r['state'] = 'blocked'
        else:
            r['state'] = 'open'
    if presses:
        for r in reports:
            if r['state'] not in ('fixed', 'fix added', 'old', 'waiting'):
                continue
            want = r['fixed_in'] if r['state'] == 'fixed' else r.get('waiting') if r['state'] == 'waiting' else ''
            want_v = version(want) if want else None
            since = (releases.get('.'.join(map(str, want_v))) if want_v else
                     changed.get(r['key']) if r['state'] == 'fix added' else fixed_at.get(r['key']))
            for when, app in presses.get(r['key'], ()):
                app_v = version(app) if app else None
                if app_v and want_v:
                    ok = app_v >= want_v
                elif app_v:   # fix data with no release: a press from an app at least as new as the report's, after it
                    ok = since is not None and when >= since and (not version(r['app']) or app_v >= version(r['app']))
                else:   # an app from before 1.0.10 sends no version: its press counts after the release, for fixes before
                    ok = since is not None and when >= since and (not want_v or want_v < APP_SENDS_VERSION)
                if ok:
                    r['state'] = 'confirmed'
                    break
    return reports


def confirm_list(store, fixes):
    """The games the app asks "did it work?" for: no open report, and a fixed or waiting one that a Works from release
    `since` (the newest it waits for) or newer would confirm. Games with only fix data changes give their reports'
    newest app."""
    reports = report_states(store.reports(), fixes.changed(), fixes.releases(), store.presses())
    games = {}
    for r in reports:
        games.setdefault(r['key'], []).append(r)
    out = {}
    for key, rs in games.items():
        states = {r['state'] for r in rs}
        if 'open' in states or not states & {'fixed', 'waiting', 'fix added', 'old'}:
            continue
        wants = [r['fixed_in'] if r['state'] == 'fixed' else r.get('waiting') if r['state'] == 'waiting' else r['app']
                 for r in rs if r['state'] in ('fixed', 'waiting', 'fix added', 'old')]
        wants = [w for w in wants if w and version(w)]
        if wants:
            out[key] = {'state': 'waiting' if 'waiting' in states else 'fixed', 'since': max(wants, key=version)}
    return out


CHART_DAYS, CHART_MOST = 7, 40


def charts(store, fixes, now=None):
    """Home's rows of the app: the games most consoles said work this week, the most first (of two alike the one with more
    presses ever), and the games a release fixed that nobody has reported since, the newest first, each with its release's day."""
    since = (now or time.time()) - CHART_DAYS * 86400
    pressed = store.presses()
    week = {key: sum(added >= since for added, _ in all_) for key, all_ in pressed.items()}
    trending = sorted((key for key, count in week.items() if count), key=lambda key: (-week[key], -len(pressed[key]), key))
    dates = fixes.releases()
    fixed, still = {}, set()
    for r in report_states(store.reports(), fixes.changed(), dates, pressed):
        if r['state'] == 'open':
            still.add(r['key'])
        number = version(r['fixed_in'])
        if number and '.'.join(map(str, number)) in dates:
            fixed[r['key']] = max(number, fixed.get(r['key'], number))
    day = lambda number: datetime.fromtimestamp(dates['.'.join(map(str, number))], timezone.utc).strftime('%Y-%m-%d')
    newest = sorted((key for key in fixed if key not in still), key=lambda key: ([-n for n in fixed[key]], key))
    return {'schema': 1, 'trending': trending[:CHART_MOST],
            'fixed': [[key, '.'.join(map(str, fixed[key])), day(fixed[key])] for key in newest[:CHART_MOST]]}


def initials(name):
    """What a game with no picture shows on its cover: the first letters of its first two words."""
    return ''.join(word[0] for word in re.findall(r'[^\W_]+', name)[:2]).upper() or '?'


def picture(cls, url, raw):
    # data-raw: the picture straight from its store, tried when the sized copy can't be had
    return (f'<img class="{cls}" src="{html.escape(url)}" data-raw="{html.escape(raw or "")}" alt="" loading="lazy" '
            f'decoding="async">')


def card(key, name, kind, label, pics, status, listed, attrs):
    """One game: its wide picture as a banner (the cover blurred when it has none) with the cover on it,
    the name and kind, its status and the problems reported. The kind's colour runs through it. The page's
    script makes the same card for a game in the games list (gameCard)."""
    banner, cover, shape = '', '', 'square'
    if pics:
        shape = pics['shape'] if pics['cover'] else 'square'
        if pics['cover']:
            banner += picture('blur', pics['cover'], pics['cover_raw'])
            cover = picture('art', pics['cover'], pics['cover_raw'])
        if pics['wide']:
            banner += picture('wide', pics['wide'], pics['wide_raw'])
    data = ''.join(f' data-{field}="{html.escape(str(value))}"' for field, value in attrs.items())
    return (f'<article class="game t-{kind}" data-k="{html.escape(key)}" data-name="{html.escape(name.lower())}" '
            f'data-type="{kind}"{data} style="--c:{TYPE_COLOURS[kind]}">'
            f'<div class="banner">{banner}</div><div class="head"><div class="cover {shape}">'
            f'<span class="mono" aria-hidden="true">{html.escape(initials(name))}</span>{cover}</div>'
            f'<div class="title"><h3>{html.escape(name)}</h3>'
            f'<span class="kind"><i></i>{html.escape(label)}</span></div></div>'
            f'<div class="status">{status}</div>{listed}</article>')


PERSON = ('<svg viewBox="0 0 16 16" aria-hidden="true"><circle cx="8" cy="5" r="3"/>'
          '<path d="M2 14.2C2 11.3 4.7 9.5 8 9.5s6 1.8 6 4.7c0 .4-.3.8-.8.8H2.8c-.5 0-.8-.4-.8-.8z"/></svg>')
FIRST_CARDS = 48   # cards in the page itself, in its first order; the script adds the rest as the list scrolls
# The first order: games players say work, then the rest of the Community tested (the app's list, mostly PS VR2
# games that work on their own), then the rest players sent something on, then games not tried yet, then the
# ones the app holds back or that don't work; the most played first in each (the page's script sorts the same way)
RANK = {'pressed': 0, 'works': 1, 'players': 2, 'untested': 3, 'fails': 4, 'parked': 4}


def sort_name(name):
    """A to Z by the name's first letter or digit, as the app sorts ("!N1GHT TAGGERS!" doesn't head the list)."""
    return re.sub(r'^[^a-z0-9]+', '', name.lower()) or name.lower()


def kind_name(kind, why=''):
    return OTHER_NAMES.get(why, TYPE_NAMES['other']) if kind == 'other' else TYPE_NAMES.get(kind, '')


def catalog_status(status, why):
    """What a game no player has sent anything on shows: the app's status, and why it holds a game back."""
    pill = STATUS_PILLS.get(status, STATUS_PILLS['untested'])
    return pill + (f'<small class="why">{html.escape(WHY[why])}</small>' if status == 'parked' and why in WHY else '')


def players_games(store, fixes=None, owner=False):
    """The games players sent something on: key -> {name, type, reports (each with its state)}, and who says each works."""
    works, tracked = store.works(), {}
    for report in report_states(store.reports(hidden=owner), fixes.changed() if fixes else {}, fixes.releases() if fixes else {},
                                store.presses()):
        tracked.setdefault(report['key'], {'name': report['name'], 'type': report['type'], 'reports': []})['reports'].append(report)
    names = store.names()
    for key in works:
        name, kind = names.get(key, ('', ''))
        tracked.setdefault(key, {'name': name, 'type': kind, 'reports': []})
    return works, tracked


def standing(reports):
    """A game's state from its reports, and the release that goes with it: fixing; waiting (for a report from that release
    or newer); fixed (in it, '' when only its fix data changed); blocked; '' for none open (fixed in it, once confirmed)."""
    states = {r['state'] for r in reports} - {'confirmed'}   # confirmed ones count only as Community tested
    fixed_in = max((r['fixed_in'] for r in reports if r['fixed_in']), key=version, default='')
    if 'open' in states:
        return 'fixing', ''
    if 'waiting' in states:   # its logs didn't show why: a newer release logs more
        return 'waiting', max((r['waiting'] for r in reports if r['state'] == 'waiting'), key=version)
    if states - {'blocked'}:   # every report fixed, or sent from an older app after a fix
        return 'fixed', fixed_in
    return ('blocked', '') if states else ('', fixed_in)   # blocked: only reports Ghost VR can't fix (each says why)


def standings(store, fixes=None, art=None):
    """Every game on the page as gvr_rules.py says it on Discord."""
    works, tracked = players_games(store, fixes)
    listed = art.entries() if art else {}
    games = []
    for key in {**listed, **tracked}:
        name, kind, status, popular, why = listed.get(key) or ('', '', '', 0, '')
        sent = tracked.get(key) or {'name': '', 'type': '', 'reports': []}
        kind = kind if kind in TYPE_COLOURS else sent['type'] if sent['type'] in TYPE_COLOURS else 'other'
        state, release = standing(sent['reports'])
        games.append({'name': sent['name'] or name or key, 'kind': kind_name(kind, why), 'works': bool(works.get(key)) or status == 'works',
                      'state': state, 'release': release, 'status': status or 'untested', 'why': WHY.get(why, ''), 'popular': popular or 0})
    return games


def page(store, fixes=None, owner=False, art=None):
    """Every game the app lists, a card each with its art: Community tested when players say it works (or the
    app's list does), the problems reported (their logs for the owner), and for the rest the app's own status.
    The counts on top filter the cards, and so do the kinds under them. The games players sent something on
    are in the page; the rest come from games.json, and the cards are made as the list scrolls."""
    works, tracked = players_games(store, fixes, owner)
    listed_games = art.entries() if art else {}
    items = []   # (rank, -popularity, A to Z name, key, the card or None for a games list one)
    wall, kinds, fixing, try_again, waiting, blocked, tested = [], {}, 0, 0, 0, 0, 0
    for key, game in tracked.items():
        entry = listed_games.get(key)   # [name, type, status, popularity, why held]
        name = game['name'] or (entry[0] if entry else '') or key
        kind = (entry[1] if entry and entry[1] in TYPE_COLOURS else game['type'] if game['type'] in TYPE_COLOURS else 'other')
        why = entry[4] if entry else ''
        count = works.get(key, 0)
        works_here = bool(count) or bool(entry and entry[2] == 'works')
        state, release = standing(game['reports'])
        status = STATUS_PILLS['works'] if works_here else ''
        said = ''
        if state == 'fixing':
            status += '<span class="pill bad">Needs fixing</span>'
            fixing += 1
        elif state == 'waiting':
            status += '<span class="pill wait">Waiting for info</span>'
            said = f'<small class="again">Send a report from {html.escape(release)} or newer</small>'
            waiting += 1
        elif state == 'fixed':
            status += (f'<span class="pill fix">Fixed in {html.escape(release)}</span>' if release
                       else '<span class="pill fix">Fix added</span>')
            said = '<small class="again">Try it again</small>'
            try_again += 1
        elif state == 'blocked':
            status += '<span class="pill no">Can’t be fixed</span>'
            blocked += 1
        elif release:   # every report confirmed by a Works on the fixed release: it works, and says since when
            said = f'<small class="again">Fixed in {html.escape(release)}</small>'
        if not status:   # every report confirmed and the presses taken back: the app's status
            status = catalog_status(entry[2] if entry else 'untested', why)
        if count:
            said += f'<small class="players">{PERSON}{count} {"player" if count == 1 else "players"}</small>'
        items_html = [report_item(r, owner) for r in sorted(game['reports'], key=lambda r: (r['state'] != 'open', -r['id']))]
        listed = ''
        if items_html:   # open ones first, the rest folded away
            listed = f'<ul class="reports">{"".join(items_html[:3])}</ul>'
            if len(items_html) > 3:
                listed += (f'<details class="more"><summary>{len(items_html) - 3} more</summary>'
                           f'<ul class="reports">{"".join(items_html[3:])}</ul></details>')
        kinds[kind] = kinds.get(kind, 0) + 1
        tested += works_here
        pics = art.of(key, name) if art else None
        latest = max((r['added'] for r in game['reports']), default=0)
        popular = entry[3] if entry else 0
        rank = RANK['pressed'] if count else RANK['works'] if works_here else RANK['players']
        items.append((rank, -popular, sort_name(name), key,
                      card(key, name, kind, kind_name(kind, why), pics, status + said, listed,
                           {'state': state, 'works': int(works_here), 'when': latest, 'p': popular, 'r': rank})))
        if count and pics and pics['cover'] and pics['shape'] == 'tall':
            wall.append((-count, name.lower(), pics['cover'], pics['cover_raw']))
    for key, (name, kind, status, popular, why) in listed_games.items():
        if key in tracked:
            continue
        kind = kind if kind in TYPE_COLOURS else 'other'
        kinds[kind] = kinds.get(kind, 0) + 1
        tested += status == 'works'
        items.append((RANK.get(status, RANK['untested']), -popular, sort_name(name), key, None))
    items.sort(key=lambda item: item[:4])
    first, more = [], []
    for i, (rank, popular, _, key, made) in enumerate(items):
        if i < FIRST_CARDS and made is None:   # a games list one at the top: made here too, so nothing moves
            name, kind, status, _, why = listed_games[key]
            kind = kind if kind in TYPE_COLOURS else 'other'
            made = card(key, name, kind, kind_name(kind, why), art.of(key, name), catalog_status(status, why), '',
                        {'state': '', 'works': int(status == 'works'), 'when': 0, 'p': -popular, 'r': rank})
        if made is not None:
            (first if i < FIRST_CARDS else more).append(made)
    stats = ''.join(f'<button class="stat {cls}" type="button" data-f="{f}" aria-pressed="false"><i></i><b>{n:,}</b>'
                    f'<span>{label}</span></button>'
                    for cls, f, n, label in (('all', '', len(items), 'games listed'), ('ok', 'works', tested, 'community tested'),
                                             ('bad', 'fixing', fixing, 'need fixing'), ('fix', 'fixed', try_again, 'fixed, try again'),
                                             ('wait', 'waiting', waiting, 'waiting for info'),
                                             ('no', 'blocked', blocked, 'can’t be fixed')))
    chips = ''.join(f'<button class="chip" type="button" data-t="{kind}" style="--c:{TYPE_COLOURS[kind]}" aria-pressed="false">'
                    f'<i></i>{html.escape(TYPE_NAMES.get(kind, "PC").split(" · ")[-1])}<small>{n:,}</small></button>'
                    for kind, n in sorted(kinds.items(), key=lambda item: (-item[1], item[0])))
    wall.sort()   # the games most players say work, each once (a PS4 and a PC version can share a picture)
    seen, shown = set(), []
    for _, name, url, raw in wall:
        if url not in seen and norm(name) not in seen:
            seen |= {url, norm(name)}
            shown.append((0, name, url, raw))
    shown = shown[:20] if len(shown) >= 8 else []
    columns = ''.join('<div class="col">' + ''.join(picture('w', url, raw) for _, _, url, raw in shown[i::4]) + '</div>'
                      for i in range(4)) if shown else ''
    releases = fixes.releases() if fixes else {}
    newest = max(releases, key=version, default='')
    body = ''.join(first) or '<p class="none">Nothing listed yet.</p>'
    stamp = art.version() if art else ''
    script = json.dumps({'games': f'/gvr/v1/games.json?v={urllib.parse.quote(stamp)}' if art else '',
                         'names': {**TYPE_NAMES, **{f'other.{why}': name for why, name in OTHER_NAMES.items()}},
                         'colours': TYPE_COLOURS, 'pills': STATUS_PILLS, 'why': WHY,
                         'short': dict(SHORT), 'store': PS_STORE, 'resize': RESIZE, 'first': FIRST_CARDS},
                        separators=(',', ':'), ensure_ascii=False).replace('</', '<\\/')
    return (PAGE.replace('{stats}', stats).replace('{chips}', chips).replace('{wall}', columns)
            .replace('{version}', f' <span class="v">v{html.escape(newest)}</span>' if newest else '')
            .replace('{owner}', '<span class="who">Signed in as theghostonline</span>' if owner else '')
            .replace('{total}', f'{len(items):,}').replace('{works}', f'{tested:,}').replace('{fixing}', str(fixing))
            .replace('{more}', ''.join(more)).replace('{setup}', script).replace('{cards}', body))


GVR_GRADIENT = 'linear-gradient(110deg,#27c3c8,#5aafd8 30%,#a97bb1 55%,#e2557d 78%,#e5922c)'
DISCORD = 'https://discord.gg/PU9Er858Qp'
DISCORD_ICON = ('<svg class="ico" viewBox="0 0 24 24" aria-hidden="true"><path d="M20.317 4.37a19.79 19.79 0 0 0-4.885-1.515.074.074 0 0 0-.079.037c-.21.375-.444.865-.608 1.25a18.27 18.27 0 0 0-5.487 0 12.64 12.64 0 0 0-.617-1.25.077.077 0 0 0-.079-.037A19.74 19.74 0 0 0 3.677 4.37a.07.07 0 0 0-.032.027C.533 9.046-.32 13.58.099 18.057a.082.082 0 0 0 .031.057 19.9 19.9 0 0 0 5.993 3.03.078.078 0 0 0 .084-.028 14.09 14.09 0 0 0 1.226-1.994.076.076 0 0 0-.041-.106 13.11 13.11 0 0 1-1.872-.892.077.077 0 0 1-.008-.128 10.2 10.2 0 0 0 .372-.292.074.074 0 0 1 .077-.01c3.928 1.793 8.18 1.793 12.062 0a.074.074 0 0 1 .078.01c.12.098.246.198.373.292a.077.077 0 0 1-.006.127 12.3 12.3 0 0 1-1.873.892.077.077 0 0 0-.041.107c.36.698.772 1.362 1.225 1.993a.076.076 0 0 0 .084.028 19.84 19.84 0 0 0 6.002-3.03.077.077 0 0 0 .032-.054c.5-5.177-.838-9.674-3.549-13.66a.061.061 0 0 0-.031-.03zM8.02 15.33c-1.183 0-2.157-1.085-2.157-2.419 0-1.333.956-2.419 2.157-2.419 1.21 0 2.176 1.096 2.157 2.42 0 1.333-.956 2.418-2.157 2.418zm7.975 0c-1.183 0-2.157-1.085-2.157-2.419 0-1.333.955-2.419 2.157-2.419 1.21 0 2.176 1.096 2.157 2.42 0 1.333-.946 2.418-2.157 2.418z"/></svg>')

# The site's look (theghostonline.dev's home page): Archivo, the purple brand, glass panels, a glow that takes
# on the colour of what the pointer is on. Fonts and the logo come from the site's own /assets.
PAGE = """<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>Ghost VR compatibility</title>
<meta name="description" content="{total} games listed, {works} community tested, {fixing} need fixing. Sent by players from Ghost VR on their PS5.">
<meta property="og:site_name" content="theghostonline"><meta property="og:title" content="Ghost VR compatibility">
<meta property="og:description" content="{total} games listed, {works} community tested, {fixing} need fixing. Sent by players from Ghost VR on their PS5.">
<meta property="og:image" content="https://theghostonline.dev/assets/img/tiles/ghostvr.png"><meta property="og:url" content="https://theghostonline.dev/gvr/">
<meta name="theme-color" content="#8466ff"><link rel="icon" href="/assets/img/favicon.svg" type="image/svg+xml">
<link rel="preload" href="/assets/fonts/archivo-latin-standard-normal.woff2" as="font" type="font/woff2" crossorigin>
<script>document.documentElement.classList.add('js');
document.addEventListener('load',e=>{const i=e.target;if(i.tagName==='IMG')i.classList.add('in')},true);
document.addEventListener('error',e=>{const i=e.target;if(i.tagName!=='IMG')return;
if(i.dataset.raw&&i.getAttribute('src')!==i.dataset.raw)i.src=i.dataset.raw;else i.classList.add('gone')},true);</script>
<style>
@font-face{font-family:"Archivo";src:url("/assets/fonts/archivo-latin-standard-normal.woff2") format("woff2-variations"),url("/assets/fonts/archivo-latin-standard-normal.woff2") format("woff2");font-weight:100 900;font-stretch:62% 125%;font-display:swap}
@font-face{font-family:"IBM Plex Mono";src:url("/assets/fonts/ibm-plex-mono-latin-500-normal.woff2") format("woff2");font-weight:500;font-display:swap}
@property --wash{syntax:"<color>";inherits:true;initial-value:#8466ff}
:root{--bg:#0b0a12;--nav:#09080f;--panel:#13121c;--ink:#ecebf3;--soft:#cfcde0;--muted:#a3a1b4;--faint:#86839c;
--line:#ffffff12;--line2:#ffffff21;--brand:#8466ff;--ok:#4cc38a;--bad:#ff8a5c;--fix:#a993ff;--wait:#f2c94c;--no:#a3a1b4;--shade:#000;
--display:"Archivo",system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;--mono:"IBM Plex Mono",ui-monospace,SFMono-Regular,Menlo,monospace;
--gvr:GVR_GRADIENT;color-scheme:dark}
@media (prefers-color-scheme:light){:root{--bg:#f6f5fb;--nav:#ffffff;--panel:#ffffff;--ink:#15131f;--soft:#3b3850;--muted:#5e5a77;--faint:#77738f;
--line:#15131f14;--line2:#15131f24;--ok:#1b9a5f;--bad:#dd5a28;--fix:#6c4ef3;--wait:#a87c00;--no:#6b6783;--shade:#3b3466;color-scheme:light}}
*{box-sizing:border-box}html{-webkit-text-size-adjust:100%}
body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.5 var(--display);-webkit-font-smoothing:antialiased;min-height:100vh}
a{color:inherit}button{font:inherit}
.glow{position:fixed;inset:0;z-index:-1;pointer-events:none;transition:--wash .7s ease;
background:radial-gradient(1000px 640px at 8% 38%,color-mix(in srgb,var(--wash) 15%,transparent),transparent 72%),
radial-gradient(900px 520px at 94% -8%,color-mix(in srgb,var(--brand) 16%,transparent),transparent 70%)}
.glow::after{content:"";position:absolute;inset:0;opacity:.5;background-image:url("data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='180' height='180'><filter id='n'><feTurbulence type='fractalNoise' baseFrequency='.85' numOctaves='2' stitchTiles='stitch'/><feColorMatrix values='0 0 0 0 1 0 0 0 0 1 0 0 0 0 1 0 0 0 .06 0'/></filter><rect width='100%25' height='100%25' filter='url(%23n)'/></svg>")}
.wrap{max-width:1200px;margin:0 auto;padding:0 max(16px,env(safe-area-inset-right)) 0 max(16px,env(safe-area-inset-left))}
/* the site's bar */
.nav{position:sticky;top:0;z-index:30;height:52px;display:flex;align-items:center;gap:4px;padding:0 max(14px,env(safe-area-inset-left));
background:color-mix(in srgb,var(--nav) 80%,transparent);-webkit-backdrop-filter:blur(16px) saturate(1.4);backdrop-filter:blur(16px) saturate(1.4);
box-shadow:0 1px 0 var(--line)}
.nav a{display:inline-flex;align-items:center;gap:8px;height:36px;padding:0 12px;border-radius:9px;font-weight:600;font-size:14px;text-decoration:none;color:var(--ink)}
.nav a:hover{background:var(--line)}.nav .logo{padding:0 8px 0 4px}.nav .logo img{width:28px;height:28px;border-radius:8px;display:block}
.nav .who{margin-left:auto;font-size:13px;font-weight:600;color:var(--fix);padding:5px 11px;border-radius:99px;box-shadow:0 0 0 1px color-mix(in srgb,var(--fix) 40%,transparent) inset}
.ico{width:18px;height:18px;flex:none;fill:currentColor}
/* the top: what this is, and a wall of games that work */
.hero{position:relative;overflow:hidden;isolation:isolate}
.hero .wrap{position:relative;z-index:2;display:grid;gap:20px;padding-top:76px;padding-bottom:44px}
.hero .copy{display:grid;gap:18px;max-width:610px}
h1{margin:0;font-family:var(--display);font-weight:800;font-stretch:118%;font-size:clamp(2.5rem,6vw,4.3rem);line-height:.98;letter-spacing:-.022em;text-wrap:balance}
h1 .dot{background:var(--gvr);-webkit-background-clip:text;background-clip:text;color:transparent}
.lead{margin:0;font-size:1.13rem;line-height:1.55;color:var(--soft);max-width:58ch}
.lead.more{font-size:.98rem;color:var(--muted)}
.actions{display:flex;flex-wrap:wrap;gap:10px;margin-top:6px}
.btn{display:inline-flex;align-items:center;gap:8px;height:44px;padding:0 18px;border-radius:12px;font-weight:650;font-size:1rem;text-decoration:none;color:var(--ink);
background:color-mix(in srgb,var(--ink) 7%,transparent);box-shadow:0 0 0 1px color-mix(in srgb,var(--ink) 14%,transparent) inset;transition:background .15s ease}
.btn:hover{background:color-mix(in srgb,var(--ink) 12%,transparent)}
.btn.gvr{color:#fff;text-shadow:0 1px 2px #0000004d;background:var(--gvr);box-shadow:0 1px 0 #ffffff55 inset,-8px 10px 24px -12px #27c3c8,8px 10px 24px -12px #e2557d}
.btn.gvr:hover{filter:brightness(1.08)}.btn .v{font-family:var(--mono);font-size:.8em;font-weight:500;opacity:.9}
.wallbox{position:absolute;z-index:1;top:0;bottom:0;right:0;width:min(66vw,900px);overflow:hidden;pointer-events:none;
-webkit-mask-image:linear-gradient(90deg,transparent,#000 34%),linear-gradient(180deg,#000 52%,transparent 97%);-webkit-mask-composite:source-in;
mask-image:linear-gradient(90deg,transparent,#000 34%),linear-gradient(180deg,#000 52%,transparent 97%);mask-composite:intersect}
.wall{position:absolute;top:-120px;bottom:-120px;right:-50px;display:flex;gap:16px;transform:rotate(-8deg);opacity:.6}
.wall .col{display:flex;flex-direction:column;gap:16px;animation:drift 70s ease-in-out infinite alternate}
.wall .col:nth-child(2n){margin-top:-110px;animation-direction:alternate-reverse}
.wall img{width:156px;aspect-ratio:2/3;object-fit:cover;border-radius:16px;background:var(--panel);box-shadow:0 24px 44px -20px #000}
@keyframes drift{from{transform:translateY(0)}to{transform:translateY(-140px)}}
@media (prefers-reduced-motion:reduce){.wall .col{animation:none}*{transition:none!important}}
/* the counts, which filter */
.stats{display:grid;grid-template-columns:repeat(6,minmax(0,1fr));gap:12px;margin:0 0 18px}
.stat{--s:var(--brand);position:relative;overflow:hidden;text-align:left;cursor:pointer;border:0;color:var(--ink);padding:16px 18px 15px;border-radius:18px;
background:color-mix(in srgb,var(--panel) 84%,transparent);-webkit-backdrop-filter:blur(12px);backdrop-filter:blur(12px);
box-shadow:0 0 0 1px var(--line) inset,0 1px 0 #ffffff0a inset;transition:box-shadow .2s ease,background .2s ease,transform .2s ease}
.stat:hover{box-shadow:0 0 0 1px color-mix(in srgb,var(--s) 40%,transparent) inset;transform:translateY(-1px)}
.stat b{display:block;font-weight:800;font-stretch:114%;font-size:2.1rem;line-height:1.05;letter-spacing:-.02em}
.stat span{color:var(--muted);font-size:.92rem;font-weight:600}
.stat i{position:absolute;right:16px;top:17px;width:9px;height:9px;border-radius:50%;background:var(--s);box-shadow:0 0 12px var(--s)}
.stat.ok{--s:var(--ok)}.stat.bad{--s:var(--bad)}.stat.fix{--s:var(--fix)}.stat.wait{--s:var(--wait)}.stat.no{--s:var(--no)}.stat.all i{display:none}
.stat.on{background:linear-gradient(150deg,color-mix(in srgb,var(--s) 24%,var(--panel)),var(--panel) 75%);
box-shadow:0 0 0 1px color-mix(in srgb,var(--s) 60%,transparent) inset,0 22px 44px -28px var(--s)}
.stat:focus-visible,.chip:focus-visible,.seg button:focus-visible{outline:2px solid var(--brand);outline-offset:2px}
/* search, order and kinds */
.bar{display:flex;flex-wrap:wrap;gap:10px;align-items:center;margin:0 0 12px}
.search{position:relative;flex:1 1 280px}
.search svg{position:absolute;left:15px;top:50%;width:17px;height:17px;transform:translateY(-50%);fill:none;stroke:var(--muted);stroke-width:2;stroke-linecap:round}
.search input{width:100%;height:46px;padding:0 44px 0 43px;border:0;border-radius:14px;background:color-mix(in srgb,var(--panel) 88%,transparent);color:var(--ink);font:inherit;font-size:15px;
box-shadow:0 0 0 1px var(--line2) inset;-webkit-appearance:none;appearance:none}
.search input::placeholder{color:var(--faint)}.search input:focus{outline:none;box-shadow:0 0 0 2px var(--brand) inset}
.search kbd{position:absolute;right:12px;top:50%;transform:translateY(-50%);font:500 12px var(--mono);color:var(--faint);padding:2px 7px;border-radius:6px;box-shadow:0 0 0 1px var(--line2) inset}
.seg{display:inline-flex;padding:4px;gap:2px;border-radius:14px;background:color-mix(in srgb,var(--panel) 88%,transparent);box-shadow:0 0 0 1px var(--line2) inset}
.seg button{border:0;background:none;color:var(--muted);font-weight:650;font-size:14px;height:38px;padding:0 14px;border-radius:10px;cursor:pointer}
.seg button[aria-pressed=true]{background:color-mix(in srgb,var(--ink) 11%,transparent);color:var(--ink)}
.chips{display:flex;flex-wrap:wrap;gap:8px;margin:0 0 26px}
.chip{--c:var(--brand);display:inline-flex;align-items:center;gap:8px;height:36px;padding:0 14px 0 12px;border:0;border-radius:99px;cursor:pointer;
font-weight:650;font-size:13.5px;color:var(--soft);background:color-mix(in srgb,var(--ink) 5%,transparent);box-shadow:0 0 0 1px var(--line) inset;transition:background .15s ease,box-shadow .15s ease}
.chip:hover{background:color-mix(in srgb,var(--c) 12%,transparent)}
.chip i{width:9px;height:9px;border-radius:50%;background:var(--c);box-shadow:0 0 0 1px #00000026 inset,0 0 10px color-mix(in srgb,var(--c) 70%,transparent)}
.chip small{font:500 12px var(--mono);color:var(--faint)}
.chip[aria-pressed=true]{color:var(--ink);background:color-mix(in srgb,var(--c) 18%,transparent);box-shadow:0 0 0 1px color-mix(in srgb,var(--c) 55%,transparent) inset}
/* the games */
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(min(350px,100%),1fr));gap:18px}
.game{--c:var(--brand);position:relative;display:flex;flex-direction:column;padding-bottom:16px;border-radius:20px;overflow:hidden;isolation:isolate;
background:var(--panel);box-shadow:0 18px 40px -30px var(--shade);transition:transform .3s cubic-bezier(.2,.7,.2,1),box-shadow .3s ease}
.game[hidden]{display:none}
.game::after{content:"";position:absolute;inset:0;z-index:4;border-radius:inherit;pointer-events:none;box-shadow:0 0 0 1px var(--line) inset,0 1px 0 #ffffff0d inset;transition:box-shadow .3s ease}
.game:hover{transform:translateY(-3px);box-shadow:0 34px 60px -34px color-mix(in srgb,var(--c) 75%,transparent)}
.game:hover::after{box-shadow:0 0 0 1px color-mix(in srgb,var(--c) 50%,transparent) inset}
.banner{position:relative;height:132px;overflow:hidden;
background:radial-gradient(130% 150% at 0% 0%,color-mix(in srgb,var(--c) 55%,var(--panel)),color-mix(in srgb,var(--c) 12%,var(--panel)) 75%)}
.banner img{position:absolute;object-fit:cover}
.banner .blur{inset:-34px;width:calc(100% + 68px);height:calc(100% + 68px);filter:blur(24px) saturate(1.5);opacity:.8}
.banner .wide{inset:0;width:100%;height:100%;object-position:50% 30%;transition:transform 1s cubic-bezier(.2,.7,.2,1),opacity .5s ease}
.game:hover .banner .wide{transform:scale(1.05)}
.banner::after{content:"";position:absolute;inset:0;
background:linear-gradient(180deg,transparent 28%,color-mix(in srgb,var(--panel) 62%,transparent) 72%,var(--panel)),
linear-gradient(100deg,color-mix(in srgb,var(--c) 22%,transparent),transparent 55%)}
.js img.art,.js img.wide,.js img.blur,.js .wall img{opacity:0;transition:opacity .5s ease}
.js .banner img.blur.in{opacity:.8}.js img.art.in,.js img.wide.in,.js .wall img.in{opacity:1}
img.gone{display:none}
.head{position:relative;z-index:2;display:flex;align-items:flex-end;gap:14px;margin-top:-64px;padding:0 18px}
.cover{position:relative;flex:none;display:grid;place-items:center;overflow:hidden;border-radius:14px;
background:linear-gradient(150deg,color-mix(in srgb,var(--c) 92%,#fff),color-mix(in srgb,var(--c) 45%,#000));
box-shadow:0 0 0 4px var(--panel),0 18px 30px -12px #000000b0}
.cover.tall{width:80px;height:120px}.cover.square{width:98px;height:98px}.cover.wide{width:158px;height:74px}
.cover .art{position:absolute;inset:0;width:100%;height:100%;object-fit:cover}
.cover .mono{font-weight:800;font-stretch:122%;font-size:1.7rem;letter-spacing:-.02em;color:#fff;text-shadow:0 2px 12px #00000059}
.t-ps5vr .cover .mono,.t-mod .cover .mono{color:#0d0c16;text-shadow:none}
.title{flex:1;min-width:0;padding-bottom:3px}
.title h3{margin:0;font-weight:760;font-stretch:106%;font-size:1.1rem;line-height:1.18;letter-spacing:-.005em;
display:-webkit-box;-webkit-line-clamp:2;-webkit-box-orient:vertical;overflow:hidden;overflow-wrap:anywhere}
.kind{display:inline-flex;align-items:center;gap:7px;margin-top:5px;color:var(--muted);font-size:.82rem;font-weight:600}
.kind i{width:8px;height:8px;border-radius:50%;background:var(--c);box-shadow:0 0 0 1px #00000026 inset,0 0 10px color-mix(in srgb,var(--c) 80%,transparent)}
.status{display:flex;flex-wrap:wrap;align-items:center;gap:6px 6px;padding:15px 18px 0}
.pill{--s:var(--brand);display:inline-flex;align-items:center;gap:6px;height:26px;padding:0 11px 0 9px;border-radius:99px;font-size:12.5px;font-weight:700;white-space:nowrap;
color:var(--s);background:color-mix(in srgb,var(--s) 13%,transparent);box-shadow:0 0 0 1px color-mix(in srgb,var(--s) 34%,transparent) inset}
.pill::before{content:"";width:6px;height:6px;border-radius:50%;background:currentColor;box-shadow:0 0 8px currentColor}
.pill.ok{--s:var(--ok)}.pill.bad{--s:var(--bad)}.pill.fix{--s:var(--fix)}.pill.wait{--s:var(--wait)}.pill.no{--s:var(--no)}
.pill.un{--s:var(--muted)}.pill.un::before{box-shadow:none;opacity:.7}
.why{font-size:.83rem;font-weight:600;color:var(--muted);margin-left:2px}
.count{margin:-14px 0 16px;min-height:1.4em;color:var(--muted);font-size:.9rem;font-weight:600}#end{height:1px}
.again{font-size:.83rem;font-weight:650;color:var(--fix);margin-left:2px}
.game[data-state=waiting] .again{color:var(--wait)}
.players{margin-left:auto;display:inline-flex;align-items:center;gap:6px;color:var(--muted);font-size:.83rem;font-weight:600;white-space:nowrap}
.players svg{width:14px;height:14px;fill:currentColor;opacity:.8}
.reports{list-style:none;margin:14px 18px 0;padding:10px 0 0;border-top:1px solid var(--line);display:grid;gap:2px}
.more .reports{margin-top:0;padding-top:0;border:0}
.reports li{display:grid;grid-template-columns:52px minmax(0,1fr) auto;column-gap:10px;padding:5px 0;font-size:.89rem;line-height:1.4}
.reports time{color:var(--faint);font:500 .76rem/1.85 var(--mono)}
.reports .what{color:var(--ink)}
.reports .meta{grid-column:2/4;display:flex;flex-wrap:wrap;gap:5px;margin-top:4px}.reports .meta:empty{display:none}
.reports .app{grid-column:3;grid-row:1;align-self:start;margin-top:1px}
.reports li.fixed .what,.reports li.fix-added .what,.reports li.old .what,.reports li.waiting .what,.reports li.blocked .what{color:var(--muted)}
.app{font:500 .74rem/1.6 var(--mono);color:var(--muted);padding:0 7px;border-radius:6px;background:color-mix(in srgb,var(--ink) 7%,transparent)}
.tag{font-size:.74rem;line-height:1.6;font-weight:650;color:var(--muted);padding:0 8px;border-radius:99px;box-shadow:0 0 0 1px var(--line2) inset}
.tag.fix{color:var(--fix);box-shadow:0 0 0 1px color-mix(in srgb,var(--fix) 42%,transparent) inset}
.tag.ok{color:var(--ok);box-shadow:0 0 0 1px color-mix(in srgb,var(--ok) 42%,transparent) inset}
.tag.wait{color:var(--wait);box-shadow:0 0 0 1px color-mix(in srgb,var(--wait) 42%,transparent) inset}
.tag.no{color:var(--no);box-shadow:0 0 0 1px color-mix(in srgb,var(--no) 42%,transparent) inset}
.reports .ask{flex-basis:100%;color:var(--soft);font-size:.84rem;line-height:1.4}
.logs{display:inline-flex;flex-wrap:wrap;gap:4px 10px}.logs a{font:500 .74rem/1.6 var(--mono);color:var(--fix);text-decoration:none}.logs a:hover{text-decoration:underline}
.more summary{list-style:none;cursor:pointer;margin:2px 18px 0 80px;padding:4px 0;width:max-content;color:var(--fix);font-size:.85rem;font-weight:650}
.more summary::-webkit-details-marker{display:none}.more summary::after{content:" +";}.more[open] summary::after{content:" \\2212"}
.more summary:hover{text-decoration:underline}
.none{margin:40px 0;text-align:center;color:var(--muted);font-size:1.05rem}
.foot{display:flex;flex-wrap:wrap;align-items:center;gap:6px 20px;margin-top:64px;padding:26px 0 calc(40px + env(safe-area-inset-bottom));border-top:1px solid var(--line);color:var(--muted);font-size:.92rem}
.foot img{width:22px;height:22px;border-radius:6px}.foot a{text-decoration:none;font-weight:600}.foot a:hover{color:var(--ink)}
.foot .home{display:inline-flex;align-items:center;gap:9px;color:var(--ink)}
@media (max-width:1180px){.wallbox{width:min(60vw,700px)}.wall{opacity:.42}}
@media (max-width:980px){.stats{grid-template-columns:repeat(3,minmax(0,1fr))}}
@media (max-width:860px){.wallbox{width:100%}.wall{right:-25%;opacity:.3}.hero .wrap{padding-top:52px}}
@media (max-width:620px){.stats{grid-template-columns:repeat(2,minmax(0,1fr));gap:10px}.stat{padding:13px 15px}.stat b{font-size:1.75rem}
.search kbd{display:none}.seg{width:100%}.seg button{flex:1}.nav .hide{display:none}.lead{font-size:1.05rem}
.wallbox{-webkit-mask-image:linear-gradient(180deg,#000,transparent 70%);mask-image:linear-gradient(180deg,#000,transparent 70%)}.wall{opacity:.16}
.hero .wrap{padding-top:40px;padding-bottom:32px}.btn{height:42px;padding:0 15px}.head{padding:0 16px}.status{padding:14px 16px 0}.reports{margin:14px 16px 0}}
</style></head><body><div class="glow" id="glow"></div>
<nav class="nav"><a class="logo" href="/" aria-label="theghostonline"><img src="/assets/img/logo.svg" alt=""></a>
<a href="https://github.com/theghostonline1">GitHub</a><a class="hide" href="REPO_URL">Ghost VR</a><a href="DISCORD_URL" rel="noopener">Discord</a>{owner}</nav>
<header class="hero"><div class="wallbox" aria-hidden="true"><div class="wall">{wall}</div></div><div class="wrap"><div class="copy">
<h1>Ghost VR compatibility<span class="dot">.</span></h1>
<p class="lead">Every game the Ghost VR app lists, with what players sent from their PS5. Community tested means players say it plays in the headset. A problem is listed here so it can be fixed. The logs that come with a report are private. Only the developer can read them.</p>
<p class="lead more">When an update fixes it, the game says which version to try. After that, a report only counts when it comes from the newest Ghost VR. Waiting for info means a new report would help: the logs didn't show the cause yet and a newer version logs more, or there's something to try first (the report says what). Can't be fixed means it's outside what Ghost VR can change, and the report says why.</p>
<div class="actions"><a class="btn gvr" href="REPO_URL/releases">Ghost VR{version}</a><a class="btn" href="MANUAL_URL">Manual</a>
<a class="btn" href="DISCORD_URL" rel="noopener">DISCORD_ICONJoin the Discord</a></div></div></div></header>
<main class="wrap">
<div class="stats" role="group" aria-label="Show">{stats}</div>
<div class="bar"><label class="search"><svg viewBox="0 0 24 24" aria-hidden="true"><circle cx="10.5" cy="10.5" r="6.5"/><path d="m15.5 15.5 5 5"/></svg>
<input id="q" type="search" placeholder="Find a game" autocomplete="off" spellcheck="false" aria-label="Find a game"><kbd>/</kbd></label>
<div class="seg" role="group" aria-label="Order"><button type="button" data-o="first" aria-pressed="true">Tested first</button><button type="button" data-o="name" aria-pressed="false">A to Z</button><button type="button" data-o="new" aria-pressed="false">Newest reports</button></div></div>
<div class="chips" role="group" aria-label="Kind">{chips}</div><p class="count" id="count" aria-live="polite"></p>
<div class="grid" id="grid">{cards}</div><template id="more">{more}</template><div id="end" aria-hidden="true"></div><p class="none" id="none" hidden>No game matches that.</p>
<footer class="foot"><a class="home" href="/"><img src="/assets/img/logo.svg" alt="">theghostonline</a><a href="REPO_URL">Source</a>
<a href="MANUAL_URL">Manual</a><a href="DISCORD_URL" rel="noopener">Discord</a></footer></main>
<script id="setup" type="application/json">{setup}</script>
<script>(()=>{
const S=JSON.parse(document.getElementById('setup').textContent),grid=document.getElementById('grid'),q=document.getElementById('q'),
none=document.getElementById('none'),count=document.getElementById('count'),glow=document.getElementById('glow'),end=document.getElementById('end'),
F={works:1,fixing:1,fixed:1,waiting:1,blocked:1},RANK={works:1,untested:3,fails:4,parked:4},STEP=60,items=[],byKey=new Map();
let filter=F[location.hash.slice(1)]?location.hash.slice(1):'',kind='',order='first',shown=S.first,list=[],loaded=!S.games,timer=0;
// the same order and search as the server's (sort_name) and the app's (fold)
const fold=s=>String(s).normalize('NFKD').toLowerCase().replace(/[^a-z0-9]+/g,''),az=s=>s.replace(/^[^a-z0-9]+/,'')||s,
cmp=(x,y)=>x<y?-1:x>y?1:0,ORD={first:(a,b)=>a.r-b.r||b.p-a.p||cmp(a.a,b.a)||cmp(a.k,b.k),name:(a,b)=>cmp(a.a,b.a)||cmp(a.k,b.k),
new:(a,b)=>b.when-a.when||a.r-b.r||b.p-a.p||cmp(a.a,b.a)||cmp(a.k,b.k)};
const add=it=>{items.push(it);byKey.set(it.k,it)};
for(const el of [...grid.querySelectorAll('.game'),...document.getElementById('more').content.querySelectorAll('.game')]){const d=el.dataset;
add({k:d.k,f:fold(d.name),a:az(d.name),t:d.type,st:d.state,w:d.works==='1',when:+d.when,p:+d.p,r:+d.r,el})}
// a games list card, as the server makes one (card)
const esc=s=>String(s).replace(/[&<>"']/g,c=>'&#'+c.charCodeAt(0)+';'),long=u=>!u?'':/^https?:/.test(u)?u:(S.short[u[0]]||'')+u.slice(1),
sized=(u,w)=>u.startsWith(S.store)?`${u}?w=${w}&thumb=false`:`${S.resize}url=${encodeURIComponent(u.includes('://')?u.slice(u.indexOf('://')+3):u).replace(/%2F/g,'/').replace(/%3A/g,':')}&w=${w}&output=webp&q=80`,
pic=(c,u,raw)=>`<img class="${c}" src="${esc(u)}" data-raw="${esc(raw||'')}" alt="" loading="lazy" decoding="async">`,
initials=n=>(n.match(/[\\p{L}\\p{N}]+/gu)||[]).slice(0,2).map(w=>w[0]).join('').toUpperCase()||'?',SHAPE={t:'tall',s:'square',w:'wide'};
function make(it){const kind=it.t,label=kind==='other'?(S.names['other.'+it.why]||S.names.other):(S.names[kind]||''),
cover=long(it.c),wide=long(it.wd),shape=SHAPE[it.sh]||'tall';let banner='',art='',box='square';
if(cover){box=shape;const u=sized(cover,shape!=='wide'?240:320);banner+=pic('blur',u,cover);art=pic('art',u,cover)}
if(wide)banner+=pic('wide',sized(wide,720),wide);
const status=(S.pills[it.s]||S.pills.untested)+(it.s==='parked'&&S.why[it.why]?`<small class="why">${esc(S.why[it.why])}</small>`:''),
t=document.createElement('template');
t.innerHTML=`<article class="game t-${kind}" data-k="${esc(it.k)}" data-name="${esc(it.n.toLowerCase())}" data-type="${kind}" style="--c:${S.colours[kind]}">`+
`<div class="banner">${banner}</div><div class="head"><div class="cover ${box}"><span class="mono" aria-hidden="true">${esc(initials(it.n))}</span>${art}</div>`+
`<div class="title"><h3>${esc(it.n)}</h3><span class="kind"><i></i>${esc(label)}</span></div></div><div class="status">${status}</div></article>`;
return t.content.firstElementChild}
const el=it=>it.el||(it.el=make(it));
const press=(sel,attr,val)=>{for(const b of document.querySelectorAll(sel))b.setAttribute('aria-pressed',b.dataset[attr]===val)};
function render(reset){const words=q.value.split(/\\s+/).map(fold).filter(Boolean);
list=items.filter(it=>(!kind||it.t===kind)&&(!filter||(filter==='works'?it.w:it.st===filter))&&words.every(w=>it.f.includes(w))).sort(ORD[order]);
if(reset)shown=S.first;grid.replaceChildren(...list.slice(0,shown).map(el));
none.hidden=list.length>0||!loaded;count.textContent=loaded?`${list.length.toLocaleString('en')} ${list.length===1?'game':'games'}`:'Loading every game…';
press('.stat','f',filter);press('.chip','t',kind);press('.seg button','o',order);
for(const s of document.querySelectorAll('.stat'))s.classList.toggle('on',s.dataset.f===filter);more()}
// more cards as the end of the list comes near; none before the whole list is here, so nothing moves
function more(){if(!loaded||shown>=list.length||end.getBoundingClientRect().top>innerHeight+1600)return;
grid.append(...list.slice(shown,shown+STEP).map(el));shown+=STEP;requestAnimationFrame(more)}
if('IntersectionObserver'in window)new IntersectionObserver(e=>{if(e[0].isIntersecting)more()},{rootMargin:'1600px 0px'}).observe(end);
addEventListener('scroll',()=>{clearTimeout(timer);timer=setTimeout(more,120)},{passive:true});
document.querySelector('.stats').addEventListener('click',e=>{const b=e.target.closest('.stat');if(!b)return;
filter=b.dataset.f===filter?'':b.dataset.f;history.replaceState(null,'',filter?'#'+filter:location.pathname+location.search);render(true)});
document.querySelector('.chips').addEventListener('click',e=>{const b=e.target.closest('.chip');if(!b)return;kind=b.dataset.t===kind?'':b.dataset.t;render(true)});
document.querySelector('.seg').addEventListener('click',e=>{const b=e.target.closest('button');if(!b)return;order=b.dataset.o;render(true)});
let typing=0;q.addEventListener('input',()=>{clearTimeout(typing);typing=setTimeout(()=>render(true),90)});
addEventListener('keydown',e=>{if(e.key==='/'&&document.activeElement!==q){e.preventDefault();q.focus()}else if(e.key==='Escape'&&document.activeElement===q){q.value='';render(true);q.blur()}});
grid.addEventListener('pointerover',e=>{const c=e.target.closest('.game');if(c)glow.style.setProperty('--wash',c.style.getPropertyValue('--c'))});
grid.addEventListener('pointerleave',()=>glow.style.removeProperty('--wash'));
render(false);
if(S.games)fetch(S.games).then(r=>{if(!r.ok)throw r.status;return r.json()}).then(d=>{for(const g of d.games){if(byKey.has(g[0]))continue;
const t=S.colours[g[2]]?g[2]:'other';add({k:g[0],n:g[1],f:fold(g[1]),a:az(g[1].toLowerCase()),t,s:g[3],p:g[4]||0,why:g[5],c:g[6],sh:g[7],wd:g[8],
st:'',w:g[3]==='works',when:0,r:RANK[g[3]]??3,el:null})}}).catch(()=>{}).finally(()=>{loaded=true;render(false)})
})();</script></body></html>""".replace('GVR_GRADIENT', GVR_GRADIENT).replace('DISCORD_URL', DISCORD).replace('DISCORD_ICON', DISCORD_ICON) \
    .replace('REPO_URL', REPO).replace('MANUAL_URL', MANUAL)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--data', required=True)
    ap.add_argument('--port', type=int, default=8791)
    ap.add_argument('--fixes-repo', default=REPO)
    ap.add_argument('--takeback')
    ap.add_argument('--console', default='')
    ap.add_argument('--works')
    ap.add_argument('--fixed', help='the release that fixed --reports, or - for not fixed')
    ap.add_argument('--reports', default='', help='report ids, comma separated')
    ap.add_argument('--waiting', help='the release whose logs would answer --reports (a new report asked for), or - to clear')
    ap.add_argument('--ask', default='', help='with --waiting: what the player is asked to do first, shown on the page')
    ap.add_argument('--blocked', help='why Ghost VR can\'t fix --reports, shown on the page, or - to clear')
    ap.add_argument('--hide', action='store_true', help='take --reports off the public list')
    ap.add_argument('--unhide', action='store_true', help='put --reports back on the public list')
    ap.add_argument('--forgejo', default='127.0.0.1:3000', help='the Forgejo that says who is signed in')
    ap.add_argument('--fixes-every', type=float, default=FIX_EVERY)
    ap.add_argument('--steam-api', default=STEAM_API, help='Steam\'s store API, for games\' pictures')
    ap.add_argument('--github-api', default=GITHUB, help='where the mods\' releases are asked for')
    ap.add_argument('--github-raw', default='https://raw.githubusercontent.com')
    ap.add_argument('--github-git', default='https://github.com')
    ap.add_argument('--desk-every', type=float, default=30, help='seconds between looks at what makers sent in')
    ap.add_argument('--no-art-check', action='store_true', help='don\'t fetch the pictures to see they are there')
    ap.add_argument('--discord', help='JSON {token, review, public, owner, tickets} and, for the mods, {guild, key, channels, roles}: the bot and its places')
    ap.add_argument('--discord-api', default='https://discord.com/api/v10')
    ap.add_argument('--showcase-every', type=float, default=20)
    ap.add_argument('--showcase-budget', type=int, default=SHOWCASE_BUDGET)
    ap.add_argument('--disk-floor', type=int, default=DISK_FLOOR >> 20,
                    help='MB of the disk that clips and eboots leave free (0: no floor)')
    ap.add_argument('--cloud', default='', help='rclone path the big files move to (gdrive:theghostonline/ghost-vr); '
                    'empty: they stay here')
    ap.add_argument('--rclone', default=shutil.which('rclone') or 'rclone')
    ap.add_argument('--cloud-every', type=float, default=60)
    ap.add_argument('--ffmpeg', default=shutil.which('ffmpeg') or '', help='makes the clips\' previews; empty: none')
    a = ap.parse_args()
    store = Store(a.data)
    if a.works:
        print('\n'.join(store.works_by(a.works)) or 'no one')
        return
    if a.takeback:
        if a.console and not re.fullmatch(r'[0-9a-f]{6,64}', a.console):
            raise SystemExit('--console takes 6 or more hex digits of the hash --works shows')
        print(f'{store.takeback(a.takeback, a.console)} removed')
        return
    if a.hide or a.unhide:
        ids = [int(i) for i in a.reports.split(',') if i.strip()]
        if not ids:
            raise SystemExit('--hide/--unhide needs --reports')
        print(f'{store.hide(ids, a.hide)} {"hidden" if a.hide else "shown"}')
        return
    if a.fixed:
        if a.fixed != '-' and not version(a.fixed):
            raise SystemExit('--fixed takes a release like 0.9.4, or - to clear')
        ids = [int(i) for i in a.reports.split(',') if i.strip()]
        if not ids:
            raise SystemExit('--fixed needs --reports')
        print(f'{store.mark_fixed("" if a.fixed == "-" else ".".join(map(str, version(a.fixed))), ids)} marked')
        return
    if a.waiting:
        if a.waiting != '-' and not version(a.waiting):
            raise SystemExit('--waiting takes a release like 0.9.12, or - to clear')
        ids = [int(i) for i in a.reports.split(',') if i.strip()]
        if not ids:
            raise SystemExit('--waiting needs --reports')
        print(f'{store.mark_waiting("" if a.waiting == "-" else ".".join(map(str, version(a.waiting))), ids, a.ask)} waiting')
        return
    if a.blocked:
        ids = [int(i) for i in a.reports.split(',') if i.strip()]
        if not ids:
            raise SystemExit('--blocked needs --reports')
        print(f'{store.mark_blocked("" if a.blocked == "-" else a.blocked, ids)} blocked')
        return
    fixes = Fixes(a.data, a.fixes_repo, a.fixes_every)
    threading.Thread(target=fixes.run, daemon=True).start()
    art = Art(a.data, a.fixes_repo, fixes, a.steam_api, a.fixes_every, check=not a.no_art_check)
    threading.Thread(target=art.run, args=(store,), daemon=True).start()
    showcase = Showcase(store, a.showcase_budget, a.disk_floor << 20)
    eboots = Eboots(store, floor=a.disk_floor << 20)
    mods = Mods(a.data, fixes, art, store.works, Stats(a.data, a.github_api), store.mod_results)
    threading.Thread(target=mods.run, daemon=True).start()
    if a.cloud:
        showcase.cloud = eboots.cloud = Cloud(store, a.cloud, a.rclone)
        threading.Thread(target=Mover(showcase.cloud, showcase, eboots, a.cloud_every).run, daemon=True).start()
    else:
        print('cloud: none, big files stay on this disk', flush=True)
    ffprobe = shutil.which('ffprobe', path=os.path.dirname(a.ffmpeg) or None) if a.ffmpeg else None
    if a.ffmpeg and ffprobe:
        threading.Thread(target=Previewer(showcase, a.ffmpeg, ffprobe, min(10, a.showcase_every)).run, daemon=True).start()
    else:
        print('showcase: no ffmpeg, posts link the clips themselves', flush=True)
    conf = None
    try:
        conf = json.loads(Path(a.discord).read_text()) if a.discord else None
    except (OSError, ValueError) as error:   # works and reports go on; clips wait in review until it's fixed
        print(f'showcase: can’t read {a.discord}: {error}', flush=True)
    discord = Discord(conf, a.discord_api) if conf else None
    # What makers send in (gvr_desk.py). Without its channels in the settings it checks and waits, and posts nothing.
    mods.desk = Desk(a.data, mods, fixes, art, discord if conf and conf.get('channels') else None, conf, a.github_api, a.github_raw, a.github_git,
                     a.ffmpeg, a.disk_floor << 20, store)
    mods.desk.rules = Rules(a.data, lambda: standings(store, fixes, art), mods.desk.discord, conf)
    threading.Thread(target=mods.desk.run, args=(a.desk_every,), daemon=True).start()
    threading.Thread(target=mods.desk.rules.run, daemon=True).start()
    if conf:
        announcer = Announcer(showcase, discord, a.showcase_every)
        threading.Thread(target=announcer.run, daemon=True).start()
    else:
        print('showcase: no Discord settings, clips wait in review', flush=True)
    print(f'serving {len(store.works())} working games, {len(store.reports())} reports, '
          f'{len(showcase.with_state("review", "approved", "public"))} clips on 127.0.0.1:{a.port}', flush=True)
    host, port = a.forgejo.rsplit(':', 1)
    ThreadingHTTPServer(('127.0.0.1', a.port), make_handler(store, Limits(), fixes, showcase, Admin(host, int(port)), eboots, art, mods)).serve_forever()


if __name__ == '__main__':
    main()
