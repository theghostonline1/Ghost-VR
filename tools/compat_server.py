#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""What players say about each game, sent from Ghost VR on the console: the games that work and the
ones that need fixing, with the logs of the run that went wrong.

usage: compat_server.py --data <folder> [--port 8791] [--fixes-repo <Forgejo repo URL>]
       compat_server.py --data <folder> --takeback <key> [--console <hash prefix>]   take a false Works back
       compat_server.py --data <folder> --works <key>                                 who said it works (hashes)

  GET  /gvr/                                     the list as a page
  GET  /gvr/v1/works.json                        {schema, games: {key: consoles}}
  POST /gvr/v1/works?key=steam:450390&console=<id>&name=The%20Lab&type=openvr  it works on a console
  POST /gvr/v1/report                            JSON {key, name, type, problem, console, app, logs}
  GET  /gvr/v1/reports.json                      every report, newest first, without the logs
  GET  /gvr/v1/reports/<id>/<log name>           one log of a report, as text
  GET  /gvr/v1/fixes.json                        {schema, version, gamedata, modrecipes, uevrpacks}: the
                                                 community fixes as merged on the public repo's main branch
  GET  /gvr/v1/health

The app's It works button is trusted as it is. A report has to carry the log that the game's kind of
run writes (a PC game's session log from the start of the run, a PS4 game's TGOVR log from its launch)
and one of the listed problems, so it can be acted on. `console` is a random id the app makes once,
stored only as a hash. Addresses and e-mail addresses are taken out of the logs; nothing about the
sender is stored or logged.

