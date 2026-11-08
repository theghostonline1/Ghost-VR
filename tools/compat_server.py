#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""What players say about each game, sent from Ghost VR on the console: the games that work and the
ones that need fixing. The logs of the run that went wrong are private: only the theghostonline account
reads them, signed in on theghostonline.dev (the session cookie) or with its API token.

usage: compat_server.py --data <folder> [--port 8791] [--fixes-repo <Forgejo repo URL>] [--discord <bot.json>]
       compat_server.py --data <folder> --takeback <key> [--console <hash prefix>]   take a false Works back
       compat_server.py --data <folder> --works <key>                                 who said it works (hashes)
       compat_server.py --data <folder> --fixed <version> --reports 10,11            a release fixed these reports
       compat_server.py --data <folder> --fixed - --reports 10                       not fixed after all
       compat_server.py --data <folder> --hide --reports 80                          off the public list (kept for the owner)
       compat_server.py --data <folder> --unhide --reports 80                        back on it

  GET  /gvr/                                     the list as a page
  GET  /gvr/v1/works.json                        {schema, games: {key: consoles}}
  POST /gvr/v1/works?key=steam:450390&console=<id>&name=The%20Lab&type=openvr  it works on a console
  POST /gvr/v1/report                            JSON {key, name, type, problem, console, app, logs}
  DELETE /gvr/v1/reports/<id>?console=<id>       the sender takes its own report down (logs too)
  GET  /gvr/v1/reports.json                      every report, newest first, without the logs, with the
                                                 release that fixed it (fixed_in) once there is one
                                                 (hidden ones only for the owner, marked hidden)
  GET  /gvr/v1/reports/<id>/<log name>           one log of a report, as text: owner only (theghostonline's
                                                 Forgejo session cookie, or Authorization: token <its token>)
  PUT  /gvr/v1/eboots/<sha256>/data?offset=N     X-Token; the next part of a PS4 game's eboot.bin, when a
                                                 report's answer asked for it ({eboot: {url, token, received,
                                                 bytes, chunk}}; {eboot: {kept: true}} when it is here already)
  GET  /gvr/v1/eboots/<sha256>.bin               that eboot.bin, whole and checked: owner only (as the logs)
  GET  /gvr/v1/fixes.json                        {schema, version, gamedata, modrecipes, uevrpacks}: the
                                                 community fixes as merged on the public repo's main branch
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
the owner, with ✅ and ❌ on it, made once ffmpeg has the clip's preview. ✅ from the owner posts it in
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
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

RATE_WINDOW = 3600
RATE_MAX = {'works': 30, 'report': 10, 'showcase': 20}   # per client per hour
KEY = re.compile(r'(steam|ps4|ps5|vive|meta|quest|mod|pc):[\w.-]{1,80}')   # the catalog's keys; pc: a game the player added by name
CONSOLE = re.compile(r'[0-9a-f]{32}')
LOG_NAME = re.compile(r'[\w.-]{1,40}')
MAX_BODY = 3 * 1024 * 1024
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
PC = ('openvr', 'openxr', 'uevr', 'refw', 'realvr', 'mod', 'other')
NEEDS = {kind: ('session.log', 'tile entry:') for kind in PC}
NEEDS['psvr'] = ('agent.log', 'PS VR game:')
TYPE_NAMES = {'psvr': 'PS4 · PS VR', 'openvr': 'PC · SteamVR', 'openxr': 'PC · OpenXR', 'uevr': 'PC · UEVR',
              'refw': 'PC · REFramework', 'realvr': 'PC · R.E.A.L. VR', 'mod': 'PC · VR mod', 'other': 'PC'}

