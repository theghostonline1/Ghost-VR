#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""tools/compat_server.py against a fake Forgejo: a VR mod report is taken, the fixes file is built
from main and carries the commit, a reported game with fix data shows "Fix added", and a false Works
can be taken back by one console or whole."""
import json, subprocess, sys, tempfile, threading, time, urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SHA = 'a' * 40
FILES = {'gamedata': {'steam:1': {'exe': 'a.exe'}}, 'modrecipes': {'steam:1465360': {'game': 'SnowRunner'}}, 'uevrpacks': {}}


class Forgejo(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == '/api/v1/repos/theghostonline/Ghost-VR/branches/main':
            body = {'commit': {'id': SHA}}
        else:
            name = self.path.rsplit('/', 1)[-1].removesuffix('.json')
            if not self.path.startswith(f'/theghostonline/Ghost-VR/raw/commit/{SHA}/app/ghost-vr/src/data/') or name not in FILES:
                self.send_response(404); self.end_headers(); return
            body = FILES[name]
        data = json.dumps(body).encode()
        self.send_response(200); self.send_header('Content-Length', str(len(data))); self.end_headers(); self.wfile.write(data)


def call(url, data=None):
    req = urllib.request.Request(url, data=data, method='POST' if data is not None else 'GET',
                                 headers={'Content-Type': 'application/json'})
    try:
        with urllib.request.urlopen(req, timeout=5) as r:
            return r.status, r.read().decode()
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode()


def main():
    fake = ThreadingHTTPServer(('127.0.0.1', 0), Forgejo)
    threading.Thread(target=fake.serve_forever, daemon=True).start()
    data = tempfile.mkdtemp(prefix='gvr-compat-')
    port = 18791
    server = subprocess.Popen([sys.executable, '-I', str(ROOT / 'tools/compat_server.py'), '--data', data, '--port', str(port),
                               '--fixes-repo', f'http://127.0.0.1:{fake.server_port}/theghostonline/Ghost-VR'],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    base = f'http://127.0.0.1:{port}/gvr'
    failed = 0

    def expect(name, ok):
        nonlocal failed
        failed += not ok
        print(f'{"ok  " if ok else "FAIL"} {name}')
    try:
        for _ in range(50):
            try:
                if call(f'{base}/v1/health')[0] == 200 and json.loads(call(f'{base}/v1/fixes.json')[1]).get('version'):
                    break
            except OSError:
                pass
            time.sleep(0.1)
        fixes = json.loads(call(f'{base}/v1/fixes.json')[1])
        expect('fixes built from main with its commit', fixes['version'] == SHA[:12] and fixes['modrecipes'] == FILES['modrecipes'])
        report = {'key': 'steam:1465360', 'name': 'SnowRunner', 'type': 'mod', 'problem': 'start', 'console': 'c' * 32,
                  'app': '0.9.0', 'fixes': SHA[:12], 'logs': {'session.log': 'tile entry: FAKE79010\nfrom 192.168.0.5'}}
        code, body = call(f'{base}/v1/report', json.dumps(report).encode())
        expect('a VR mod report is taken', code == 200)
        stored = json.loads(call(f'{base}/v1/reports.json')[1])['reports'][0]
        expect('the report keeps the fixes version', stored['fixes'] == SHA[:12])
        expect('addresses scrubbed', 'x.x.x.x' in call(f'{base}/v1/reports/{stored["id"]}/session.log')[1])
        expect('the page shows Fix added', 'Fix added' in call(f'{base}/')[1])
        stopped = {**report, 'key': 'steam:2', 'name': 'Racer', 'type': 'uevr', 'problem': 'install',
                   'logs': {'app.log': 'job link steam:2: Archives.extract failed'}}
        expect('a stopped install is taken with the app log', call(f'{base}/v1/report', json.dumps(stopped).encode())[0] == 200)
        other = {**stopped, 'logs': {'app.log': 'job link steam:3: other game'}}
        expect('a stopped install needs its own job line', call(f'{base}/v1/report', json.dumps(other).encode())[0] == 422)
        for console in ('d' * 32, 'e' * 32):
            call(f'{base}/v1/works?key=steam:450390&console={console}&name=The%20Lab&type=openvr', b'')
        cli = [sys.executable, '-I', str(ROOT / 'tools/compat_server.py'), '--data', data]
        hashes = subprocess.run(cli + ['--works', 'steam:450390'], capture_output=True, text=True).stdout.split()
        one = subprocess.run(cli + ['--takeback', 'steam:450390', '--console', hashes[0][:8]], capture_output=True, text=True).stdout
        works = json.loads(call(f'{base}/v1/works.json')[1])['games']
        expect('one console taken back', one.strip() == '1 removed' and works.get('steam:450390') == 1)
        subprocess.run(cli + ['--takeback', 'steam:450390'], capture_output=True, text=True)
        expect('the whole game taken back', 'steam:450390' not in json.loads(call(f'{base}/v1/works.json')[1])['games'])
    finally:
        server.terminate()
        fake.shutdown()
    print(f'compat server: {failed} failed' if failed else 'compat server: all passed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