The fixes file is built here, from the public repo's main branch on this server's own Forgejo, so the
app makes one request and gets one version (the commit) that reports then carry. Only merged data gets
in: the app downloads files and sets DLL overrides from it, so it never comes from reports.
"""
import argparse
import gzip
import hashlib
import html
import json
import re
import sqlite3
import threading
import time
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

RATE_WINDOW = 3600
RATE_MAX = {'works': 30, 'report': 10}   # per client per hour
KEY = re.compile(r'(steam|ps4|ps5|vive|meta|quest|mod):[\w.-]{1,80}')   # the catalog's keys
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
            if 'fixes' not in [row[1] for row in self.db.execute('PRAGMA table_info(reports)')]:
                self.db.execute('ALTER TABLE reports ADD COLUMN fixes TEXT')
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

    def reports(self):
        with self.lock:
            rows = self.db.execute('SELECT id, key, name, type, problem, app, added, logs, fixes FROM reports '
                                   'ORDER BY id DESC').fetchall()
        return [{'id': r[0], 'key': r[1], 'name': r[2], 'type': r[3], 'problem': r[4], 'app': r[5], 'added': r[6],
                 'logs': r[7].split(',') if r[7] else [], 'fixes': r[8] or ''} for r in rows]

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


class Fixes:
    """The community fixes file, rebuilt from the repo's main branch every few minutes. The last good
    build is kept on disk, so a Forgejo restart never empties it."""
    def __init__(self, folder, repo):
        self.path = Path(folder) / 'fixes.json'
        self.repo = repo.rstrip('/')
        self.lock = threading.Lock()
        try:
            self.data = json.loads(self.path.read_text())
        except (OSError, ValueError):
            self.data = {'schema': 1, 'version': '', **{name: {} for name in FIX_FILES}}

    def get(self):
        with self.lock:
            return self.data

    def keys(self):
        data = self.get()
        return {key for name in FIX_FILES for key in data.get(name, {})}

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
        tmp = self.path.with_suffix('.tmp')
        tmp.write_text(json.dumps(built, separators=(',', ':')))
        tmp.replace(self.path)
        with self.lock:
            self.data = built
        print(f'fixes {sha[:12]}', flush=True)
        return True

    def run(self):
        while True:
            try:
                self.refresh()
            except Exception as error:   # keep the last good build; say why once per try
                print(f'fixes: {error}', flush=True)
            time.sleep(FIX_EVERY)


def make_handler(store, limits, fixes):
    class Handler(BaseHTTPRequestHandler):
        server_version = 'gvr-compat'
        sys_version = ''

        def log_message(self, *args):
            pass  # no request log: nothing about who asked is kept

        def send(self, code, body, kind='application/json'):
            data = body if isinstance(body, bytes) else (json.dumps(body, separators=(',', ':')).encode()
                                                        if kind == 'application/json' else body.encode())
            self.send_response(code)
            self.send_header('Content-Type', kind if kind != 'text/html' else 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(data)))
            self.send_header('Cache-Control', 'no-store' if self.command == 'POST' else 'public, max-age=60')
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
            if self.command == 'GET':
                if u.path in ('/gvr', '/gvr/'):
                    return self.send(200, page(store, fixes), 'text/html')
                if u.path == '/gvr/v1/works.json':
                    return self.send(200, {'schema': 1, 'games': store.works()})
                if u.path == '/gvr/v1/fixes.json':
                    return self.send(200, fixes.get())
                if u.path == '/gvr/v1/reports.json':
                    return self.send(200, {'schema': 1, 'problems': PROBLEMS, 'reports': store.reports()})
                m = re.fullmatch(r'/gvr/v1/reports/(\d+)/([\w.-]+)', u.path)
                if m:
                    text = store.log(int(m.group(1)), m.group(2))
                    return self.send(200, text, 'text/plain; charset=utf-8') if text is not None else \
                        self.send(404, {'ok': False, 'error': 'no such log'})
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
                    return self.send(422, {'ok': False, 'error': logs})
                if not limits.allow(self.client(), 'report'):
                    return self.send(429, {'ok': False, 'error': 'too many at once, try later'})
                if store.logs_size() > LOGS_BUDGET:
                    return self.send(507, {'ok': False, 'error': 'the report list is full for now'})
                rid = store.add_report(report, logs)
                print(f'report {rid} {report["key"]} {report["problem"]}', flush=True)
                return self.send(200, {'ok': True, 'id': rid})
            return self.send(404, {'ok': False, 'error': 'unknown endpoint'})

        do_GET = do_POST = route

    return Handler


def report_item(report):
    links = ' '.join(f'<a href="/gvr/v1/reports/{report["id"]}/{html.escape(name)}">{html.escape(name)}</a>'
                     for name in report['logs'])
    when = time.strftime('%d %b', time.gmtime(report['added']))
    what = html.escape(PROBLEMS.get(report['problem'], report['problem']))
    return f'<li><span class="when">{when}</span><span class="what">{what}</span><span class="logs">{links}</span></li>'


def page(store, fixes=None):
    """One row per game: whether players say it works, and the problems reported with their logs."""
    works = store.works()
    games = {}
    for report in store.reports():
        game = games.setdefault(report['key'], {'name': report['name'], 'type': report['type'], 'reports': []})
        game['reports'].append(report)
    names = store.names()
    for key in works:
        name, kind = names.get(key, ('', ''))
        games.setdefault(key, {'name': name, 'type': kind, 'reports': []})
    fixed = fixes.keys() if fixes else set()
    rows = []
    for key, game in sorted(games.items(), key=lambda item: (item[1]['name'] or item[0]).lower()):
        count = works.get(key, 0)
        status = ('<span class="pill ok">Works</span>' if count else '') + \
                 ('<span class="pill bad">Needs fixing</span>' if game['reports'] and key not in fixed else '') + \
                 ('<span class="pill fix">Fix added</span>' if game['reports'] and key in fixed else '')
        said = f'{count} {"player" if count == 1 else "players"}' if count else ''
        reports = ''.join(report_item(r) for r in game['reports'][:6])
        rows.append(f'<tr data-name="{html.escape((game["name"] or key).lower())}"><td><b>{html.escape(game["name"] or key)}</b>'
                    f'<small>{html.escape(TYPE_NAMES.get(game["type"], ""))}</small></td><td>{status}<small>{said}</small></td>'
                    f'<td><ul>{reports}</ul></td></tr>')
    body = ''.join(rows) or '<tr><td colspan="3" class="empty">Nothing reported yet.</td></tr>'
    return PAGE.replace('{rows}', body).replace('{works}', str(sum(1 for c in works.values() if c))) \
        .replace('{fixing}', str(sum(1 for g in games.values() if g['reports'])))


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
.pill{display:inline-block;padding:2px 10px;border-radius:99px;font-size:12px;font-weight:600;margin-right:6px}
.ok{background:#4cc38a22;color:var(--ok)}.bad{background:#ff8a5c22;color:var(--bad)}.fix{background:#8f7bff22;color:var(--accent)}
ul{list-style:none;margin:0;padding:0}li{display:flex;gap:10px;flex-wrap:wrap;padding:2px 0}
.when{color:var(--muted);min-width:52px}.what{color:var(--soft)}.logs a{color:var(--accent);margin-right:8px;text-decoration:none}
.logs a:hover{text-decoration:underline}.empty{color:var(--muted);text-align:center;padding:40px}
@media(max-width:700px){th:nth-child(3),td:nth-child(3){display:none}}
</style></head><body><main>
<h1>Ghost <span>VR</span> compatibility</h1>
<p class="lead">Sent by players from Ghost VR on their PS5. A game shows Works once a player confirms it plays in the headset. A problem is listed with the logs of the run that went wrong, so it can be fixed.</p>
<div class="stats"><div class="stat"><b>{works}</b><span>games work</span></div><div class="stat"><b>{fixing}</b><span>need fixing</span></div></div>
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
    fixes = Fixes(a.data, a.fixes_repo)
    threading.Thread(target=fixes.run, daemon=True).start()
    print(f'serving {len(store.works())} working games, {len(store.reports())} reports on 127.0.0.1:{a.port}', flush=True)
    ThreadingHTTPServer(('127.0.0.1', a.port), make_handler(store, Limits(), fixes)).serve_forever()


if __name__ == '__main__':
    main()
