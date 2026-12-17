#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""tools/compat_server.py against a fake Forgejo: a VR mod report is taken, the fixes file is built
from main and carries the commit, fix data that was there before a report isn't a fix but a change to it
after the report is ("Fix added"), a report marked with the release that fixed it shows "Fixed in", a later
report from an older app doesn't count and one from the newest does, and a false Works can be taken back
by one console or whole. A showcase clip goes up in parts (one sent twice), waits in the
private review post that mentions the owner, goes public on the owner's ✅, plays in ranges and is taken
off Discord and the disk when its sender removes it; a file that isn't a video and a second copy are
refused; the owner is added to a new private support thread. A game shows its art from the app's catalog
(with its Steam hero, asked for from Steam's store API) and one with none its initials. Clips and eboots leave the disk its floor, and move to the cloud
(an rclone remote; a folder here) and are read back from it, ranges too."""
import base64, hashlib, importlib.util, json, re, shutil, socket, subprocess, sys, tempfile, threading, time, urllib.parse, urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SHA = 'a' * 40
VIVR = {'game': 'GTA VI', 'mod': 'VIVR', 'by': 'thenayr', 'repo': 'thenayr/vivr', 'page': 'https://github.com/thenayr/vivr'}
FILES = {'gamedata': {'steam:1': {'exe': 'a.exe'}}, 'modrecipes': {'steam:1465360': {'game': 'SnowRunner', 'mod': 'SnowRunner VR', 'by': 'Timguin-87'}},
         'uevrpacks': {}, 'payloadmods': {'ps5:PPSA38500': VIVR}, 'titlemods': {}, 'modabout': {'vivr': {'summary': 'In stereo'}}}
MAIN = {'sha': SHA, 'files': FILES}   # what main holds now; the test moves it
CATALOG = {'games': [{'k': 'steam:2', 'n': 'Racer', 't': 'uevr', 'a': '', 'i': {'steam': 2}},
                     {'k': 'steam:3', 'n': 'Flyer', 't': 'openvr', 's': 'untested', 'p': 50, 'a': '', 'i': {'steam': 3}},
                     {'k': 'ps4:noid-held', 'n': 'Held Back', 't': 'psvr', 's': 'parked', 'w': 'noid', 'a': ''},
                     {'k': 'ps5:PPSA00001', 'n': 'Native', 't': 'ps5vr', 's': 'works', 'p': 900, 'a': 'ap/n/cover.png|ap/n/hero.jpg',
                      'v': [{'k': 'ps4:CUSA00002', 'n': 'Native', 't': 'psvr', 's': 'untested', 'a': '=ps5:PPSA00001'}]}]}
# Steam's store API: app 2 has only a hero, app 3 its own capsule name
STEAM_ASSETS = {2: {'library_hero': 'abc123/library_hero.jpg'}, 3: {'library_capsule': 'cap3/library_capsule.jpg', 'header': 'header.jpg'}}
OWNER_TOKEN = 'owner-token'
AS_OWNER = {'Authorization': f'token {OWNER_TOKEN}'}
RELEASED = time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime(time.time() - 10))


class Forgejo(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        sha, files = MAIN['sha'], MAIN['files']
        if self.path == '/api/v1/user':   # the owner check: only the owner's token is theghostonline
            ok = self.headers.get('Authorization') == f'token {OWNER_TOKEN}'
            data = json.dumps({'login': 'theghostonline'} if ok else {'message': 'no'}).encode()
            self.send_response(200 if ok else 401); self.send_header('Content-Length', str(len(data))); self.end_headers()
            self.wfile.write(data); return
        if self.path == '/api/v1/repos/theghostonline/Ghost-VR/branches/main':
            body = {'commit': {'id': sha}}
        elif self.path == f'/theghostonline/Ghost-VR/raw/commit/{sha}/app/ghost-vr/src/catalog/catalog.json':
            body = CATALOG
        elif self.path.startswith('/steam/?input_json='):   # Steam's store API
            ids = [item['appid'] for item in json.loads(urllib.parse.unquote(self.path.split('=', 1)[1]))['ids']]
            body = {'response': {'store_items': [{'appid': appid, 'success': 1, 'assets': STEAM_ASSETS[appid]}
                                                 for appid in ids if appid in STEAM_ASSETS]}}
        elif self.path == '/api/v1/repos/theghostonline/Ghost-VR/releases?limit=50':
            body = [{'tag_name': 'v0.9.4-beta', 'published_at': RELEASED, 'prerelease': True, 'draft': False},
                    {'tag_name': 'v0.9.5-beta', 'published_at': None, 'prerelease': True, 'draft': True}]
        else:
            name = self.path.rsplit('/', 1)[-1].removesuffix('.json')
            if not self.path.startswith(f'/theghostonline/Ghost-VR/raw/commit/{sha}/app/ghost-vr/src/data/') or name not in files:
                self.send_response(404); self.end_headers(); return
            body = files[name]
        data = json.dumps(body).encode()
        self.send_response(200); self.send_header('Content-Length', str(len(data))); self.end_headers(); self.wfile.write(data)


OWNER, REVIEW, PUBLIC, TICKETS = '1001', '2001', '2002', '2003'


class FakeDiscord(BaseHTTPRequestHandler):
    """Just enough of Discord's REST API: messages, reactions, private threads."""
    messages, reactions, added = {}, {}, []
    owner_reacts = set()

    def log_message(self, *args):
        pass

    def reply(self, code, body=None):
        data = json.dumps(body).encode() if body is not None else b''
        self.send_response(code); self.send_header('Content-Length', str(len(data))); self.end_headers(); self.wfile.write(data)

    def handle_any(self):
        path = urllib.parse.unquote(self.path.split('?')[0]).removeprefix('/api')
        body = json.loads(self.rfile.read(int(self.headers.get('Content-Length') or 0)) or b'null')
        m = re.fullmatch(r'/channels/(\d+)/messages(?:/(\d+))?(?:/reactions/(.+?)(/@me)?)?', path)
        if m:
            channel, msg, emoji, me = m.groups()
            if self.command == 'POST' and not msg:
                mid = str(5000 + len(self.messages))
                self.messages[mid] = {'channel': channel, **body}
                return self.reply(200, {'id': mid})
            if msg not in self.messages:
                return self.reply(404, {'message': 'Unknown Message'})
            if emoji and me:
                self.reactions.setdefault(msg, set()).add(emoji)
                return self.reply(204)
            if emoji:
                return self.reply(200, [{'id': OWNER}] if (msg, emoji) in self.owner_reacts else [{'id': '9'}])
            if self.command == 'GET':
                return self.reply(200, {'id': msg, **self.messages[msg]})
            if self.command == 'PATCH':
                self.messages[msg].update(body)
                return self.reply(200, {'id': msg})
            if self.command == 'DELETE':
                del self.messages[msg]
                return self.reply(204)
        if path == f'/channels/{TICKETS}':
            return self.reply(200, {'id': TICKETS, 'guild_id': '7'})
        if path == '/guilds/7/threads/active':
            return self.reply(200, {'threads': [{'id': '3001', 'parent_id': TICKETS}, {'id': '3002', 'parent_id': '1'}]})
        m = re.fullmatch(r'/channels/(\d+)/thread-members/(\d+)', path)
        if m:
            if self.command == 'PUT':
                self.added.append(m.group(1))
                return self.reply(204)
            return self.reply(404, {'message': 'Unknown Member'})
        return self.reply(404, {'message': 'unknown ' + path})

    do_GET = do_POST = do_PUT = do_PATCH = do_DELETE = handle_any


def call(url, data=None, method=None, headers=None, raw=False):
    req = urllib.request.Request(url, data=data, method=method or ('POST' if data is not None else 'GET'),
                                 headers={'Content-Type': 'application/json', **(headers or {})})
    try:
        with urllib.request.urlopen(req, timeout=5) as r:
            return r.status, r.read() if raw else r.read().decode()
    except urllib.error.HTTPError as e:
        return e.code, e.read() if raw else e.read().decode()


def until(test, seconds=5):
    end = time.time() + seconds
    while time.time() < end:
        if test():
            return True
        time.sleep(0.05)
    return False


def makers(base, expect):
    """What makers and players send for the community mods (gvr_desk.py), through the real server."""
    who = {'X-Forwarded-For': '203.0.113.20'}
    expect('the page to send a mod in', '<form' in call(f'{base}/mods/submit?repo=%22%3E%3Cscript%3E')[1] and '"><script>' not in call(f'{base}/mods/submit?repo=%22%3E%3Cscript%3E')[1])
    code, body = call(f'{base}/v1/mods/submit', b'{"repo": "my mod"}', headers=who)
    expect('what isn\'t a repository is said', code == 422 and 'github.com/you/your-mod' in json.loads(body)['error'])
    code, body = call(f'{base}/v1/mods/submit', b'{"repo": "https://github.com/nobody/nothing-here"}', headers=who)
    expect('a repository is put in line', code == 200 and json.loads(body)['state'] == 'checking')
    said = lambda: json.loads(call(f'{base}/v1/mods/submit?repo=nobody/nothing-here')[1])
    expect('and how it stands can be asked', until(lambda: said()['state'] == 'problems') and 'no public repository' in said()['problems'][0] and json.loads(call(f'{base}/v1/mods/submit?repo=a/b')[1])['state'] == 'unknown')
    expect('an unsigned press isn\'t from Discord', call(f'{base}/v1/discord', b'{"type": 1}')[0] == 401 and call(f'{base}/v1/discord')[0] == 405)
    console = '1' * 32
    code, body = call(f'{base}/v1/link?console={console}', b'', headers=who)
    expect('a console gets a code to link with', code == 200 and re.fullmatch('[A-Z2-9]{6}', json.loads(body)['code']) and json.loads(call(f'{base}/v1/link?console={console}')[1])['name'] == '' and call(f'{base}/v1/link?console=x')[0] == 400)
    fix = {'key': 'steam:2', 'console': console, 'set': {'args': '-vr'}, 'words': 'Starts in VR', 'app': '1.1.0', 'fw': '13.60'}
    expect('a player\'s fix is taken, a made-up setting isn\'t', call(f'{base}/v1/mods/fix', json.dumps(fix).encode(), headers=who)[0] == 200
           and call(f'{base}/v1/mods/fix?id=fix-steam-2-1&console={console}')[0] == 200 and call(f'{base}/v1/mods/fix?id=fix-steam-2-1&console={"2" * 32}')[0] == 404
           and call(f'{base}/v1/mods/fix?id=fix-steam-2-1&console={"2" * 32}', method='DELETE')[0] == 404 and call(f'{base}/v1/mods/fix?id=fix-steam-2-1&console={console}', method='DELETE')[0] == 200
           and call(f'{base}/v1/mods/fix', json.dumps({**fix, 'set': {'env': 'X=1'}}).encode(), headers=who)[0] == 422 and call(f'{base}/v1/mods/fix', json.dumps({**fix, 'console': ''}).encode(), headers=who)[0] == 400)
    call(f'{base}/v1/works?key=ps5:PPSA38500&console={console}&name=GTA&type=ps5vr&app=1.1.0&mod=vivr&fw=13.60', b'', headers=who)
    spec = importlib.util.spec_from_file_location('compat_server', ROOT / 'tools/compat_server.py')
    own = importlib.util.module_from_spec(spec); spec.loader.exec_module(own)
    store = own.Store(tempfile.mkdtemp(prefix='gvr-store-'))
    for n, fw in enumerate(('13.60', '13.60', '9.00')):
        store.add_mod_works('vivr', str(n) * 32, fw)
    expect('a mod and a fix on it count each, what isn\'t an id doesn\'t', own.mod_ids('vivr,fix-gta-1,vivr,../x') == ['vivr', 'fix-gta-1'] and own.mod_ids(None) == [])
    store.db.execute("INSERT INTO reports (key, mod, fw, console, added, hidden) VALUES ('k', 'vivr,fix-gta-1', '13.60', ?, ?, 0), ('k', 'vivr', '10.01', 'z', 5, 0), ('k', '', '10.01', 'z', 5, 0)", (own._hash('1' * 32), int(time.time()) + 9))
    expect('what players say of a mod, by firmware, each console\'s newest word once', store.mod_results() == {'fix-gta-1': [{'fw': '13.60', 'works': 0, 'fails': 1}], 'vivr': [{'fw': '13.60', 'works': 1, 'fails': 1}, {'fw': '10.01', 'works': 0, 'fails': 1}, {'fw': '9.00', 'works': 1, 'fails': 0}]})
    expect('a Works with a mod counts for the mod', call(f'{base}/v1/works?key=ps5:PPSA38500&console={"2" * 32}&mod=../x&fw=13.60', b'', headers=who)[0] == 200)
    report = {'key': 'ps5:PPSA38500', 'name': 'GTA', 'type': 'ps5vr', 'problem': 'crash', 'console': console, 'app': '1.1.0', 'fw': '13.60', 'mod': 'vivr', 'share': True,
              'logs': {'mod.log': 'resident up\nSECRET-LINE from 10.0.0.7', 'note.txt': 'It crashes in the first mission'}}
    code, body = call(f'{base}/v1/report', json.dumps(report).encode(), headers=who)
    expect('a PS5 game\'s report is taken when a mod ran in it', code == 200)
    expect('without a mod, or without its log, it isn\'t', all(call(f'{base}/v1/report', json.dumps(one).encode(), headers=who)[0] == 422 for one in ({**report, 'mod': ''}, {**report, 'logs': {'note.txt': 'It crashes in the first mission'}})))
    rid = json.loads(body)['id']
    expect('its log is the owner\'s to read', call(f'{base}/v1/reports/{rid}/mod.log')[0] == 403 and 'x.x.x.x' in call(f'{base}/v1/reports/{rid}/mod.log', headers=AS_OWNER)[1])
    pages = ['/', '/mods', '/mods/vivr', '/mods/submit', '/v1/mods.json', '/v1/reports.json', '/v1/works.json', '/v1/confirm.json', '/v1/games.json', '/v1/mods/submit?repo=thenayr/vivr',
             '/mods/vivr/mod.log', f'/mods/art/{rid}.json.gz', '/mods/art/../../logs/1.json.gz', '/mods/art/..%2f..%2flogs%2f1.json.gz', '/v1/mods/vivr/logs']
    expect('no other page or address says a word of it', not any('SECRET-LINE' in call(base + path, raw=True)[1].decode('utf-8', 'replace') or console in call(base + path, raw=True)[1].decode('utf-8', 'replace') for path in pages))
    call(f'{base}/v1/reports/{rid}?console={console}', method='DELETE')


def main():
    fake = ThreadingHTTPServer(('127.0.0.1', 0), Forgejo)
    threading.Thread(target=fake.serve_forever, daemon=True).start()
    discord = ThreadingHTTPServer(('127.0.0.1', 0), FakeDiscord)
    threading.Thread(target=discord.serve_forever, daemon=True).start()
    data = tempfile.mkdtemp(prefix='gvr-compat-')
    conf = Path(data) / 'discord.json'
    conf.write_text(json.dumps({'token': 't', 'review': REVIEW, 'public': PUBLIC, 'owner': OWNER, 'tickets': TICKETS}))
    port = 18791
    server = subprocess.Popen([sys.executable, '-I', str(ROOT / 'tools/compat_server.py'), '--data', data, '--port', str(port),
                               '--fixes-repo', f'http://127.0.0.1:{fake.server_port}/theghostonline/Ghost-VR',
                               '--discord', str(conf), '--discord-api', f'http://127.0.0.1:{discord.server_port}/api',
                               '--showcase-every', '0.1', '--fixes-every', '0.2', '--disk-floor', '0', '--forgejo', f'127.0.0.1:{fake.server_port}',
                               '--steam-api', f'http://127.0.0.1:{fake.server_port}/steam/', '--no-art-check',
                               '--github-api', f'http://127.0.0.1:{fake.server_port}/none', '--github-git', f'http://127.0.0.1:{fake.server_port}/none',
                               '--github-raw', f'http://127.0.0.1:{fake.server_port}/none', '--desk-every', '0.2'],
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
        mods = json.load(urllib.request.urlopen(f'{base}/v1/mods.json'))
        expect('the community mods\' file is served', mods['schema'] == 1 and len(mods['version']) == 12 and mods['mods'] == {} and mods['makers']['thenayr']['name'] == 'thenayr')
        page = urllib.request.urlopen(f'{base}/mods/vivr').read().decode()
        expect('and a page for each mod', 'In stereo' in page and 'GTA VI' in page)
        expect('fixes built from main with its commit', fixes['version'] == SHA[:12] and fixes['modrecipes'] == FILES['modrecipes'])
        report = {'key': 'steam:1465360', 'name': 'SnowRunner', 'type': 'mod', 'problem': 'start', 'console': 'c' * 32,
                  'app': '0.9.0', 'fixes': SHA[:12], 'logs': {'session.log': 'tile entry: FAKE79010\nfrom 192.168.0.5'}}
        code, body = call(f'{base}/v1/report', json.dumps(report).encode())
        expect('a VR mod report is taken', code == 200)
        stored = json.loads(call(f'{base}/v1/reports.json')[1])['reports'][0]
        expect('the report keeps the fixes version', stored['fixes'] == SHA[:12])
        expect('logs are private', call(f'{base}/v1/reports/{stored["id"]}/session.log')[0] == 403)
        expect('addresses scrubbed', 'x.x.x.x' in call(f'{base}/v1/reports/{stored["id"]}/session.log', headers=AS_OWNER)[1])
        snow = row(call(f'{base}/')[1], 'SnowRunner')
        expect('fix data from before the report is not a fix', 'Needs fixing' in snow and 'Fix added' not in snow)
        stopped = {**report, 'key': 'steam:2', 'name': 'Racer', 'type': 'uevr', 'problem': 'install',
                   'logs': {'app.log': 'job link steam:2: Archives.extract failed'}}
        expect('a stopped install is taken with the app log', call(f'{base}/v1/report', json.dumps(stopped).encode())[0] == 200)
        racer = lambda: row(call(f'{base}/')[1], 'Racer')
        expect('a game shows its catalog cover and its Steam hero',
               until(lambda: 'steam/apps/2/library_600x900.jpg' in racer() and 'steam/apps/2/abc123/library_hero.jpg' in racer()))
        expect('a game with no art shows its initials', 'class="mono" aria-hidden="true">S<' in row(call(f'{base}/')[1], 'SnowRunner')
               and '<img class="art"' not in row(call(f'{base}/')[1], 'SnowRunner'))
        # The Thrill of the Fight 2 (Discord 12-16, a Quest game): "doesn't take reports for this kind of game"
        player = {'X-Forwarded-For': '203.0.113.8'}   # the hour's allowance of its own
        quest = {**report, 'key': 'quest:8', 'name': 'Boxing', 'type': 'quest',
                 'logs': {'session.log': 'tile entry: FAKE79010', 'venture.log': 'NoClassDefFoundError'}}
        code, body = call(f'{base}/v1/report', json.dumps(quest).encode(), headers=player)
        expect('a Quest game\'s report is taken', code == 200)
        expect('and listed as one', 'Quest' in row(call(f'{base}/')[1], 'Boxing'))
        expect('its sender deletes it', call(f'{base}/v1/reports/{json.loads(body).get("id")}?console={"c" * 32}', method='DELETE')[0] == 200)
        quest['logs'] = {'venture.log': 'NoClassDefFoundError'}
        expect('a Quest report without its run is not', call(f'{base}/v1/report', json.dumps(quest).encode(), headers=player)[0] not in (200, 429))
        every_game(base, expect)
        makers(base, expect)
        # the sender deletes its own report; another console can't, and the logs go with it
        mine = json.loads(call(f'{base}/v1/report', json.dumps({**report, 'key': 'steam:9', 'name': 'Mine'}).encode())[1])['id']
        expect('another console can\'t delete it', call(f'{base}/v1/reports/{mine}?console={"d" * 32}', method='DELETE')[0] == 404)
        expect('no console, no delete', call(f'{base}/v1/reports/{mine}', method='DELETE')[0] == 400)
        expect('its sender deletes it', call(f'{base}/v1/reports/{mine}?console={"c" * 32}', method='DELETE')[0] == 200)
        expect('it is off the list and its logs are gone',
               all(r['id'] != mine for r in json.loads(call(f'{base}/v1/reports.json')[1])['reports']) and
               call(f'{base}/v1/reports/{mine}/session.log', headers=AS_OWNER)[0] == 404)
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
        fixed(base, data, cli, stopped, expect)
        confirmed(base, data, cli, expect)
        showcase(base, data, expect)
        evidence(base, data, stopped, expect)
        previews(base, data, expect)
        eboots(base, data, expect)
        floor(expect)
        art_checks(expect)
        fixes_checks(expect, fake.server_port)
        cloud(expect, fake.server_port)
    finally:
        server.terminate()
        fake.shutdown()
        discord.shutdown()
        out = server.communicate(timeout=5)[0]
        expect('refusals are in the server’s output', 'showcase refused: this clip was sent already' in out
               and 'report refused:' in out)
    print(f'compat server: {failed} failed' if failed else 'compat server: all passed')
    return 1 if failed else 0


def eboots(base, data, expect):
    """A PS VR report's eboot.txt brings the game's eboot.bin once per SHA-256, in parts, owner only."""
    blob = bytes(range(256)) * 12000 + b'end'   # 3 MB: two parts and a bit
    sha = hashlib.sha256(blob).hexdigest()
    txt = lambda digest: (f'title CUSA04301\nversion 01.00\nsource /mnt/sandbox/pfsmnt/CUSA04301-app0/eboot.bin {len(blob)} 1\n'
                          f'format SELF\nbytes {len(blob)}\nsha256 {digest}\nkept 2026-11-07 15:00:00 UTC\n')
    report = {'key': 'ps4:CUSA04301', 'name': 'Dreams', 'type': 'psvr', 'problem': 'controls', 'console': 'f' * 32,
              'app': '0.9.9', 'fixes': SHA[:12], 'logs': {'agent.log': 'tgovr: PS VR game: Dreams (CUSA04301)', 'eboot.txt': txt(sha)}}
    code, body = call(f'{base}/v1/report', json.dumps(report).encode())
    offer = json.loads(body).get('eboot') or {}
    expect('a PS VR report asks for its eboot', code == 200 and offer.get('received') == 0 and offer.get('bytes') == len(blob)
           and offer.get('url', '').endswith(f'/gvr/v1/eboots/{sha}/data'))
    url = offer.get('url', '').replace('https://theghostonline.dev/gvr', base)
    part = lambda offset, chunk, token=offer.get('token'): call(f'{url}?offset={offset}', chunk, 'PUT', {'X-Token': token or ''})
    step = offer.get('chunk', 2 * 1024 * 1024)
    expect('a part without its token is refused', part(0, blob[:step], 'nope')[0] == 404)
    expect('the first part is taken', json.loads(part(0, blob[:step])[1]).get('received') == step)
    expect('a part sent again is taken as there', json.loads(part(0, blob[:step])[1]).get('received') == step)
    expect('a part out of place is refused', part(step + 10, blob[step + 10:step + 20])[0] == 409)
    expect('not the owner\'s until it is all here', call(f'{base}/v1/eboots/{sha}.bin', headers=AS_OWNER)[0] == 404)
    code, body = part(step, blob[step:])
    expect('the last part keeps it', code == 200 and json.loads(body).get('received') == len(blob)
           and (Path(data) / 'eboots' / f'{sha}.bin').exists())
    expect('nobody else can fetch it', call(f'{base}/v1/eboots/{sha}.bin')[0] == 403)
    code, got = call(f'{base}/v1/eboots/{sha}.bin', headers=AS_OWNER, raw=True)
    expect('the owner gets it byte for byte', code == 200 and got == blob)
    again = json.loads(call(f'{base}/v1/report', json.dumps(report).encode())[1])
    expect('a later report of the same build sends nothing', again.get('eboot') == {'kept': True})
    wrong = hashlib.sha256(b'another build').hexdigest()
    other = json.loads(call(f'{base}/v1/report', json.dumps({**report, 'logs': {**report['logs'], 'eboot.txt': txt(wrong)}}).encode())[1])
    url2 = other['eboot']['url'].replace('https://theghostonline.dev/gvr', base)
    call(f'{url2}?offset=0', blob[:step], 'PUT', {'X-Token': other['eboot']['token']})
    code, body = call(f'{url2}?offset={step}', blob[step:], 'PUT', {'X-Token': other['eboot']['token']})
    expect('a file that isn\'t its sha256 is thrown away', code == 422 and not list((Path(data) / 'eboots').glob(f'{wrong}.*')))
    pc = {**report, 'key': 'steam:2', 'type': 'uevr', 'logs': {'session.log': 'tile entry: FAKE79003', 'eboot.txt': txt(wrong)}}
    expect('a PC report gets no eboot ask', 'eboot' not in json.loads(call(f'{base}/v1/report', json.dumps(pc).encode())[1]))



def evidence(base, data, stopped, expect):
    """User 11-24: each report says what happened in the player's own words (from the app that asks, 1.0.12), and
    can carry screenshots and a clip of the game: from the console that sent it, private, never posted. Sent from a
    client of its own (X-Forwarded-For), so the hour's report allowance of the other sections isn't used up."""
    me = {'X-Forwarded-For': '10.24.11.24'}
    newer = {**stopped, 'app': '1.0.12', 'logs': {**stopped['logs']}}
    code, body = call(f'{base}/v1/report', json.dumps(newer).encode(), headers=me)
    expect('1.0.12 on: a report without the player\'s words is refused', code == 422 and 'own words' in body)
    newer['logs']['note.txt'] = 'ok then'
    expect('…and a word or two isn\'t enough', call(f'{base}/v1/report', json.dumps(newer).encode(), headers=me)[0] == 422)
    newer['logs']['note.txt'] = 'The race starts, then the picture freezes after the countdown.'
    code, body = call(f'{base}/v1/report', json.dumps(newer).encode(), headers=me)
    expect('with what happened it is taken', code == 200)
    rid = json.loads(body)['id']
    expect('an older app\'s report is taken without words', call(f'{base}/v1/report', json.dumps({**stopped, 'app': '1.0.11'}).encode(), headers=me)[0] == 200)
    jpeg = b'\xff\xd8\xff\xe0' + b'shot' * 100
    shot = lambda console, blob: call(f'{base}/v1/reports/{rid}/screenshot?console={console}',
                                      json.dumps({'data': base64.b64encode(blob).decode()}).encode(), headers=me)
    expect('another console can\'t add a screenshot', shot('d' * 32, jpeg)[0] == 422)
    expect('a file that isn\'t a JPEG is refused', shot('c' * 32, b'GIF89a' + b'x' * 50)[0] == 422)
    code, body = shot('c' * 32, jpeg)
    expect('its sender adds a screenshot (shot-1.jpg)', code == 200 and json.loads(body)['name'] == 'shot-1.jpg')
    for _ in range(3):
        shot('c' * 32, jpeg)
    expect('up to 4 a report', shot('c' * 32, jpeg)[0] == 422)
    expect('screenshots are private', call(f'{base}/v1/reports/{rid}/shot-1.jpg')[0] == 403)
    code, got = call(f'{base}/v1/reports/{rid}/shot-1.jpg', headers=AS_OWNER, raw=True)
    expect('the owner sees it as it was sent', code == 200 and got == jpeg)
    clip = {'key': 'steam:2', 'name': 'Racer', 'type': 'uevr', 'title': 'FAKE79003', 'clip': '20261124_101500_00000001.webm',
            'bytes': 10, 'seconds': 12.0, 'console': 'c' * 32, 'app': '1.0.12', 'report': rid}
    expect('another console can\'t add a clip to it', call(f'{base}/v1/showcase', json.dumps({**clip, 'console': 'd' * 32}).encode())[0] == 422)
    started = json.loads(call(f'{base}/v1/showcase', json.dumps(clip).encode())[1])
    sid, auth = started['id'], {'X-Token': started['token']}
    call(f'{base}/v1/showcase/{sid}/data?offset=0', b'\x1a\x45\xdf\xa3abcdef', 'PUT', auth)
    code, body = call(f'{base}/v1/showcase/{sid}/done', b'', headers=auth)
    expect('a clip sent with the report stays with it (evidence), not for review', code == 200 and json.loads(body)['state'] == 'evidence')
    expect('one clip a report', call(f'{base}/v1/showcase', json.dumps({**clip, 'clip': '20261124_101600_00000002.webm'}).encode())[0] == 422)
    stored = next(r for r in json.loads(call(f'{base}/v1/reports.json')[1])['reports'] if r['id'] == rid)
    expect('the report lists its evidence', stored['evidence'] == ['shot-1.jpg', 'shot-2.jpg', 'shot-3.jpg', 'shot-4.jpg', 'clip.webm'])
    time.sleep(0.4)
    expect('nothing about it goes to Discord', not any(f'{sid}' in json.dumps(m) for m in FakeDiscord.messages.values()))
    expect('its clip has no public page', call(f'{base}/showcase/{sid}')[0] == 404 and call(f'{base}/showcase/{sid}.webm')[0] == 404)
    expect('the clip is private', call(f'{base}/v1/reports/{rid}/clip')[0] == 403)
    code, got = call(f'{base}/v1/reports/{rid}/clip', headers=AS_OWNER, raw=True)
    expect('the owner gets the clip', code == 200 and got.startswith(b'\x1a\x45\xdf\xa3'))
    expect('the owner\'s page links the evidence', f'/gvr/v1/reports/{rid}/shot-1.jpg' in call(f'{base}/', headers=AS_OWNER)[1]
           and f'/gvr/v1/reports/{rid}/clip' in call(f'{base}/', headers=AS_OWNER)[1])
    expect('its sender deletes the report', call(f'{base}/v1/reports/{rid}?console={"c" * 32}', method='DELETE')[0] == 200)
    expect('…and the screenshots and the clip go with it', not list((Path(data) / 'logs').glob(f'{rid}.shot-*.jpg'))
           and call(f'{base}/v1/reports/{rid}/clip', headers=AS_OWNER)[0] == 404
           and not list((Path(data) / 'showcase').glob(f'{sid}.*')))

def floor(expect):
    """Clips and eboots leave the disk its floor (the server's disk is Forgejo's too: full, the site is down)."""
    spec = importlib.util.spec_from_file_location('compat_server', ROOT / 'tools/compat_server.py')
    cs = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(cs)
    folder = Path(tempfile.mkdtemp(prefix='gvr-floor-'))
    try:
        store = cs.Store(folder)
        tight = 4 * shutil.disk_usage(folder).free   # more than the disk has
        clip = {'key': 'steam:1', 'type': 'openvr', 'title': 'FAKE79010', 'clip': '20261110_120000_00000001.webm',
                'bytes': 10 << 20, 'seconds': 30, 'console': 'f' * 32}
        sid, why = cs.Showcase(store, floor=tight).start(clip)
        expect('a clip that would cut into the disk floor is refused', sid is None and 'full' in why)
        expect('a part is held back below half the floor', cs.Showcase(store, floor=tight).short(1 << 20))
        roomy = cs.Showcase(store, floor=0)
        expect('with room the same clip is taken and its parts go on', roomy.start(clip)[0] and not roomy.short(1 << 20))
        eboot = f'title CUSA00001\nbytes {1 << 20}\nsha256 {"b" * 64}\n'
        expect('an eboot that would cut into the floor is not asked for', cs.Eboots(store, floor=tight).offer(eboot) is None)
        expect('with room it is', 'url' in (cs.Eboots(store, floor=0).offer(eboot) or {}))
        expect('an eboot part is held back below half the floor', cs.Eboots(store, floor=tight).short(1 << 20))
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def cloud(expect, forgejo_port):
    """Whole eboots and previewed clips move to the cloud (a folder through rclone here), leave the disk only
    once copied, count as kept, are read back whole and in ranges, and go from the cloud when removed."""
    rclone = shutil.which('rclone')
    if not rclone:
        print('skip cloud: no rclone')
        return
    spec = importlib.util.spec_from_file_location('compat_server', ROOT / 'tools/compat_server.py')
    cs = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(cs)
    folder, remote = Path(tempfile.mkdtemp(prefix='gvr-cloud-')), Path(tempfile.mkdtemp(prefix='gvr-remote-'))
    server = None
    try:
        store = cs.Store(folder)
        sky = cs.Cloud(store, str(remote), rclone)
        eboots, show = cs.Eboots(store, floor=0), cs.Showcase(store, floor=0)
        eboots.cloud = show.cloud = sky
        blob = bytes(range(256)) * 4000
        sha = hashlib.sha256(blob).hexdigest()
        eboots.path(sha).write_bytes(blob)
        clip = {'key': 'steam:1', 'type': 'openvr', 'title': 'FAKE79010', 'clip': '20261110_120000_00000002.webm',
                'bytes': len(blob), 'seconds': 30, 'console': 'f' * 32}
        sid, _ = show.start(clip)
        row = show.get(sid)
        show.path(row).write_bytes(blob)
        show.set(sid, state='public')
        cs.Mover(sky, show, eboots).round()
        expect('a clip without its preview stays here', show.path(row).exists() and not sky.has(show.cloud_name(row)))
        show.preview_path(row).write_bytes(b'preview')
        cs.Mover(sky, show, eboots).round()
        expect('a whole eboot moves to the cloud and off the disk',
               not eboots.path(sha).exists() and (remote / 'eboots' / f'{sha}.bin').read_bytes() == blob)
        txt = f'title CUSA00001\nbytes {len(blob)}\nsha256 {sha}\n'
        expect('one in the cloud is kept: a later report sends nothing', eboots.offer(txt) == {'kept': True})
        expect('a previewed clip moves, its preview stays', not show.path(row).exists() and show.preview_path(row).exists()
               and (remote / 'showcase' / show.path(row).name).read_bytes() == blob)
        expect('a clip in the cloud counts as received and takes no room here', show.received(row) == len(blob) and show.used() == 0)
        expect('a range is read back from the cloud', sky.open(show.cloud_name(row), 5, 10).stdout.read() == blob[5:15])
        store.db.close()
        port = 18792
        server = subprocess.Popen([sys.executable, '-I', str(ROOT / 'tools/compat_server.py'), '--data', str(folder),
                                   '--port', str(port), '--cloud', str(remote), '--rclone', rclone, '--ffmpeg', '',
                                   '--disk-floor', '0', '--fixes-every', '60', '--forgejo', f'127.0.0.1:{forgejo_port}', '--no-art-check',
                                   '--github-api', f'http://127.0.0.1:{forgejo_port}/none',
                                   '--fixes-repo', f'http://127.0.0.1:{forgejo_port}/theghostonline/Ghost-VR'],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        base = f'http://127.0.0.1:{port}/gvr'
        for _ in range(50):
            try:
                if call(f'{base}/v1/health')[0] == 200:
                    break
            except OSError:
                pass
            time.sleep(0.1)
        code, got = call(f'{base}/v1/eboots/{sha}.bin', headers=AS_OWNER, raw=True)
        expect('the owner gets an eboot from the cloud byte for byte', code == 200 and got == blob)
        expect('nobody else does', call(f'{base}/v1/eboots/{sha}.bin')[0] == 403)
        code, got = call(f'{base}/showcase/{sid}.webm', headers={'Range': 'bytes=100-1099'}, raw=True)
        expect('a player gets a range of a clip from the cloud', code == 206 and got == blob[100:1100])
        code, got = call(f'{base}/showcase/{sid}.webm', raw=True)
        expect('and the whole clip', code == 200 and got == blob)
        server.terminate()
        server.wait(timeout=5)
        server = None
        store = cs.Store(folder)
        sky = cs.Cloud(store, str(remote), rclone)
        show = cs.Showcase(store, floor=0)
        show.cloud = sky
        show.remove_file(show.get(sid))
        expect('a removed clip goes from the cloud too',
               not list((remote / 'showcase').glob('*.webm')) and not sky.has(f'showcase/{sid}.webm'))
    finally:
        if server:
            server.terminate()
        shutil.rmtree(folder, ignore_errors=True)
        shutil.rmtree(remote, ignore_errors=True)


def every_game(base, expect):
    """User 12-01: every game the app lists is on the page, a works one labelled Community tested. The games players
    sent something on are in the page; games.json has every game and version of the catalog with its pictures and the
    app's status, a Steam game's by the names Steam's store API gives."""
    page = call(f'{base}/')[1]
    games = json.loads(call(f'{base}/v1/games.json')[1])
    keys = {g['k'] for head in CATALOG['games'] for g in [head] + head.get('v', [])}
    expect('games.json lists every game and version the app has', {g[0] for g in games['games']} == keys)
    flyer = next(g for g in games['games'] if g[0] == 'steam:3')
    expect('a Steam game\'s cover by the name Steam gives', until(lambda: next(
        g for g in json.loads(call(f'{base}/v1/games.json')[1])['games'] if g[0] == 'steam:3')[6] == 's3/cap3/library_capsule.jpg'))
    expect('its status is the app\'s', flyer[3] == 'untested' and flyer[4] == 50)
    tracked = {r['key'] for r in json.loads(call(f'{base}/v1/reports.json')[1])['reports']}
    tracked |= set(json.loads(call(f'{base}/v1/works.json')[1])['games'])
    listed = int(re.search(r'<b>([\d,]+)</b><span>games listed', page)[1].replace(',', ''))
    expect('every game is counted, players\' and the catalog\'s', listed == len(keys | tracked))
    native = row(page, 'Native')
    expect('a game the app says works is Community tested', '<span class="pill ok">Community tested</span>' in native)
    expect('no game says just Works', '<span class="pill ok">Works</span>' not in page)
    held = row(page, 'Held Back')
    expect('a game the app holds back says so and why', 'On hold' in held and 'Not in the PlayStation title list' in held)
    expect('the page asks for the games list by its version', f'/gvr/v1/games.json?v={games["version"]}' in page)
    expect('the PS4 version is its own card with its PS5 version\'s art',
           'image.api.playstation.com/vulcan/ap/n/cover.png' in row(page, 'Native').replace('&amp;', '&') or
           any(g[0] == 'ps4:CUSA00002' and g[6] == 'pap/n/cover.png' for g in games['games']))


def fixes_checks(expect, forgejo_port):
    """A server that starts to serve more of the recipe files: they come in without a new commit, and what they always
    said isn't taken for a fix that just went in."""
    spec = importlib.util.spec_from_file_location('compat_server', ROOT / 'tools/compat_server.py')
    cs = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(cs)
    folder = Path(tempfile.mkdtemp(prefix='gvr-fixes-'))
    try:
        (folder / 'fixes.json').write_text(json.dumps({'schema': 1, 'version': SHA[:12], 'commit': SHA, 'gamedata': FILES['gamedata'],
                                                       'modrecipes': {}, 'uevrpacks': {}}))
        fixes = cs.Fixes(folder, f'http://127.0.0.1:{forgejo_port}/theghostonline/Ghost-VR')
        expect('payload mods join the fixes on the same commit', fixes.refresh() and fixes.get()['payloadmods'] == FILES['payloadmods'])
        expect('a file served for the first time isn\'t a fix', list(fixes.changed()) == ['steam:1465360'])
        expect('what the pages say is kept apart from the fixes', fixes.extra()['modabout'] == FILES['modabout'] and 'modabout' not in fixes.get()
               and cs.Fixes(folder, 'http://x/a/b').extra() == fixes.extra())
        expect('the same commit isn\'t built twice', fixes.refresh() is False)
    finally:
        shutil.rmtree(folder)


def art_checks(expect):
    """A picture that is gone is passed over for the game's next one (a Steam capsule for its header), the games
    list's version moves with it, and art found by hand (gvr_art.json) is used as it says."""
    spec = importlib.util.spec_from_file_location('compat_server', ROOT / 'tools/compat_server.py')
    cs = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(cs)
    folder = Path(tempfile.mkdtemp(prefix='gvr-art-'))
    try:
        class NoFixes:
            def get(self):
                return {}
        art = cs.Art(folder, 'http://127.0.0.1:1/x', NoFixes(), check=False, by_hand=folder / 'none.json')
        art.games = {'steam:5': ['openvr', '', 5, '', '']}
        art.list = [['steam:5', 'Five', 'openvr', 'untested', 0, '']]
        art.steam = {'5': ['cap/library_capsule.jpg', 'hero/library_hero.jpg', 'header.jpg', int(time.time())]}
        expect('a Steam game shows Steam\'s capsule and hero', art.of('steam:5')['cover_raw'] == cs.STEAM + '5/cap/library_capsule.jpg'
               and art.of('steam:5')['wide_raw'] == cs.STEAM + '5/hero/library_hero.jpg')
        before = art.version()
        gone = {cs.STEAM + '5/cap/library_capsule.jpg'}
        art.fetch_status = lambda url: 404 if url in gone else 200
        checked = art.check_pictures(now=time.time() + 1)
        pics = art.of('steam:5')
        expect('a gone capsule is passed over for the header', checked == 3 and pics['cover_raw'] == cs.STEAM + '5/header.jpg'
               and pics['shape'] == 'wide' and pics['wide_raw'] == cs.STEAM + '5/hero/library_hero.jpg')
        expect('the games list moves on with it', art.version() != before and json.loads(art.listing()[1])['games'][0][6] == 's5/header.jpg')
        expect('each picture is fetched once a month', art.check_pictures(now=time.time() + 2) == 0)
        (folder / 'by-hand.json').write_text(json.dumps({'games': {'steam:5': ['https://example.org/five.png', 'square', '']}}))
        hand = cs.Art(folder, 'http://127.0.0.1:1/x', NoFixes(), check=False, by_hand=folder / 'by-hand.json')
        hand.games, hand.list = art.games, art.list
        expect('art found by hand is used as it says', hand.of('steam:5') and hand.of('steam:5')['cover_raw'] == 'https://example.org/five.png'
               and hand.of('steam:5')['shape'] == 'square' and hand.of('steam:5')['wide'] is None)
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def row(page, name):
    m = re.search(rf'<article [^>]*data-name="{re.escape(name.lower())}"[^>]*>.*?</article>', page, re.S)
    return m.group(0) if m else ''


def confirmed(base, data, cli, expect):
    """User 11-23: a fixed or waiting report turns into Works once a console presses Works on the release that fixed
    it or newer (1.0.10's apps send their version; a press again moves its time and version on). Older apps send
    none: their press counts by its time, for fixes from before 1.0.10."""
    racers = [r['id'] for r in json.loads(call(f'{base}/v1/reports.json')[1])['reports'] if r['key'] == 'steam:2']
    ids = ','.join(map(str, racers))
    works = lambda console, app='': call(f'{base}/v1/works?key=steam:2&console={console}&name=Racer&type=uevr'
                                         + (f'&app={app}' if app else ''), b'')
    counts = lambda page, label: int((re.search(r'<b>(\d+)</b><span>' + label, page) or [0, -1])[1])
    before = counts(call(f'{base}/')[1], 'fixed, try again')
    subprocess.run(cli + ['--fixed', '0.9.4', '--reports', ids], capture_output=True, text=True)
    page = call(f'{base}/')[1]
    expect('fixed: try it again before anyone confirms', 'Try it again' in row(page, 'Racer')
           and counts(page, 'fixed, try again') == before + 1)
    listed = json.loads(call(f'{base}/v1/confirm.json')[1])['games']
    expect('the app is told to ask for it (confirm.json)', listed.get('steam:2') == {'state': 'fixed', 'since': '0.9.4'})
    works('f' * 32, '0.9.3')
    page = call(f'{base}/')[1]
    expect('a Works from an app older than the fix doesn\'t confirm it', 'Try it again' in row(page, 'Racer'))
    works('f' * 32, '0.9.4')
    page = call(f'{base}/')[1]
    racer = row(page, 'Racer')
    expect('the same console pressing again on the fixed release confirms it',
           'Try it again' not in racer and '<span class="pill ok">Community tested</span>' in racer and 'Fixed in 0.9.4</small>' in racer
           and 'Works now (fixed in 0.9.4)' in racer and counts(page, 'fixed, try again') == before)
    expect('a press again is no new player', json.loads(call(f'{base}/v1/works.json')[1])['games'].get('steam:2') == 1)
    expect('confirmed: the app stops asking', 'steam:2' not in json.loads(call(f'{base}/v1/confirm.json')[1])['games'])
    subprocess.run(cli + ['--takeback', 'steam:2'], capture_output=True, text=True)
    expect('taken back: try it again', 'Try it again' in row(call(f'{base}/')[1], 'Racer'))
    works('a' * 32)   # an app before 1.0.10, after 0.9.4 came out
    expect('an older app\'s press after the release confirms a fix from before 1.0.10',
           'Try it again' not in row(call(f'{base}/')[1], 'Racer'))
    subprocess.run(cli + ['--takeback', 'steam:2'], capture_output=True, text=True)
    subprocess.run(cli + ['--fixed', '-', '--reports', ids], capture_output=True, text=True)
    subprocess.run(cli + ['--waiting', '0.9.4', '--reports', ids], capture_output=True, text=True)
    works('b' * 32, '0.9.3')
    page = call(f'{base}/')[1]
    expect('waiting: an older app\'s Works leaves it waiting', 'Waiting for info' in row(page, 'Racer'))
    works('b' * 32, '0.9.4')
    page = call(f'{base}/')[1]
    expect('waiting: a Works on the release it waits for answers it', 'Waiting for info' not in row(page, 'Racer')
           and counts(page, 'waiting for info') == 0)
    subprocess.run(cli + ['--takeback', 'steam:2'], capture_output=True, text=True)
    subprocess.run(cli + ['--waiting', '-', '--reports', ids], capture_output=True, text=True)


def fixed(base, data, cli, stopped, expect):
    """Racer's install report gets fixed by 0.9.4 (released 10 s before the test); SnowRunner's mod entry changes."""
    expect('release dates fetched', until(lambda: (Path(data) / 'releases.json').exists()))
    expect('only published releases kept', json.loads((Path(data) / 'releases.json').read_text()).keys() == {'0.9.4'})
    racer = next(r['id'] for r in json.loads(call(f'{base}/v1/reports.json')[1])['reports'] if r['key'] == 'steam:2')
    out = subprocess.run(cli + ['--fixed', 'v0.9.4', '--reports', str(racer)], capture_output=True, text=True).stdout
    page = call(f'{base}/')[1]
    expect('a report marked fixed', out.strip() == '1 marked'
           and json.loads(call(f'{base}/v1/reports.json')[1])['reports'][0]['fixed_in'] == '0.9.4')
    expect('its game says which release to try', 'Fixed in 0.9.4<' in row(page, 'Racer') and 'Try it again' in row(page, 'Racer')
           and 'Needs fixing' not in row(page, 'Racer'))
    expect('the counts leave it out of need fixing', re.search(r'<b>1</b><span>need fixing', page)
           and re.search(r'<b>1</b><span>fixed, try again', page))
    older = {**stopped, 'app': '0.9.3'}
    call(f'{base}/v1/report', json.dumps(older).encode())
    racer_row = row(call(f'{base}/')[1], 'Racer')
    expect('a later report from an older app does not count', 'Fixed in 0.9.4<' in racer_row
           and 'Older app, sent after the fix' in racer_row)
    newest = {**stopped, 'app': '0.9.4'}
    call(f'{base}/v1/report', json.dumps(newest).encode())
    expect('a later report from the newest app counts', 'Needs fixing' in row(call(f'{base}/')[1], 'Racer'))
    subprocess.run(cli + ['--fixed', '-', '--reports', str(racer)], capture_output=True, text=True)
    expect('a mark can be cleared', next(r for r in json.loads(call(f'{base}/v1/reports.json')[1])['reports']
                                         if r['id'] == racer)['fixed_in'] == '')
    reports = json.loads(call(f'{base}/v1/reports.json')[1])['reports']
    racers = [r['id'] for r in reports if r['key'] == 'steam:2']
    out = subprocess.run(cli + ['--waiting', 'v0.9.12', '--reports', ','.join(map(str, racers))],
                         capture_output=True, text=True).stdout
    page = call(f'{base}/')[1]
    expect('reports marked waiting for info', out.strip() == f'{len(racers)} waiting'
           and all(r['waiting'] == '0.9.12' for r in json.loads(call(f'{base}/v1/reports.json')[1])['reports']
                   if r['key'] == 'steam:2'))
    expect('its game waits for a newer report, not Needs fixing', 'Waiting for info' in row(page, 'Racer')
           and 'Send a report from 0.9.12 or newer' in row(page, 'Racer') and 'Needs fixing' not in row(page, 'Racer')
           and 'Waiting for a report from 0.9.12' in row(page, 'Racer'))
    expect('the counts put it under waiting for info', re.search(r'<b>1</b><span>waiting for info', page)
           and re.search(r'<b>1</b><span>need fixing', page))
    call(f'{base}/v1/report', json.dumps({**stopped, 'app': '0.9.4'}).encode())
    expect('a new report after it needs fixing again', 'Needs fixing' in row(call(f'{base}/')[1], 'Racer'))
    subprocess.run(cli + ['--waiting', '-', '--reports', ','.join(map(str, racers))], capture_output=True, text=True)
    expect('a waiting mark can be cleared', all(r['waiting'] == '' for r in json.loads(call(f'{base}/v1/reports.json')[1])['reports']
                                                if r['id'] in racers))
    racers = [r['id'] for r in json.loads(call(f'{base}/v1/reports.json')[1])['reports'] if r['key'] == 'steam:2']
    out = subprocess.run(cli + ['--waiting', '0.9.12', '--ask', 'Turn PS VR2 on first <b>', '--reports',
                                ','.join(map(str, racers))], capture_output=True, text=True).stdout
    racer_row = row(call(f'{base}/')[1], 'Racer')
    expect('a waiting mark can ask the player for something', out.strip() == f'{len(racers)} waiting'
           and 'Waiting for a report from 0.9.12</span><span class="ask">Turn PS VR2 on first &lt;b&gt;</span>' in racer_row
           and all(r['ask'] == 'Turn PS VR2 on first <b>' for r in json.loads(call(f'{base}/v1/reports.json')[1])['reports']
                   if r['id'] in racers))
    subprocess.run(cli + ['--waiting', '-', '--reports', ','.join(map(str, racers))], capture_output=True, text=True)
    expect('clearing the waiting mark clears its ask', all(r['ask'] == '' and r['waiting'] == '' for r in
                                                           json.loads(call(f'{base}/v1/reports.json')[1])['reports'] if r['id'] in racers))
    out = subprocess.run(cli + ['--blocked', 'Online only', '--reports', ','.join(map(str, racers))],
                         capture_output=True, text=True).stdout
    page = call(f'{base}/')[1]
    expect('a report Ghost VR can\'t fix leaves need fixing', out.strip() == f'{len(racers)} blocked'
           and 'Can’t be fixed</span>' in row(page, 'Racer') and 'Needs fixing' not in row(page, 'Racer')
           and 'Can’t be fixed in Ghost VR</span><span class="ask">Online only</span>' in row(page, 'Racer')
           and re.search(r'<b>1</b><span>can’t be fixed', page) is not None)
    subprocess.run(cli + ['--fixed', '0.9.4', '--reports', str(racers[-1])], capture_output=True, text=True)
    expect('a fix on the same game wins over can\'t be fixed', 'Fixed in 0.9.4<' in row(call(f'{base}/')[1], 'Racer'))
    subprocess.run(cli + ['--fixed', '-', '--reports', str(racers[-1])], capture_output=True, text=True)
    call(f'{base}/v1/report', json.dumps({**stopped, 'app': '0.9.4'}).encode())
    expect('a new report after it needs fixing again', 'Needs fixing' in row(call(f'{base}/')[1], 'Racer'))
    subprocess.run(cli + ['--blocked', '-', '--reports', ','.join(map(str, racers))], capture_output=True, text=True)
    expect('a can\'t-fix mark can be cleared', all(r['blocked'] == '' for r in json.loads(call(f'{base}/v1/reports.json')[1])['reports']
                                                  if r['id'] in racers))
    MAIN.update(sha='b' * 40, files={**FILES, 'modrecipes': {'steam:1465360': {'game': 'SnowRunner', 'v': 2}}})
    expect('fix data changed after the report is Fix added',
           until(lambda: 'Fix added</span><small class="again">' in row(call(f'{base}/')[1], 'SnowRunner')))
    changes = json.loads((Path(data) / 'fix-changes.json').read_text())
    expect('only the changed entry is noted', list(changes) == ['steam:1465360'])


def showcase(base, data, expect):
    clip = {'key': 'steam:2', 'name': 'Racer', 'type': 'uevr', 'title': 'FAKE79003', 'clip': '20261103_135803_00059342.webm',
            'bytes': 10, 'seconds': 83.5, 'console': 'c' * 32, 'app': '0.9.2'}
    code, _ = call(f'{base}/v1/showcase', json.dumps({**clip, 'title': 'NPXS40087'}).encode())
    expect('a clip from a system app is refused', code == 422)
    code, body = call(f'{base}/v1/showcase', json.dumps(clip).encode())
    started = json.loads(body)
    expect('a clip upload starts, in 2 MB parts', code == 200 and started['chunk'] == 2 * 1024 * 1024)
    sid, auth = started['id'], {'X-Token': started['token']}
    part = lambda offset, data: call(f'{base}/v1/showcase/{sid}/data?offset={offset}', data, 'PUT', auth)
    first = b'\x1a\x45\xdf\xa3' + b'abcd'
    expect('the first part is taken', json.loads(part(0, first)[1])['received'] == 8)
    expect('a part sent again is taken as there', json.loads(part(0, first)[1])['received'] == 8)
    expect('a part past the end is refused', part(20, b'xyzw')[0] == 409)
    host, port = urllib.parse.urlsplit(base).hostname, urllib.parse.urlsplit(base).port
    with socket.create_connection((host, port)) as cut:
        path = urllib.parse.urlsplit(f'{base}/v1/showcase/{sid}/data?offset=8')
        cut.sendall(f'PUT {path.path}?{path.query} HTTP/1.1\r\nHost: x\r\nX-Token: {started["token"]}\r\n'
                    f'Content-Length: 10\r\n\r\nef'.encode())
        cut.shutdown(socket.SHUT_WR)
        cut.settimeout(10)
        got = b''
        while chunk := cut.recv(4096):   # the status line and the body can come in separate segments
            got += chunk
        answer = got.decode(errors='replace')
    expect('a part cut off on the way is answered 503, so the app sends it again', answer.startswith('HTTP/1.0 503')
           and 'cut off' in answer)
    expect('a part without the token is refused', call(f'{base}/v1/showcase/{sid}/data?offset=8', b'ef', 'PUT')[0] == 404)
    expect('the last part is taken', json.loads(part(8, b'ef')[1])['received'] == 10)
    expect('a second copy of the clip is refused', call(f'{base}/v1/showcase', json.dumps(clip).encode())[0] == 422)
    code, body = call(f'{base}/v1/showcase/{sid}/done', b'', headers=auth)
    expect('the finished clip waits for review', code == 200 and json.loads(body)['state'] == 'review')
    review = lambda: next((m for m in FakeDiscord.messages.values() if m['channel'] == REVIEW), None)
    expect('the review post mentions the owner', until(lambda: review() and f'<@{OWNER}>' in review()['content']
           and review()['allowed_mentions'] == {'users': [OWNER]}))
    mid = next(k for k, m in FakeDiscord.messages.items() if m['channel'] == REVIEW)
    expect('the review post has ✅ and ❌ on it', until(lambda: FakeDiscord.reactions.get(mid) == {'✅', '❌'}))
    public = lambda: next((m for m in FakeDiscord.messages.values() if m['channel'] == PUBLIC), None)
    time.sleep(0.3)
    expect('nothing is public before the owner says so', public() is None)
    FakeDiscord.owner_reacts.add((mid, '✅'))
    expect('the owner’s ✅ posts it publicly', until(lambda: public() and f'/gvr/showcase/{sid}' in public()['content']))
    expect('the review post says it went out', until(lambda: review()['content'].startswith('✅ Posted')))
    status = json.loads(call(f'{base}/v1/showcase/{sid}', headers=auth)[1])
    expect('the sender sees it public', status['state'] == 'public' and status['page'].endswith(sid))
    expect('the page carries the video for Discord', 'og:video' in call(f'{base}/showcase/{sid}')[1])
    code, head = call(f'{base}/showcase/{sid}.webm', headers={'Range': 'bytes=0-3'}, raw=True)
    expect('the clip plays in ranges', code == 206 and head == b'\x1a\x45\xdf\xa3')
    expect('removing it takes it off', call(f'{base}/v1/showcase/{sid}', method='DELETE', headers=auth)[0] == 200)
    expect('…off Discord too', until(lambda: not FakeDiscord.messages))
    expect('…and off the disk', not list((Path(data) / 'showcase').iterdir()) and call(f'{base}/showcase/{sid}')[0] == 404)
    junk = json.loads(call(f'{base}/v1/showcase', json.dumps({**clip, 'clip': '20261103_135803_00059343.webm', 'bytes': 5}).encode())[1])
    call(f'{base}/v1/showcase/{junk["id"]}/data?offset=0', b'hello', 'PUT', {'X-Token': junk['token']})
    expect('a file that isn’t a video is refused', call(f'{base}/v1/showcase/{junk["id"]}/done', b'', headers={'X-Token': junk['token']})[0] == 409)
    expect('the owner is added to a new private support thread', until(lambda: FakeDiscord.added == ['3001']))
    call(f'{base}/v1/report', json.dumps({'key': 'steam:1'}).encode())



def previews(base, data, expect):
    """A real clip: Discord gets a small preview to play, and the post is its title and that video."""
    folder = Path(tempfile.mkdtemp(prefix='gvr-clip-'))
    made = subprocess.run(['ffmpeg', '-nostdin', '-loglevel', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=640x360:rate=30',
                           '-f', 'lavfi', '-i', 'sine', '-t', '2', '-c:v', 'libvpx-vp9', '-c:a', 'libopus',
                           str(folder / 'clip.webm')], capture_output=True) if shutil.which('ffmpeg') else None
    if not made or made.returncode:
        print('skip previews: no ffmpeg with VP9 here')
        return
    video = (folder / 'clip.webm').read_bytes()
    clip = {'key': 'ps4:CUSA07671', 'name': 'Racer', 'type': 'psvr', 'title': 'CUSA07671',
            'clip': '20261103_135803_00059350.webm', 'bytes': len(video), 'seconds': 2.0, 'console': 'f' * 32, 'app': '0.9.3'}
    started = json.loads(call(f'{base}/v1/showcase', json.dumps(clip).encode())[1])
    sid, auth = started['id'], {'X-Token': started['token']}
    call(f'{base}/v1/showcase/{sid}/data?offset=0', video, 'PUT', auth)
    call(f'{base}/v1/showcase/{sid}/done', b'', headers=auth)
    preview = f'/gvr/showcase/{sid}.preview.mp4'
    post = lambda channel: next((m for m in FakeDiscord.messages.values() if m['channel'] == channel), None)
    expect('the review post waits for the preview and plays it', until(lambda: post(REVIEW) and preview in post(REVIEW)['content'], 60))
    code, head = call(f'{base}/showcase/{sid}.preview.mp4', headers={'Range': 'bytes=0-7'}, raw=True)
    expect('the preview is an mp4, in ranges', code == 206 and head[4:8] == b'ftyp')
    expect('the page gives Discord the preview', f'og:video" content="https://theghostonline.dev{preview}"'
           in call(f'{base}/showcase/{sid}')[1])
    FakeDiscord.owner_reacts.add((next(k for k, m in FakeDiscord.messages.items() if m['channel'] == REVIEW), '✅'))
    expect('the public post is the title and the video, no link shown',
           until(lambda: post(PUBLIC) and re.fullmatch(r'\*\*Racer\*\* on PS VR2 with Ghost VR \(PS4 · PS VR\), 0:02 '
                                                       r'\[\u2800\]\(https://\S+\.preview\.mp4\)', post(PUBLIC)['content'])))
    call(f'{base}/v1/showcase/{sid}', method='DELETE', headers=auth)
    expect('removing it takes the preview too', until(lambda: not list((Path(data) / 'showcase').iterdir())))


if __name__ == '__main__':
    sys.exit(main())