SHOWCASE_MAX = 600 * 1024 * 1024
SHOWCASE_SECONDS = 15 * 60
SHOWCASE_BUDGET = 4 * 1024 ** 3   # clips on disk, waiting or posted; the disk has about 6 GB free
SHOWCASE_PER_DAY = 6              # per console
SHOWCASE_CHUNK = 8 * 1024 * 1024     # the most a part may hold (apps that started with 8 MB parts resume with them)
SHOWCASE_PART = 2 * 1024 * 1024      # what a new upload is told: a slow uplink loses less when a part breaks
SHOWCASE_STALE = 24 * 3600        # an upload that stops for this long is dropped
SHOWCASE_TYPES = set(NEEDS)
SITE = 'https://theghostonline.dev'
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
EBOOTS_BUDGET = 1536 * 1024 ** 2   # beside the showcase's 4 GB on a disk with about 6 GB free
EBOOT_STALE = 7 * 24 * 3600        # a part-sent eboot nobody carries on with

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
            self.db.execute('CREATE TABLE IF NOT EXISTS showcase (id TEXT PRIMARY KEY, token TEXT, console TEXT, '
                            'key TEXT, name TEXT, type TEXT, title TEXT, clip TEXT, bytes INTEGER, seconds REAL, '
                            'app TEXT, added INTEGER, state TEXT, review_msg TEXT, public_msg TEXT)')
            self.db.commit()

    def add_works(self, key, console, name, kind):
        with self.lock:
            cur = self.db.execute('INSERT OR IGNORE INTO works VALUES (?, ?, ?)', (key, _hash(console), int(time.time())))
            if name:
                self.db.execute('INSERT OR REPLACE INTO names VALUES (?, ?, ?)', (key, name, kind))
            self.db.commit()
            return cur.rowcount == 1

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
            cur = self.db.execute('INSERT INTO reports (key, name, type, problem, app, console, added, logs, fixes) '
                                  'VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)',
                                  (report['key'], report['name'], report['type'], report['problem'], report['app'],
                                   _hash(report['console']), int(time.time()), ','.join(sorted(logs)), report['fixes']))
            self.db.commit()
            rid = cur.lastrowid
        (self.logs / f'{rid}.json.gz').write_bytes(gzip.compress(json.dumps(logs).encode(), 6))
        return rid

    def reports(self, hidden=False):
        """Every report, newest first; hidden ones (taken off the public list) only when asked for."""
        with self.lock:
            rows = self.db.execute('SELECT id, key, name, type, problem, app, added, logs, fixes, fixed_in, hidden, waiting '
                                   'FROM reports ' + ('' if hidden else 'WHERE NOT hidden ') +
                                   'ORDER BY id DESC').fetchall()
        out = []
        for r in rows:
            report = {'id': r[0], 'key': r[1], 'name': r[2], 'type': r[3], 'problem': r[4], 'app': r[5], 'added': r[6],
                      'logs': r[7].split(',') if r[7] else [], 'fixes': r[8] or '', 'fixed_in': r[9] or '',
                      'waiting': r[11] or ''}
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
            try:
                (self.logs / f'{rid}.json.gz').unlink()
            except OSError:
                pass
        return gone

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

    def mark_waiting(self, version, ids):
        """Marks reports as waiting for a new report from a release that logs what they didn't show ('' clears it).
        Returns how many there were."""
        with self.lock:
            cur = self.db.executemany('UPDATE reports SET waiting = ? WHERE id = ?', [(version or None, i) for i in ids])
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


def check_report(body):
    """The report as stored, or the reason it is refused."""
    if not isinstance(body, dict):
        return None, 'not a report'
    key, kind, problem = body.get('key', ''), body.get('type', ''), body.get('problem', '')
    if not isinstance(key, str) or not KEY.fullmatch(key):
        return None, 'unknown game'
    if not isinstance(body.get('console'), str) or not CONSOLE.fullmatch(body['console']):
        return None, 'console required'
    if kind not in NEEDS:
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
    # A stopped install has no run yet: the app's log line for that job is the proof.
    need, proof = ('app.log', f' {key}: ') if problem == 'install' else NEEDS[kind]
    if proof not in clean.get(need, ''):
        return None, f'the report needs {need} from a run of this game'
    name = str(body.get('name', ''))[:120]
    app = str(body.get('app', ''))[:20]
    fixes = str(body.get('fixes', ''))[:40]
    return {'key': key, 'name': name, 'type': kind, 'problem': problem, 'console': body['console'], 'app': app,
            'fixes': fixes}, clean


FIX_FILES = ('gamedata', 'modrecipes', 'uevrpacks')
FIX_PATH = 'app/ghost-vr/src/data'
FIX_EVERY = 300


def version(text):
    """'0.9.4' from an app version or a tag like v0.9.4-beta, as numbers; None when there is none."""
    m = re.search(r'(\d+)\.(\d+)\.(\d+)', text or '')
    return tuple(int(part) for part in m.groups()) if m else None


