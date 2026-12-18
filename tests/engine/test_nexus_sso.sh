#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
# The Nexus Mods sign-in (engine/gv_nexus.cpp, the console's own code built for this Mac) against a stand-in server: it
# waits, takes the key once the page is authorised, gives it once, takes up a dropped line with Nexus's token, says so
# when there is no server, and refuses a name that isn't an app's. The page a phone sends the player's own key to: only
# at its random address, the key once and without the spaces of a paste, what the phone is told, gone after. Then gv-tool nxm: the page's download link in every
# form the browser can hold it, only this file's, only one that's still good; and gv-tool words, a library's loader.
set -euo pipefail
cd "$(dirname "$0")/../.."
[[ -x engine/out/gv-nexus && engine/out/gv-nexus -nt engine/gv_nexus.cpp ]] || engine/build_nexus.sh 2>/dev/null
[[ -x engine/out/gv-tool && engine/out/gv-tool -nt engine/gv_tool.c ]] || bash engine/build_tool.sh mac >/dev/null
python3 -I - <<'PY'
import json, re, subprocess, sys, tempfile, time, urllib.request, os
passed = failed = 0
def check(name, ok, seen=''):
    global passed, failed
    if ok: passed += 1
    else: failed += 1; print(f'FAIL {name}: {seen}')
def stub(*more):
    process = subprocess.Popen([sys.executable, '-I', 'tests/app/nexus_stub.py', *more], stdout=subprocess.PIPE, text=True)
    return process, int(process.stdout.readline().split()[1])
