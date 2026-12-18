#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""A stand-in for Nexus Mods on this Mac, so signing in, browsing, downloading and installing are tested without it:

  ws://127.0.0.1:<port>/            the sign-in (sso.nexusmods.com): hands out a connection token, then the key once
                                    somebody presses Authorise: GET /authorise?id=<id> (GET /asked lists the waiting ids)
  http://127.0.0.1:<port>/v2/graphql  mods, one mod, its files, an archive's files (answers made from --data)
  http://127.0.0.1:<port>/v1/...      the account (validate) and a file's download address, with Nexus's own rule: a free
                                    account needs the key and time from the page's link
  http://127.0.0.1:<port>/cdn/...     the files

  nexus_stub.py [--port 9788] [--data DIR]   DIR/nexus.json: {"account": {...}, "games": {domain: {"id": n, "mods": [...]}}}
A mod is {modId, name, ..., "files": [{fileId, name, "zip": "<file in DIR>", ...}]}. Prints "port <n>" when it is up.
"""
import argparse, base64, hashlib, json, os, re, struct, sys, threading, time, urllib.parse, zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ap = argparse.ArgumentParser()
ap.add_argument('--port', type=int, default=0)
ap.add_argument('--data', default='')
ap.add_argument('--drop', type=int, default=0, help='close the sign-in socket after this many seconds, the first time')
args = ap.parse_args()
DATA = json.load(open(os.path.join(args.data, 'nexus.json'))) if args.data else {'account': {}, 'games': {}}
KEY = 'stub-key-' + 'k' * 40
asked, authorised, dropped, log = {}, set(), [False], []


def frame(kind, body=b''):
    size = len(body)
    head = bytes([0x80 | kind, size]) if size < 126 else bytes([0x80 | kind, 126]) + struct.pack('>H', size)
    return head + body


class Nexus(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *_):
        pass

    def send(self, value, code=200, kind='application/json'):
        body = value if isinstance(value, bytes) else json.dumps(value).encode()
        self.send_response(code)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('x-rl-daily-remaining', '19990')
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(body)

    # --- the sign-in ---
    def read_exact(self, n):
        data = self.rfile.read(n)
        if len(data) < n:
            raise ConnectionError
        return data

    def read_frame(self):
        a, b = self.read_exact(2)
        size = b & 127
        if size == 126:
            size = struct.unpack('>H', self.read_exact(2))[0]
        mask = self.read_exact(4) if b & 128 else b'\0' * 4
        return a & 15, bytes(c ^ mask[i % 4] for i, c in enumerate(self.read_exact(size)))

    def socket(self):
        accept = base64.b64encode(hashlib.sha1((self.headers['Sec-WebSocket-Key'] + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest())
        self.wfile.write(b'HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ' + accept + b'\r\n\r\n')
        self.wfile.flush()
        _, body = self.read_frame()
        hello = json.loads(body)
        if hello.get('protocol') != 2 or not re.fullmatch(r'[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}', hello.get('id', '')):
            self.wfile.write(frame(1, b'{"success":false,"data":null,"error":"Invalid request"}'))
            return
        token = hello.get('token') or hashlib.md5(hello['id'].encode()).hexdigest()
        asked[hello['id']] = token
        log.append(f"hello {'again' if hello.get('token') else 'new'}")
        if not hello.get('token'):
            self.wfile.write(frame(1, json.dumps({'success': True, 'data': {'connection_token': token}, 'error': None}).encode()))
        start = time.time()
        while True:
            if hello['id'] in authorised:
                body = json.dumps({'success': True, 'data': {'api_key': KEY}, 'error': None}).encode()
                self.wfile.write(bytes([0x01, 10]) + body[:10] + frame(0, body[10:]))   # in two parts, as a socket may
                return
            if args.drop and not dropped[0] and time.time() - start > args.drop:
                dropped[0] = True
                return
            time.sleep(0.1)

    # --- the website's API ---
    def account(self):
        return DATA.get('account') if self.headers.get('apikey') == KEY else None

    def mod(self, domain, mod):
        return next((m for m in DATA['games'].get(domain, {}).get('mods', []) if m['modId'] == int(mod)), None)

    def do_GET(self):
        if self.headers.get('Upgrade', '').lower() == 'websocket':
            self.close_connection = True
            try:
                self.socket()
            except ConnectionError:
                pass
            return
        url = urllib.parse.urlparse(self.path)
        query = dict(urllib.parse.parse_qsl(url.query))
        if url.path == '/asked':   # the sign-ins waiting, for pressing Authorise on the preview's
            return self.send({'ids': list(asked)})
        if url.path == '/authorise':
            known = query.get('id') in asked
            authorised.add(query.get('id'))
            return self.send({'known': known})
        if url.path == '/log':
            return self.send(log)
        if url.path.startswith('/cdn/'):
            path = os.path.join(args.data, os.path.basename(urllib.parse.unquote(url.path)))
            log.append(f'cdn {os.path.basename(path)}')
            return self.send(open(path, 'rb').read(), kind='application/zip') if os.path.isfile(path) else self.send({}, 404)
        if not self.headers.get('Application-Name') or not self.headers.get('Application-Version'):
            return self.send({'message': 'No application'}, 400)
        if url.path == '/v1/users/validate.json':
            account = self.account()
            return self.send(account) if account else self.send({'message': 'Please provide a valid API Key'}, 401)
        found = re.fullmatch(r'/v1/games/([a-z0-9]+)/mods/(\d+)/files/(\d+)/download_link\.json', url.path)
        if found:
            account, mod = self.account(), self.mod(found[1], found[2])
            file = next((f for f in (mod or {}).get('files', []) if f['fileId'] == int(found[3])), None)
            log.append(f"link {found[2]}/{found[3]} {'page' if query.get('key') else 'direct'}")
            if not account:
                return self.send({'message': 'Please provide a valid API Key'}, 401)
            if not file:
                return self.send({'message': 'No File found'}, 404)
            if not account.get('is_premium') and not (query.get('key') == 'pagekey' and int(query.get('expires', 0)) > time.time()):
                return self.send({'message': "You don't have permission to get download links from the API without visting nexusmods.com - this is for premium users only."}, 403)
            return self.send([{'name': 'Stub', 'short_name': 'Stub', 'URI': f"http://127.0.0.1:{self.server.server_port}/cdn/{urllib.parse.quote(file['zip'])}"}])
        self.send({'message': 'Not found'}, 404)

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers.get('Content-Length', 0))))
        if self.path != '/v2/graphql':
            return self.send({}, 404)
        if not self.headers.get('Application-Name'):
            return self.send({'message': 'No application'}, 400)
        text, given = body['query'], body.get('variables') or {}
        out = {}
        shown = lambda m: {key: value for key, value in m.items() if key != 'files'}
        if 'mods(' in text:
            filter_ = given.get('filter') or {}
            domain = (filter_.get('gameDomainName') or [{}])[0].get('value')
            mods = DATA['games'].get(domain, {}).get('mods', [])
            words = [w['value'].lower() for w in filter_.get('name') or []]
            mods = [m for m in mods if all(w in m['name'].lower() for w in words) and not m.get('adultContent')]
            if given.get('sort') and 'endorsements' in json.dumps(given['sort']):
                mods = sorted(mods, key=lambda m: -m.get('endorsements', 0))
            at = given.get('offset') or 0
            out['mods'] = {'totalCount': len(mods), 'nodes': [shown(m) for m in mods[at:at + (given.get('count') or 20)]]}
        where = lambda m, g: next((x for game in DATA['games'].values() if game['id'] == int(g) for x in game['mods'] if x['modId'] == int(m)), None)
        if 'mod(' in text:
            mod = where(given['mod'], given['game'])
            out['mod'] = shown(mod) if mod else None
        if 'modFiles(' in text:
            mod = where(given['mod'], given['game'])
            out['modFiles'] = [{**{key: value for key, value in f.items() if key != 'zip'}, 'uri': f['zip'], 'sizeInBytes': str(os.path.getsize(os.path.join(args.data, f['zip'])))}
                               for f in (mod or {}).get('files', [])]
        if 'modFileContents(' in text:
            mod = where(given['mod'], given['game'])
            file = next((f for f in (mod or {}).get('files', []) if f['fileId'] == int(given['file'])), None)
            names = [n for n in zipfile.ZipFile(os.path.join(args.data, file['zip'])).infolist() if not n.is_dir()] if file else []
            out['modFileContents'] = {'totalCount': len(names), 'nodes': [{'filePath': n.filename, 'fileSize': str(n.file_size)} for n in names]}
        self.send({'data': out})


server = ThreadingHTTPServer(('127.0.0.1', args.port), Nexus)
print(f'port {server.server_port}', flush=True)
try:
    server.serve_forever()
except KeyboardInterrupt:
    pass