class Fixes:
    """The community fixes file, rebuilt from the repo's main branch every few minutes. The last good
    build is kept on disk, so a Forgejo restart never empties it. So are the times games' entries changed
    and the app's releases with their dates, which say which reports a fix covers."""
    def __init__(self, folder, repo, every=FIX_EVERY):
        self.path = Path(folder) / 'fixes.json'
        self.changes_path = Path(folder) / 'fix-changes.json'
        self.releases_path = Path(folder) / 'releases.json'
        self.repo = repo.rstrip('/')
        self.every = every
        self.lock = threading.Lock()
        self.data = self._load(self.path, {'schema': 1, 'version': '', **{name: {} for name in FIX_FILES}})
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

    def changed(self):
        with self.lock:
            return dict(self.changes)

    def releases(self):
        with self.lock:
            return dict(self.release_dates)

    def _fetch(self, url):
        with urllib.request.urlopen(url, timeout=20) as response:
            return json.loads(response.read(8 * 1024 * 1024))

    def refresh(self):
        owner_repo = urllib.parse.urlparse(self.repo).path.strip('/')
        base = self.repo[:-len(owner_repo)].rstrip('/')
        sha = self._fetch(f'{base}/api/v1/repos/{owner_repo}/branches/main')['commit']['id']
        if sha == self.get().get('commit'):
            return False
        built = {'schema': 1, 'version': sha[:12], 'commit': sha}
        for name in FIX_FILES:
            data = self._fetch(f'{self.repo}/raw/commit/{sha}/{FIX_PATH}/{name}.json')
            if not isinstance(data, dict):
                raise ValueError(f'{name}.json is not an object')
            built[name] = data
        old = self.get()
        changes = self.changed()
        if old.get('commit'):   # the first build is where the record starts, not a change
            now = int(time.time())
            for name in FIX_FILES:
                before, after = old.get(name, {}), built[name]
                changes.update({key: now for key in before.keys() | after.keys() if before.get(key) != after.get(key)})
        self._save(self.path, built)
        self._save(self.changes_path, changes)
        with self.lock:
            self.data, self.changes = built, changes
        print(f'fixes {sha[:12]}', flush=True)
        return True

    def refresh_releases(self):
        owner_repo = urllib.parse.urlparse(self.repo).path.strip('/')
        base = self.repo[:-len(owner_repo)].rstrip('/')
        dates = {}
        for release in self._fetch(f'{base}/api/v1/repos/{owner_repo}/releases?limit=50'):
            number = version(release.get('tag_name', ''))
            if number and not release.get('draft') and release.get('published_at'):
                stamp = datetime.fromisoformat(release['published_at'].replace('Z', '+00:00')).timestamp()
                dates['.'.join(map(str, number))] = int(stamp)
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