class App:
    def __init__(self, port):
        self.p = subprocess.Popen(['engine/out/gv-nexus', '--server', f'ws://127.0.0.1:{port}'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    def call(self, name, args='{}'):
        self.p.stdin.write(f'nexus.sso.{name} {args}\n'); self.p.stdin.flush()
        return json.loads(self.p.stdout.readline())
    def until(self, states, seconds=12):
        end = time.time() + seconds
        while time.time() < end:
            now = self.call('poll')
            if now['state'] in states: return now
            time.sleep(0.1)
        return now
get = lambda port, path: json.load(urllib.request.urlopen(f'http://127.0.0.1:{port}{path}'))

server, port = stub()
app = App(port)
check('idle', app.call('poll') == {'state': 'idle'})
check('no slug', 'switched on' in app.call('start', '{"slug":""}').get('error', ''))
check('bad slug', 'error' in app.call('start', '{"slug":"a b&c"}'))
began = app.call('start', '{"slug":"ghostvr"}')
check('page', re.fullmatch(r'https://www\.nexusmods\.com/sso\?id=[0-9a-f-]{36}&application=ghostvr', began.get('url', '')), began)
check('waiting', app.until({'waiting'})['state'] == 'waiting')
time.sleep(0.5)
check('still waiting', app.call('poll') == {'state': 'waiting'})
check('server knows it', get(port, f"/authorise?id={began['id']}")['known'])
done = app.until({'done', 'failed'})
check('key', done.get('key', '').startswith('stub-key-'), done)
check('once', app.call('poll') == {'state': 'idle'})
second = app.call('start', '{"slug":"ghostvr"}')
app.until({'waiting'})
third = app.call('start', '{"slug":"ghostvr"}')
app.until({'waiting'})
get(port, f"/authorise?id={second['id']}")
time.sleep(0.6)
check('an older sign-in says nothing', app.call('poll') == {'state': 'waiting'})
app.call('stop')
check('stopped', app.call('poll') == {'state': 'idle'})
server.kill()

server, port = stub('--drop', '1')
app = App(port)
began = app.call('start', '{"slug":"ghostvr"}')
app.until({'waiting'})
time.sleep(4)
get(port, f"/authorise?id={began['id']}")
check('taken up again', app.until({'done', 'failed'}).get('key', '').startswith('stub-key-'))
check('with the token', get(port, '/log') == ['hello new', 'hello again'], get(port, '/log'))
server.kill(); server.wait()
app.call('start', '{"slug":"ghostvr"}')
gone = app.until({'failed'}, 40)
check('no server', gone['state'] == 'failed' and 'didn’t answer' in gone['error'], gone)

# The player's own key from their phone: the page on the home network (here 127.0.0.1), the key once, what the phone shows.
import threading, urllib.error, urllib.parse, socket
class Page:
    def __init__(self):
        self.p = subprocess.Popen(['engine/out/gv-nexus', '--lan', '127.0.0.1'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    def call(self, name, args='{}'):
        self.p.stdin.write(f'nexus.keypage.{name} {args}\n'); self.p.stdin.flush()
        return json.loads(self.p.stdout.readline())
    def until(self, test, seconds=8):
        end = time.time() + seconds
        while time.time() < end:
            now = self.call('poll')
            if test(now): return now
            time.sleep(0.05)
        return now
def fetch(url, body=None, length=None):
    request = urllib.request.Request(url, data=body)
    if length is not None: request.add_header('Content-Length', str(length))
    try:
        with urllib.request.urlopen(request, timeout=40) as answer: return answer.status, dict(answer.headers), answer.read().decode()
    except urllib.error.HTTPError as error: return error.code, dict(error.headers), error.read().decode()
def closed(url, seconds=2):
    host, port = urllib.parse.urlsplit(url).hostname, urllib.parse.urlsplit(url).port
    end = time.time() + seconds
    while time.time() < end:
        try: socket.create_connection((host, port), timeout=0.5).close()
        except OSError: return True
        time.sleep(0.1)
    return False
send = lambda url, key: fetch(url, urllib.parse.urlencode({'key': key}).encode())

pg = Page()
check('key page idle', pg.call('poll') == {'state': 'idle'})
url = pg.call('start').get('url', '')
check('key page address', re.fullmatch(r'http://127\.0\.0\.1:\d+/[0-9a-f-]{36}', url), url)
token = url.rsplit('/', 1)[1]
status, _, body = fetch(url.rsplit('/', 1)[0] + '/guess')
check('another path finds nothing', status == 404 and token not in body, status)
status, head, body = fetch(url)
check('the form', status == 200 and 'Personal API Key' in body and f'action="/{token}"' in body and 'next.nexusmods.com/settings/api-keys' in body, status)
check('no caching, no referrer', head.get('Cache-Control') == 'no-store' and head.get('Referrer-Policy') == 'no-referrer', head)
status, _, body = send(url, 'not a key!')
check('not a key', 'look like a Nexus Mods API key' in body and pg.call('poll') == {'state': 'waiting'}, body[-300:])
key = 'Ab+c/D=e-F_g.H123456789=='
seen = {}
phone = threading.Thread(target=lambda: seen.update(zip(('status', 'head', 'body'), send(url, f' \n{key[:10]} {key[10:]}\n'))))
phone.start()
given = pg.until(lambda now: 'key' in now)
check('the key once, as pasted without spaces', given.get('key') == key and given.get('state') == 'checking', given)
check('not twice', 'key' not in pg.call('poll'))
pg.call('result', json.dumps({'ok': False, 'error': 'Nexus Mods didn’t take that key. Copy it again.'}))
phone.join(10)
check('the phone hears it didn’t work', 'didn’t take that key' in seen.get('body', '') and 'Personal API Key' in seen.get('body', ''), seen.get('body', '')[-300:])
check('waiting again', pg.call('poll') == {'state': 'waiting'})
seen.clear()
phone = threading.Thread(target=lambda: seen.update(zip(('status', 'head', 'body'), send(url, key))))
phone.start()
check('a second try', pg.until(lambda now: 'key' in now).get('key') == key)
pg.call('result', json.dumps({'ok': True, 'name': 'Tester <b>'}))
phone.join(10)
check('the phone hears it worked', 'Signed in' in seen.get('body', '') and 'Tester &lt;b&gt;' in seen.get('body', ''), seen.get('body', '')[-300:])
check('done', pg.call('poll') == {'state': 'done'})
check('the page is gone after', closed(url))
url = pg.call('start')['url']
seen.clear()
phone = threading.Thread(target=lambda: seen.update(zip(('status', 'head', 'body'), send(url, key))))
phone.start()
pg.until(lambda now: 'key' in now)
pg.call('result', json.dumps({'ok': True, 'name': 'Tester'}))
pg.call('stop')   # the panel closes as soon as the key works
phone.join(10)
check('the phone still hears it worked', 'Signed in' in seen.get('body', ''), seen.get('body', '')[-200:])
url = pg.call('start')['url']
newer = pg.call('start')['url']
check('a newer page ends the older one', closed(url) and not closed(newer, 0.5))
status, _, body = fetch(newer, b'key=x', length=10 ** 6)
check('too long', status == 413, status)
pg.call('stop')
check('stopped page', closed(newer) and pg.call('poll') == {'state': 'idle'})
pg.p.stdin.close(); pg.p.wait()

def tool(verb, **args):
    text = 'GVT1\n' + verb + '\n' + ''.join(f'{k}={v}\n' for k, v in args.items()) + '\n'
    return subprocess.run(['engine/out/gv-tool'], input=text, capture_output=True, text=True).stdout.strip().splitlines()[-1]
want, rest = 'nxm://bladeandsorcery/mods/528/files/9001', 'key=Ab_-9&expires=2000000000&user_id=12'
with tempfile.TemporaryDirectory() as work:
    path = os.path.join(work, 'memory')
    def nxm(body, **more):
        open(path, 'wb').write(body if isinstance(body, bytes) else body.encode())
        return tool('nxm', **{'want': want, 'after': 1900000000, 'file': path, **more})
    good = 'ok ' + json.dumps({'url': f'{want}?{rest}'}, separators=(',', ':'))
    check('plain', nxm(f'x\0{want}?{rest}\0') == good, nxm(f'x\0{want}?{rest}\0'))
    check('json', nxm('"url":"' + want.replace('/', r'\/') + '?' + rest.replace('&', r'&') + '"') == good)
    check('html', nxm(f'<a href="{want}?{rest.replace("&", "&amp;")}">') == good)
    check('utf16', nxm(f'{want}?{rest}"'.encode('utf-16le')) == good)
    check('percent', nxm(want.replace(':', '%3A').replace('/', '%2F') + '%3F' + rest.replace('=', '%3D').replace('&', '%26') + '&x=1') == good)
    check('another file', "other files' 1" in nxm(f'{want}7?{rest} '), nxm(f'{want}7?{rest} '))
    check('another game', nxm(f'nxm://skyrim/mods/528/files/9001?{rest} ').startswith('fail'))
    check('out of date', 'out of date 1' in nxm(f'{want}?{rest} ', after=2000000001))
    check('no key', 'out of date 1' in nxm(f'{want}?expires=2000000000 '))
    check('older, then ours', nxm(f'{want}?key=old&expires=1800000000 {want}?{rest} ') == good)
    check('bad want', nxm('', want='nxm://a b').startswith('fail') and nxm('', want='https://x').startswith('fail'))
    open(path, 'wb').write(b'\0\0mscorlib\0MelonLoader\0MyBepInExtra\0')
    check('words', tool('words', path=path, words='BepInEx|MelonLoader') == 'ok {"words":["MelonLoader"]}', tool('words', path=path, words='BepInEx|MelonLoader'))
    check('no words', tool('words', path=path, words='UnityModManager') == 'ok {"words":[]}')
    check('no file', tool('words', path=path + 'x', words='a').startswith('fail'))
print(f'nexus sign-in and links: {passed} passed, {failed} failed')
sys.exit(failed > 0)
PY
