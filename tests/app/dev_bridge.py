#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""The console's side of Ghost VR for the desktop preview.

  127.0.0.1:9787   runs engine/out/gv-tool as the app's __ghostvr would send it to the payload loader;
                   the app's logical paths (/download0, /app0) become the preview's real folders
  127.0.0.1:10101  a stand-in for ShadowMountPlus's API: remembers manual sources, turns them ready on
                   a scan, and logs every call to <sandbox>/download0/ghostvr/smp-calls.log

  dev_bridge.py [--ps5-react DIR] [--smp-refuses]   (refuse registrations, to test a failed tile)
"""
import argparse, json, os, subprocess, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
TOOL = os.path.join(REPO, 'engine', 'out', 'gv-tool')

ap = argparse.ArgumentParser()
ap.add_argument('--ps5-react', default=os.environ.get('PS5_REACT', os.path.expanduser('~/ps5-react')))
ap.add_argument('--smp-refuses', action='store_true')
args = ap.parse_args()
SANDBOX = os.path.join(args.ps5_react, '.build', 'ghost-vr', 'sandbox')
APP = os.path.join(REPO, 'app', 'ghost-vr')


def real(text):
    return text.replace('/download0', os.path.join(SANDBOX, 'download0')).replace('/app0', APP)


jobs, lock, serial = {}, threading.Lock(), [0]


def run(job, text):
    process = subprocess.run([TOOL], input=real(text).encode(), capture_output=True)
    lines = process.stdout.decode(errors='replace').splitlines()
    if process.returncode and not any(line.startswith('fail') for line in lines):
        lines.append(f'fail gv-tool stopped ({process.returncode})')
    with lock:
        job['lines'] += lines
        job['done'] = True


class Reply(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def send(self, value, code=200):
        body = json.dumps(value).encode()
        self.send_response(code)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def body(self):
        return self.rfile.read(int(self.headers.get('Content-Length') or 0)).decode()


class Tool(Reply):
    def do_POST(self):
        text = self.body()
        with lock:
            serial[0] += 1
            job = jobs[serial[0]] = {'lines': [], 'done': False}
            number = serial[0]
        threading.Thread(target=run, args=(job, text), daemon=True).start()
        self.send({'id': number})

    def do_GET(self):
        with lock:
            job = jobs.get(int(self.path.rsplit('/', 1)[1]))
            if not job:
                return self.send({'done': True, 'lines': []})
            reply = {'done': job['done'], 'lines': job['lines']}
            job['lines'] = []
        self.send(reply)


manual, scanned = [], []


class ShadowMount(Reply):
    def do_POST(self):
        body = json.loads(self.body() or '{}')
        with open(os.path.join(SANDBOX, 'download0', 'ghostvr', 'smp-calls.log'), 'a') as log:
            log.write(f'{self.path} {json.dumps(body)}\n')
        if self.path == '/api/v1/games':
            return self.send({'status': 0, 'games': [
                {'title_id': os.path.basename(path), 'path': path, 'managed': True, 'installed': path in scanned,
                 'mounted': False, 'source_available': True, 'source_type': 'folder', 'runtime_path': path} for path in manual]})
        if self.path == '/api/v1/manual/add':
            if args.smp_refuses:
                return self.send({'status': 1})
            manual.append(body['path'])
        elif self.path == '/api/v1/manual/remove':
            manual[:] = [path for path in manual if path != body['path']]
        elif self.path == '/api/v1/scan':
            scanned[:] = manual
        self.send({'status': 0})


threading.Thread(target=ThreadingHTTPServer(('127.0.0.1', 10101), ShadowMount).serve_forever, daemon=True).start()
print('dev bridge on 9787 and 10101', flush=True)
ThreadingHTTPServer(('127.0.0.1', 9787), Tool).serve_forever()