class Showcase:
    """The clips: a row each in compat.db and the file in <data>/showcase. States: uploading, review (on
    disk, waiting for the owner), approved (✅, to be posted), public, removing (to be taken off Discord
    and deleted), removed."""
    FIELDS = ('id', 'token', 'console', 'key', 'name', 'type', 'title', 'clip', 'bytes', 'seconds', 'app', 'added',
              'state', 'review_msg', 'public_msg')

    def __init__(self, store, budget=SHOWCASE_BUDGET):
        self.store = store
        self.folder = store.folder / 'showcase'
        self.folder.mkdir(exist_ok=True)
        self.budget = budget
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

    def has_preview(self, row):
        return self.preview_path(row).exists()

    def previewed(self, row):
        """Whether the preview is made or won't be, so the clip can be posted."""
        return not self.ffmpeg or row['id'] in self.no_preview or self.has_preview(row)

    def received(self, row):
        try:
            return self.path(row).stat().st_size
        except OSError:
            return 0

    def used(self):
        return sum(r['bytes'] for r in self._rows("WHERE state NOT IN ('removed')"))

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
        mine = self._rows("WHERE console = ? AND state != 'removed'", (_hash(console),))
        if any(r['title'] == title and r['clip'] == clip for r in mine):
            return None, 'this clip was sent already'
        if sum(1 for r in mine if r['added'] > time.time() - 86400) >= SHOWCASE_PER_DAY:
            return None, f'{SHOWCASE_PER_DAY} clips a day per console, try again tomorrow'
        if self.used() + size > self.budget:
            return None, 'the showcase is full for now, try again later'
        sid, token = secrets.token_hex(8), secrets.token_hex(16)
        row = {'id': sid, 'token': _hash(token), 'console': _hash(console), 'key': key, 'name': str(body.get('name', ''))[:120],
               'type': kind, 'title': title, 'clip': clip, 'bytes': size, 'seconds': float(seconds),
               'app': str(body.get('app', ''))[:20], 'added': int(time.time()), 'state': 'uploading',
               'review_msg': None, 'public_msg': None}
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
        self.set(row['id'], state='review')
        return None

    def remove_file(self, row):
        for path in (self.path(row), self.preview_path(row)):
            try:
                path.unlink()
            except FileNotFoundError:
                pass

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

    def __init__(self, store, budget=EBOOTS_BUDGET):
        self.folder = store.folder / 'eboots'
        self.folder.mkdir(exist_ok=True)
        self.budget = budget
        self.lock = threading.Lock()
        self.tokens = {}   # sha256 -> (hashed token, bytes, title): the upload going on for each

    def path(self, sha):
        return self.folder / f'{sha}.bin'

    def part(self, sha):
        return self.folder / f'{sha}.part'

    def used(self):
        return sum(p.stat().st_size for p in self.folder.iterdir() if p.suffix in ('.bin', '.part'))

    def received(self, sha):
        try:
            return self.part(sha).stat().st_size
        except OSError:
            return 0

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
        if self.path(sha).exists():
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
        if (self.showcase.get(row['id']) or {}).get('state') not in ('review', 'approved', 'public'):
            out.unlink(missing_ok=True)   # removed while it was being made
            return
        print(f'showcase {row["id"]} preview {out.stat().st_size >> 20} MB in {time.time() - started:.0f} s', flush=True)

    def run(self):
        while True:
            for row in self.showcase.with_state('review', 'approved', 'public'):
                if not self.showcase.previewed(row):
                    self.make(row)
            time.sleep(self.every)


class Discord:
    """The bot's REST calls. Rate limits and server errors are waited out; anything else raises."""
    def __init__(self, conf, api='https://discord.com/api/v10'):
        self.token, self.api = conf['token'], api.rstrip('/')
        self.review, self.public, self.owner = conf['review'], conf['public'], conf['owner']
        self.tickets = conf.get('tickets')

    def call(self, method, path, body=None):
        for attempt in range(5):
            req = urllib.request.Request(self.api + path, method=method,
                                         data=json.dumps(body).encode() if body is not None else None,
                                         headers={'Authorization': f'Bot {self.token}', 'Content-Type': 'application/json',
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
        return any(u['id'] == self.discord.owner for u in users or [])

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


def make_handler(store, limits, fixes, showcase, admin=None, eboots=None):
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

        def send(self, code, body, kind='application/json', private=False):
            data = body if isinstance(body, bytes) else (json.dumps(body, separators=(',', ':')).encode()
                                                        if kind == 'application/json' else body.encode())
            self.send_response(code)
            self.send_header('Content-Type', kind if kind != 'text/html' else 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(data)))
            # What the owner sees differs from the public's, so it is never cached anywhere.
            self.send_header('Cache-Control', 'no-store' if self.command == 'POST' or private else 'public, max-age=60')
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
            if self.command in ('GET', 'HEAD'):
                if u.path in ('/gvr', '/gvr/'):
                    owner = self.is_admin()
                    return self.send(200, page(store, fixes, owner), 'text/html', private=owner)
                if u.path == '/gvr/v1/works.json':
                    return self.send(200, {'schema': 1, 'games': store.works()})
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
                        return self.video(showcase.path(row), m.group(2))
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
                    return self.file(eboots.path(m.group(1)))
                m = re.fullmatch(r'/gvr/v1/reports/(\d+)/([\w.-]+)', u.path)
                if m:
                    if not self.is_admin():
                        return self.send(403, {'ok': False, 'error': 'logs are private'}, private=True)
                    text = store.log(int(m.group(1)), m.group(2))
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
                added = store.add_works(key, console, q.get('name', '')[:120], kind if kind in TYPE_NAMES else '')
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
                print(f'report {m.group(1)} deleted by its sender', flush=True)
                return self.send(200, {'ok': True})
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
            have, error = eboots.write(sha, int(q['offset']), data)
            if error:
                return self.send(409 if have else 422, {'ok': False, 'error': error, 'received': have})
            return self.send(200, {'ok': True, 'received': have})

        def file(self, path):
            """A whole file for the owner, sent a part at a time."""
            try:
                size = path.stat().st_size
            except OSError:
                return self.send(404, {'ok': False, 'error': 'not here'}, private=True)
            self.send_response(200)
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Content-Length', str(size))
            self.send_header('Content-Disposition', f'attachment; filename="{path.name}"')
            self.send_header('Cache-Control', 'no-store')
            self.end_headers()
            if self.command == 'HEAD':
                return None
            with open(path, 'rb') as f:
                shutil.copyfileobj(f, self.wfile, 1 << 20)
            return None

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
                have, error = showcase.write(row, int(q['offset']), data)
                if error:
                    return self.send(409, {'ok': False, 'error': error, 'received': have})
                return self.send(200, {'ok': True, 'received': have})
            if m.group(2) == '/done' and self.command == 'POST':
                error = showcase.finish(row)
                if error:
                    return self.refuse(409, error)
                print(f'showcase {row["id"]} complete, waiting for review', flush=True)
                return self.send(200, {'ok': True, 'state': showcase.get(row['id'])['state']})
            if not m.group(2) and self.command == 'DELETE':
                showcase.remove_file(row)
                showcase.set(row['id'], state='removing')
                print(f'showcase {row["id"]} removed by its sender', flush=True)
                return self.send(200, {'ok': True, 'state': 'removing'})
            return self.refuse(404, 'unknown endpoint')

        def video(self, path, ext):
            """The clip, whole or a range of it, as browsers and Discord's player ask."""
            try:
                size = path.stat().st_size
            except OSError:
                return self.send(404, {'ok': False, 'error': 'no such clip'})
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
            self.send_header('Cache-Control', 'public, max-age=3600')
            self.end_headers()
            if self.command == 'HEAD':
                return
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
<h1>{name}</h1><p>{kind}, {length(row['seconds'])}. Played on a PS5 with <a href="{SITE}/theghostonline/Ghost-VR">Ghost VR</a>.</p>
<video src="{src}" controls playsinline preload="metadata"></video></main></body></html>"""


def report_item(report, owner=False):
    links = ' '.join(f'<a href="/gvr/v1/reports/{report["id"]}/{html.escape(name)}">{html.escape(name)}</a>'
                     for name in report['logs']) if owner else ''
    if owner:
        links = f'<span class="tag">#{report["id"]}</span>' + ('<span class="tag">Hidden</span>' if report.get('hidden') else '') + links
    when = time.strftime('%d %b', time.gmtime(report['added']))
    what = html.escape(PROBLEMS.get(report['problem'], report['problem']))
    app = f'<span class="app">{html.escape(report["app"])}</span>' if report['app'] else ''
    tag = {'fixed': f'<span class="tag fix">Fixed in {html.escape(report["fixed_in"])}</span>',
           'fix added': '<span class="tag fix">Fix added</span>',
           'old': '<span class="tag">Older app, sent after the fix</span>',
           'waiting': f'<span class="tag wait">Waiting for a report from {html.escape(report.get("waiting", ""))}</span>'}.get(report['state'], '')
    return (f'<li class="{report["state"].replace(" ", "-")}"><span class="when">{when}</span><span class="what">{what}</span>'
            f'{app}{tag}<span class="logs">{links}</span></li>')


def report_states(reports, changed, releases):
    """Sets each report's state: fixed (a release fixed it), fix added (its game's fix data changed after it
    was sent), old (sent after its game's first fix from an app older than the newest at the time), waiting (its
    logs didn't show the cause: a release that logs more asks for a new report), or open."""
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
        else:
            r['state'] = 'open'
    return reports


def page(store, fixes=None, owner=False):
    """One row per game: whether players say it works, and the problems reported (their logs for the owner)."""
    works = store.works()
    games = {}
    reports = report_states(store.reports(hidden=owner), fixes.changed() if fixes else {}, fixes.releases() if fixes else {})
    for report in reports:
        game = games.setdefault(report['key'], {'name': report['name'], 'type': report['type'], 'reports': []})
        game['reports'].append(report)
    names = store.names()
    for key in works:
        name, kind = names.get(key, ('', ''))
        games.setdefault(key, {'name': name, 'type': kind, 'reports': []})
    rows, fixing, try_again, waiting = [], 0, 0, 0
    for key, game in sorted(games.items(), key=lambda item: (item[1]['name'] or item[0]).lower()):
        count = works.get(key, 0)
        states = {r['state'] for r in game['reports']}
        fixed_in = max((r['fixed_in'] for r in game['reports'] if r['fixed_in']), key=version, default='')
        status = '<span class="pill ok">Works</span>' if count else ''
        said = f'<small>{count} {"player" if count == 1 else "players"}</small>' if count else ''
        if 'open' in states:
            status += '<span class="pill bad">Needs fixing</span>'
            fixing += 1
        elif 'waiting' in states:   # its logs didn't show why: a newer release logs more
            versions = sorted({r['waiting'] for r in game['reports'] if r['state'] == 'waiting'}, key=version)
            status += '<span class="pill wait">Waiting for info</span>'
            said = f'<small class="again">Send a report from {html.escape(versions[-1])} or newer</small>' + said
            waiting += 1
        elif states:   # every report fixed, or sent from an older app after a fix
            status += (f'<span class="pill fix">Fixed in {html.escape(fixed_in)}</span>' if fixed_in
                       else '<span class="pill fix">Fix added</span>')
            said = '<small class="again">Try it again</small>' + said
            try_again += 1
        shown = sorted(game['reports'], key=lambda r: (r['state'] != 'open', -r['id']))[:6]   # open ones first
        items = ''.join(report_item(r, owner) for r in shown)
        rows.append(f'<tr data-name="{html.escape((game["name"] or key).lower())}"><td><b>{html.escape(game["name"] or key)}</b>'
                    f'<small>{html.escape(TYPE_NAMES.get(game["type"], ""))}</small></td><td>{status}{said}</td>'
                    f'<td><ul>{items}</ul></td></tr>')
    body = ''.join(rows) or '<tr><td colspan="3" class="empty">Nothing reported yet.</td></tr>'
    return PAGE.replace('{rows}', body).replace('{works}', str(sum(1 for c in works.values() if c))) \
        .replace('{fixing}', str(fixing)).replace('{fixed}', str(try_again)).replace('{waiting}', str(waiting))


PAGE = """<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Ghost VR compatibility</title><style>
:root{--bg:#0d0c16;--panel:#16142a;--line:#2a2745;--ink:#f4f2fa;--soft:#b9b4d6;--muted:#8a85a8;--accent:#8466ff;--ok:#4cc38a;--bad:#ff8a5c}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.5 system-ui,-apple-system,"Segoe UI",sans-serif}
main{max-width:1100px;margin:0 auto;padding:40px 16px 80px}h1{font-size:32px;margin:0 0 6px;letter-spacing:-.5px}
h1 span{color:var(--accent)}p.lead{color:var(--soft);margin:0 0 24px;max-width:720px}
.stats{display:flex;gap:12px;margin:0 0 20px;flex-wrap:wrap}.stat{background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:12px 18px}
.stat b{font-size:22px;display:block}.stat span{color:var(--muted);font-size:13px}
input{width:100%;padding:12px 16px;border-radius:12px;border:1px solid var(--line);background:var(--panel);color:var(--ink);font:inherit;margin:0 0 16px}
table{width:100%;border-collapse:collapse;background:var(--panel);border:1px solid var(--line);border-radius:14px;overflow:hidden}
th,td{text-align:left;padding:12px 16px;border-bottom:1px solid var(--line);vertical-align:top}th{color:var(--muted);font-size:12px;letter-spacing:1.5px;text-transform:uppercase}
td small{display:block;color:var(--muted);font-size:12px;margin-top:2px}tr:last-child td{border-bottom:0}
.pill{display:inline-block;padding:2px 10px;border-radius:99px;font-size:12px;font-weight:600;margin:0 6px 2px 0;white-space:nowrap}
td small.again{color:var(--accent)}
.ok{background:#4cc38a22;color:var(--ok)}.bad{background:#ff8a5c22;color:var(--bad)}.fix{background:#8f7bff22;color:var(--accent)}
.wait{background:#f2c94c22;color:#f2c94c}.tag.wait{border-color:#f2c94c55}li.waiting .what{color:var(--muted)}
ul{list-style:none;margin:0;padding:0}li{display:flex;gap:10px;flex-wrap:wrap;padding:2px 0}
.when{color:var(--muted);min-width:52px}.what{color:var(--soft)}.logs a{color:var(--accent);margin-right:8px;text-decoration:none}
.logs a:hover{text-decoration:underline}.empty{color:var(--muted);text-align:center;padding:40px}
.app{color:var(--muted);font-size:12px}.tag{color:var(--muted);font-size:12px;border:1px solid var(--line);border-radius:99px;padding:0 8px}
.tag.fix{color:var(--accent);border-color:#8f7bff55}li.fixed .what,li.fix-added .what,li.old .what{color:var(--muted)}
@media(max-width:700px){th:nth-child(3),td:nth-child(3){display:none}}
</style></head><body><main>
<h1>Ghost <span>VR</span> compatibility</h1>
<p class="lead">Sent by players from Ghost VR on their PS5. A game shows Works once a player confirms it plays in the headset. A problem is listed here so it can be fixed. The logs that come with a report are private. Only the developer can read them. When an update fixes it, the game says which version to try. After that, a report only counts when it comes from the newest Ghost VR. Waiting for info means the logs didn't show the cause yet, and a newer version logs more: a new report from it helps.</p>
<div class="stats"><div class="stat"><b>{works}</b><span>games work</span></div><div class="stat"><b>{fixing}</b><span>need fixing</span></div><div class="stat"><b>{fixed}</b><span>fixed, try again</span></div><div class="stat"><b>{waiting}</b><span>waiting for info</span></div></div>
<input id="q" placeholder="Find a game" autocomplete="off">
<table><thead><tr><th>Game</th><th>Status</th><th>Problems reported</th></tr></thead><tbody id="rows">{rows}</tbody></table>
</main><script>
document.getElementById('q').addEventListener('input',e=>{const q=e.target.value.toLowerCase();
for(const r of document.querySelectorAll('#rows tr[data-name]'))r.style.display=r.dataset.name.includes(q)?'':'none'});
</script></body></html>"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--data', required=True)
    ap.add_argument('--port', type=int, default=8791)
    ap.add_argument('--fixes-repo', default='http://127.0.0.1:3000/theghostonline/Ghost-VR')
    ap.add_argument('--takeback')
    ap.add_argument('--console', default='')
    ap.add_argument('--works')
    ap.add_argument('--fixed', help='the release that fixed --reports, or - for not fixed')
    ap.add_argument('--reports', default='', help='report ids, comma separated')
    ap.add_argument('--waiting', help='the release whose logs would answer --reports (a new report asked for), or - to clear')
    ap.add_argument('--hide', action='store_true', help='take --reports off the public list')
    ap.add_argument('--unhide', action='store_true', help='put --reports back on the public list')
    ap.add_argument('--forgejo', default='127.0.0.1:3000', help='the Forgejo that says who is signed in')
    ap.add_argument('--fixes-every', type=float, default=FIX_EVERY)
    ap.add_argument('--discord', help='JSON {token, review, public, owner, tickets}: the bot and its channels')
    ap.add_argument('--discord-api', default='https://discord.com/api/v10')
    ap.add_argument('--showcase-every', type=float, default=20)
    ap.add_argument('--showcase-budget', type=int, default=SHOWCASE_BUDGET)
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
        print(f'{store.mark_waiting("" if a.waiting == "-" else ".".join(map(str, version(a.waiting))), ids)} waiting')
        return
    fixes = Fixes(a.data, a.fixes_repo, a.fixes_every)
    threading.Thread(target=fixes.run, daemon=True).start()
    showcase = Showcase(store, a.showcase_budget)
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
    if conf:
        announcer = Announcer(showcase, Discord(conf, a.discord_api), a.showcase_every)
        threading.Thread(target=announcer.run, daemon=True).start()
    else:
        print('showcase: no Discord settings, clips wait in review', flush=True)
    print(f'serving {len(store.works())} working games, {len(store.reports())} reports, '
          f'{len(showcase.with_state("review", "approved", "public"))} clips on 127.0.0.1:{a.port}', flush=True)
    host, port = a.forgejo.rsplit(':', 1)
    ThreadingHTTPServer(('127.0.0.1', a.port), make_handler(store, Limits(), fixes, showcase, Admin(host, int(port)))).serve_forever()


if __name__ == '__main__':
    main()
