#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""tools/gvr_desk.py with a fake GitHub and a fake Discord: a mod goes from its maker's link to every player with no hand
edits, what isn't right is said to its maker, nobody ticks their own mod or a payload that isn't theirs to tick, files
changed under a tag wait, a mod taken off stays off until it's ticked again, a forged press does nothing, nothing is
posted twice after a restart, and the app takes the feed that comes out."""
import copy, hashlib, io, json, re, shutil, subprocess, sys, tempfile, threading, time, urllib.parse, zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DATA = ROOT / 'app/ghost-vr/src/data'
sys.path.append(str(ROOT / 'tools'))
import gvr_desk as gd, gvr_mods as gm

failed = 0
def expect(name, ok, more=''):
    global failed
    failed += not ok
    print(f'{"ok  " if ok else "FAIL"} {name}{"" if ok else f": {str(more)[:900]}"}')


# --- Discord's signature ------------------------------------------------------------------------------
def sign(seed, message):
    h = hashlib.sha512(seed).digest()
    a = int.from_bytes(h[:32], 'little') & (1 << 254) - 8 | 1 << 254
    def pack(point):
        z = pow(point[2], gd.P - 2, gd.P)
        x, y = point[0] * z % gd.P, point[1] * z % gd.P
        return (y | (x & 1) << 255).to_bytes(32, 'little')
    public = pack(gd._mul(a, gd.BASE))
    r = int.from_bytes(hashlib.sha512(h[32:] + message).digest(), 'little') % gd.L
    big = pack(gd._mul(r, gd.BASE))
    k = int.from_bytes(hashlib.sha512(big + public + message).digest(), 'little') % gd.L
    return public.hex(), (big + ((r + k * a) % gd.L).to_bytes(32, 'little')).hex()


for seed, public, message, signature in (   # RFC 8032, 7.1
        ('9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60', 'd75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a', '',
         'e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b'),
        ('c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7', 'fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025', 'af82',
         '6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a')):
    m = bytes.fromhex(message)
    expect('a signature from the standard’s own examples', gd.verify(public, signature, m) and sign(bytes.fromhex(seed), m) == (public, signature))
    wrong = [(public, signature[:-2] + '10', m), (public, signature, m + b'x'), ('00' + public[2:], signature, m), (public, '', m), (public, 'zz' * 64, m), (None, signature, m),
             (public, signature[:64] + (int.from_bytes(bytes.fromhex(signature[64:]), 'little') + gd.L).to_bytes(32, 'little').hex(), m)]
    expect('and nothing near it', not any(gd.verify(*one) for one in wrong))
SEED = b'discord' * 4 + b'key!'
KEY = sign(SEED, b'')[0]


# --- GitHub -------------------------------------------------------------------------------------------
REPOS = {}   # 'owner/name' -> {commit, files: {path: bytes}, releases, about}
ASSETS, GH = {}, {'limited': False, 'down': False, 'asked': []}


class GitHub(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def say(self, code, data=b'', **headers):
        self.send_response(code)
        for name, value in headers.items():
            self.send_header(name.replace('_', '-'), value)
        self.send_header('Content-Length', str(len(data))); self.end_headers(); self.wfile.write(data)

    def do_GET(self):
        path = urllib.parse.unquote(urllib.parse.urlparse(self.path).path)
        GH['asked'].append(path)
        if GH['down']:
            return self.say(502)
        if path in ASSETS:
            data, part = ASSETS[path], re.fullmatch(r'bytes=(\d+)-(\d+)', self.headers.get('Range', ''))
            return self.say(206, data[int(part[1]):int(part[2]) + 1]) if part else self.say(200, data)
        m = re.fullmatch(r'/git/([\w.-]+/[\w.-]+)\.git/info/refs', path)
        if m:
            repo = REPOS.get(m[1].lower())
            if not repo:
                return self.say(401)
            text = f'001e# service=git-upload-pack\n0000015a{repo["commit"]} HEAD\0multi_ack symref=HEAD:refs/heads/main agent=x\n003d{repo["commit"]} refs/heads/main\n'
            return self.say(200, (text + ''.join(f'003f{hashlib.sha1(r["tag_name"].encode()).hexdigest()} refs/tags/{r["tag_name"]}\n' for r in repo['releases'])).encode())
        m = re.fullmatch(r'/raw/([\w.-]+/[\w.-]+)/([0-9a-f]{40})/(.+)', path)
        if m:
            repo = REPOS.get(m[1].lower())
            return self.say(200, repo['files'][m[3]]) if repo and repo['commit'] == m[2] and m[3] in repo['files'] else self.say(404)
        if GH['limited']:
            return self.say(403, X_RateLimit_Reset=str(int(Clock.now + 1800)))
        m = re.fullmatch(r'/api/repos/([\w.-]+/[\w.-]+)(/releases)?', path)
        repo = REPOS.get(m[1].lower()) if m else None
        self.say(200, json.dumps(repo['releases'] if m[2] else repo['about']).encode()) if repo else self.say(404)


server = ThreadingHTTPServer(('127.0.0.1', 0), GitHub)
threading.Thread(target=server.serve_forever, daemon=True).start()
HOST = f'http://127.0.0.1:{server.server_port}'


def zipped(files):
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w') as z:
        for name, data in files.items():
            z.writestr(zipfile.ZipInfo(name), data)
    return out.getvalue()


def release(repo, tag, files, **more):
    assets = []
    for name, data in files.items():
        path = f'/{repo}/releases/download/{tag}/{name}'
        ASSETS[path] = data
        assets.append({'name': name, 'size': len(data), 'digest': f'sha256:{hashlib.sha256(data).hexdigest()}', 'browser_download_url': HOST + path, 'download_count': 5})
    n = len(REPOS.get(repo.lower(), {}).get('releases', []))
    return {'tag_name': tag, 'published_at': f'2026-12-{10 + n:02}T10:00:00Z', 'draft': False, 'prerelease': False, 'body': f'What {tag} brings', 'assets': assets, **more}


def put(repo, manifest=None, files=None, releases=None, **about):
    """A repository as its maker leaves it; a new commit each time."""
    one = REPOS.setdefault(repo.lower(), {'files': {}, 'releases': [], 'about': {'full_name': repo, 'created_at': '2026-01-01T00:00:00Z'}, 'n': 0})
    one['n'] += 1
    one['commit'] = hashlib.sha1(f'{repo}{one["n"]}'.encode()).hexdigest()
    if manifest is not None:
        one['files']['ghostvr.json'] = manifest if isinstance(manifest, bytes) else json.dumps(manifest).encode()
    one['files'].update(files or {})
    one['releases'] += releases or []
    one['about'].update(about)
    return one


# --- Discord ------------------------------------------------------------------------------------------
class Refused(Exception):
    def __init__(self, code):
        super().__init__(str(code)); self.code = code


class Discord:
    """What the bot writes, kept the way Discord keeps it."""
    def __init__(self):
        self.messages, self.threads, self.roles, self.log, self.n = {}, {}, {}, [], 1000
        self.people = {'10': 'maker', '11': 'reviewer_ann', '12': 'mod_bob', '13': 'nobody', '14': 'fixer', '1': 'theghostonline'}
        self.fail, self.replies, self.files = 0, [], []

    def call(self, method, path, body=None, files=None):
        if self.fail:
            self.fail -= 1
            raise Refused(500)
        self.log.append((method, path, body))
        self.n += 1
        m = re.fullmatch(r'/channels/(\w+)/messages(?:/(\w+))?', path)
        if m and method == 'POST':
            if m[1].startswith('t') and m[1] not in self.threads:
                raise Refused(404)
            self.messages[str(self.n)] = {'channel': m[1], **body}
            if files:
                self.files.append((m[1], files))
            return {'id': str(self.n)}
        if m and method == 'PATCH':
            key = m[2] if m[2] in self.messages else f'first-{m[2]}'
            if key not in self.messages:
                raise Refused(404)
            self.messages[key].update(body)
            return {}
        m = re.fullmatch(r'/channels/(\w+)/threads', path)
        if m:
            tid = f't{self.n}'
            self.threads[tid] = {'in': m[1], **body}
            if 'message' in body:
                self.messages[f'first-{tid}'] = {'channel': tid, **body['message']}
            return {'id': tid}
        if path.startswith('/guilds/G/members/search'):
            q = urllib.parse.parse_qs(path.split('?')[1])['query'][0]
            return [{'user': {'id': i, 'username': n}} for i, n in self.people.items() if n.startswith(q)]
        m = re.fullmatch(r'/guilds/G/members/(\d+)(?:/roles/([\w-]+))?', path)
        if m:
            if m[1] not in self.people:
                raise Refused(404)
            if m[2]:
                self.roles.setdefault(m[1], set()).add(m[2])
                return None
            return {'user': {'id': m[1], 'username': self.people[m[1]]}}
        if path.startswith('/webhooks/'):
            self.replies.append(body)
            return {}
        if path == '/channels/vrmods':
            return {'available_tags': [{'id': 'tag-pc', 'name': 'PC VR'}, {'id': 'tag-ps5', 'name': 'PS5'}]}
        if path.startswith('/channels/t') and method == 'PATCH':
            self.threads[path.split('/')[2]].update(body)
            return {}
        raise AssertionError(f'{method} {path}')

    def inside(self, channel):
        return [one for one in self.messages.values() if one['channel'] == channel]


CONF = {'key': KEY, 'guild': 'G', 'owner': '1', 'channels': {'mod-review': 'review', 'make-mods': 'make', 'vr-mods': 'vrmods'},
        'roles': {'Mod': 'r-mod', 'Reviewer': 'r-rev', 'VR Creator': 'r-creator', 'Ghost VR': 'r-gvr', 'VR Fixer': 'r-fixer', 'VR Releases': 'r-rel'}}


class Fixes:
    data = {name: json.loads((DATA / f'{name}.json').read_text()) for name in ('payloadmods', 'titlemods', 'modrecipes', 'uevrpacks')}
    about = {name: json.loads((DATA / f'{name}.json').read_text()) for name in ('modabout', 'uevrcredits')}
    get, extra = (lambda self: self.data), (lambda self: self.about)


class Art:
    sized = staticmethod(lambda url, width: f'{url}?w={width}')
    def __init__(self):
        games = [one for game in json.loads((ROOT / 'app/ghost-vr/src/catalog/catalog.json').read_text())['games'] for one in [game, *game.get('v', [])]]
        self.rows = {one['k']: [one['n'], one['t'], one.get('s', ''), one.get('p') or 0, ''] for one in games}
        self.titles = {title: one['k'] for one in games for title in [*((one.get('i') or {}).get('ps5') or []), *((one.get('i') or {}).get('ps4') or [])]}
    def entries(self):
        return self.rows
    def of(self, key, name=''):
        return {'wide_raw': 'https://pics.example/x.jpg'}


class Store:
    presses = {}
    def mod_works(self):
        return self.presses


folder = tempfile.mkdtemp(prefix='gvr-desk-')
discord, store, art = Discord(), Store(), Art()
ffmpeg = shutil.which('ffmpeg') or ''


def start():
    mods = gm.Mods(folder, Fixes(), art, dict, gm.Stats(folder, f'{HOST}/api'), lambda: {'my-mod': [{'fw': '13.60', 'works': 2, 'fails': 1}]})
    mods.desk = gd.Desk(folder, mods, mods.fixes, art, discord, CONF, f'{HOST}/api', f'{HOST}/raw', f'{HOST}/git', ffmpeg, 0, store)
    mods.build_all()   # the games it knows
    return mods, mods.desk


class Clock:   # the desk's time, moved by the test
    now = time.time()
    time = staticmethod(lambda: Clock.now)


gd.time = Clock
mods, desk = start()


def rounds(n=1, after=0):
    Clock.now += after
    for _ in range(n):
        Clock.now += 1
        desk.round()


def press(who, custom, kind=3, fields=None, roles=(), guild='G', stamp=None, forged=False, **data):
    """What Discord sends when someone presses something, signed as Discord signs it."""
    body = {'type': kind, 'guild_id': guild, 'token': 'tok', 'application_id': 'app', 'member': {'user': {'id': who, 'username': discord.people[who], 'global_name': discord.people[who]}, 'roles': list(roles)},
            'data': {'custom_id': custom, **({'components': [{'type': 18, 'component': {'type': 4, 'custom_id': k, 'value': v}} for k, v in fields.items()]} if fields else {}), **data}}
    raw, stamp = json.dumps(body).encode(), str(int(Clock.now) if stamp is None else stamp)
    signature = sign(SEED, stamp.encode() + raw)[1]
    return desk.interaction({'X-Signature-Ed25519': signature, 'X-Signature-Timestamp': stamp}, raw + (b' ' if forged else b''))


def text(answer):
    return answer[1].get('data', {}).get('content', '')


def cards(mid):
    return [one for one in discord.inside('review') if any(f':{mid}:' in b.get('custom_id', '') for row in one.get('components') or [] for b in row['components'])]


def buttons(message):
    return [b['label'] for row in message['components'] for b in row['components']]


ANN, BOB = ('r-rev',), ('r-mod',)
PC = {'schema': 1, 'id': 'my-mod', 'name': 'My Mod', 'author': 'Maker', 'discord': '@Maker', 'games': ['1465360'], 'kind': 'pcfiles', 'summary': 'Puts it in VR', 'license': 'MIT',
      'install': {'exe': 'SnowRunner.exe', 'vr': 'openxr', 'overrides': ['dxgi'], 'downloads': [{'asset': 'MyMod-*.zip'}]}, 'links': {'donate': 'https://ko-fi.com/maker'}}
MOD = lambda n: {f'MyMod-{n}.zip': zipped({'dxgi.dll': f'MZ{n}'.encode()})}

# --- from a link to every player ---------------------------------------------------------------------------
rounds()
first = len(discord.threads)
rounds(12)
own = {mod['id'] for mod in mods.all() if mod['kind'] != 'uevr'}
expect('the app’s own mods each get one post, one a pass, and nobody is pinged', first == 1 and len(discord.threads) == len(own) == 7
       and not any('<@&' in one.get('content', '') for one in discord.messages.values()), (first, len(discord.threads), len(own)))
answer = press('10', 'mod:add')
expect('Add a mod opens a form', answer[0] == 200 and answer[1]['type'] == 9 and answer[1]['data']['components'][0]['component']['custom_id'] == 'repo')
put('Maker/mymod', releases=[release('Maker/mymod', 'v1', MOD(1))])
answer = press('10', 'mod:add', 5, {'repo': 'https://github.com/Maker/mymod'})
expect('it answers at once that it’s looking', answer[1] == {'type': 5, 'data': {'flags': 64}})
rounds()
reply = discord.replies[-1]
expect('no ghostvr.json: the maker gets one to begin with and a button that makes it', '```json' in reply['content'] and reply['components'][0]['components'][0]['url'] == 'https://theghostonline.dev/gvr/mods/submit?repo=Maker/mymod' and desk.status('maker/mymod')['create'].startswith('https://github.com/Maker/mymod/new/main?filename=ghostvr.json&value='), reply)
expect('nobody else hears of it', not discord.inside('review') and desk.status('maker/mymod')['state'] == 'problems' and json.loads(desk.status('maker/mymod')['starter'])['author'] == 'Maker')
picture = subprocess.run([ffmpeg, '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=2400x900', '-frames:v', '1', '-f', 'image2pipe', '-c:v', 'png', '-'], capture_output=True).stdout if ffmpeg else b''
PC['banner'] = 'media/banner.png'
put('Maker/mymod', {**PC, 'shots': ['media/no.png', 'media/fake.jpg'], 'games': ['999999999']}, {'media/banner.png': picture, 'media/fake.jpg': b'<html>'})
press('10', 'mod:add', 5, {'repo': 'maker/mymod'}); rounds()
expect('a mistake in the file is said to them alone', 'isn’t in Ghost VR’s list yet' in discord.replies[-1]['content'] and not discord.inside('review'), discord.replies[-1])
put('Maker/mymod', {**PC, 'shots': ['media/no.png', 'media/fake.jpg']})
press('10', 'mod:add', 5, {'repo': 'maker/mymod'}); rounds()
expect('once it’s right they’re told a reviewer is next', 'passed every check' in discord.replies[-1]['content'] and 'your own thread' in discord.replies[-1]['content'], discord.replies[-1])
card = cards('my-mod')[0]
expect('a card waits in review, with what to look at', len(cards('my-mod')) == 1 and buttons(card) == ['Approve', 'Ask', 'Decline', 'Repository'] and 'dxgi.dll' in card['embeds'][0]['description'], card)
thread = next((tid for tid, one in discord.threads.items() if one['in'] == 'make'), None)
expect('and their own private thread is open, with them in it', thread and discord.threads[thread]['type'] == 12 and '<@10>' in discord.inside(thread)[0]['content'])
expect('it isn’t in the app yet, and nobody has a role', 'my-mod' not in mods.build_feed()['mods'] and not discord.roles)
if ffmpeg:
    banner = card['embeds'][0].get('image', {}).get('url', '')
    made = desk.pictures / banner.rsplit('/', 1)[-1]
    size = subprocess.run([ffmpeg.replace('ffmpeg', 'ffprobe'), '-v', 'error', '-show_entries', 'stream=width,height', '-of', 'csv=p=0', str(made)], capture_output=True, text=True).stdout.strip()
    expect('the banner is made small and kept here', banner.startswith('https://theghostonline.dev/gvr/mods/art/') and size == '1280,720', (banner, size))
expect('pictures that can’t be used are said, not shown', 'isn’t in the repository' in card['embeds'][0]['description'] and 'isn’t a JPEG' in card['embeds'][0]['description'], card)
OK = 'mv:ok:my-mod:1'
expect('a player can’t approve it', 'Only reviewers' in text(press('13', OK)))
expect('its maker can’t, reviewer or not', 'your own mod' in text(press('10', OK, roles=ANN)))
expect('a forged press does nothing', press('11', OK, roles=ANN, forged=True)[0] == 401 and press('11', OK, roles=ANN, stamp=int(Clock.now) - 4000)[0] == 401 and desk.by_id('my-mod')['state'] == 'review')
expect('nor one from another server', 'only works in' in text(press('11', OK, roles=ANN, guild='X')))
answer = press('11', OK, roles=ANN)
expect('a reviewer approves it and the card says so', answer[1]['type'] == 7 and answer[1]['data']['content'].startswith('**In the app** by reviewer\\_ann'), answer)
feed = mods.build_feed()
expect('it’s in the feed with its maker’s name and links', feed['mods']['my-mod']['by'] == 'Maker' and feed['mods']['my-mod']['links'] == {'source': 'https://github.com/Maker/mymod', 'donate': 'https://ko-fi.com/maker'} and feed['mods']['my-mod']['added'])
expect('two presses at once: the second is told', 'Someone was first' in text(press('12', OK, roles=BOB)))
rounds(2)
post = next((one for one in discord.threads.values() if one['in'] == 'vrmods' and one['name'].startswith('My Mod')), None)
expect('it has its post, tagged and pinged once', post and post['applied_tags'] == ['tag-pc'] and '<@&r-rel>' in post['message']['content'] and post['message']['allowed_mentions'] == {'roles': ['r-rel']}, post)
expect('its maker has the role and the good news', discord.roles == {'10': {'r-creator', 'r-gvr'}} and 'is in Ghost VR' in discord.inside(thread)[-1]['content'])
expect('the pages show it with what players say', 'ko-fi.com/maker' in mods.mod_page('my-mod') and '<td>13.60</td><td>2</td><td>1</td>' in mods.mod_page('my-mod') and 'My Mod' in mods.maker_page('maker'))
mods.built.clear(); snapshot = (len(discord.messages), len(discord.threads))
mods, desk = start(); rounds(3)
expect('a restart posts nothing twice', (len(discord.messages), len(discord.threads)) == snapshot, (snapshot, len(discord.messages), len(discord.threads)))

# --- updates ----------------------------------------------------------------------------------------------------
put('Maker/mymod', releases=[release('Maker/mymod', 'v2', MOD(2))])
rounds(2, 700)
row = desk.by_id('my-mod')
expect('a new release goes out by itself, with a word in its post', row['live']['tag'] == 'v2' and row['state'] == 'live' and len(cards('my-mod')) == 1
       and any(one.get('content', '').startswith('**v2** is out. What v2 brings') for one in discord.messages.values()), row['live']['tag'])
asked = len(GH['asked']); rounds(1, 60)
expect('between looks GitHub is left alone', len(GH['asked']) == asked)
swap = REPOS['maker/mymod']['releases'][-1]['assets'][0]
data = zipped({'dxgi.dll': b'MZ something else'})
swap.update(size=len(data), digest=f'sha256:{hashlib.sha256(data).hexdigest()}'); ASSETS[swap['browser_download_url'][len(HOST):]] = data
put('Maker/mymod'); rounds(2, 700)
row = desk.by_id('my-mod')
expect('files changed under the same tag wait for a reviewer', row['state'] == 'review' and 'changed under the same release tag' in row['flags'][0] and f':{row["rev"]}' in json.dumps(cards('my-mod')[-1]['components']), row['flags'])
expect('what was live stays live meanwhile', mods.build_feed()['mods']['my-mod']['install']['parts'][0]['sha256'] != swap['digest'][7:])
expect('the old card can’t be used any more', 'older version' in text(press('11', 'mv:pull:my-mod:1', roles=ANN)) and any(one.get('content', '').startswith('An older version') for one in discord.inside('review')))
rev = row['rev']
expect('Decline asks why first', press('12', f'mv:no:my-mod:{rev}', roles=BOB)[1]['type'] == 9)
answer = press('12', f'mv:no:my-mod:{rev}', 5, {'why': 'Why did v2 change? @everyone [x](https://evil.example)'}, BOB)
expect('declined, with the reason in their thread and no way to ping or hide a link', answer[1]['data']['content'].startswith('**Declined** by mod\\_bob (the one before it is live)'), answer[1]['data']['content'])
rounds()
told = discord.inside(thread)[-1]
expect('', '\\@everyone \\[x\\](https://evil.example)' in told['content'] and told['allowed_mentions'] == {'users': ['10']}, told)
put('Maker/mymod'); rounds(1, 700)
expect('the same files again: still declined, no new card', desk.by_id('my-mod')['state'] == 'live' and desk.by_id('my-mod')['rev'] == rev)
put('Maker/mymod', {**PC, 'install': {**PC['install'], 'args': '-dev'}}, releases=[release('Maker/mymod', 'v3', MOD(3))]); rounds(1, 700)
row = desk.by_id('my-mod')
expect('an update that starts the game in another way waits too', row['state'] == 'review' and 'another way' in row['flags'][0], row['flags'])
expect('Ask puts the question in their thread', press('11', f'mv:ask:my-mod:{row["rev"]}', 5, {'why': 'What is -dev for?'}, ANN)[1]['data']['content'].startswith('**Waiting for its maker**, asked by'))
rounds()
expect('', 'What is -dev for?' in discord.inside(thread)[-1]['content'] and buttons(discord.inside(thread)[-1]) == ['Check again', 'Take it off the list'])
expect('only they can press what’s in it', 'Only the mod’s maker' in text(press('13', 'mod:check:my-mod')))
press('10', 'mod:check:my-mod'); rounds()
row = desk.by_id('my-mod')
expect('they answer, and the reviewer has it back', row['state'] == 'review' and any('answered' in one for one in row['notes']) and 'passed every check' in discord.replies[-1]['content'])
press('11', f'mv:ok:my-mod:{row["rev"]}', roles=ANN); rounds()
expect('approved, the update is out', mods.build_feed()['mods']['my-mod']['tag'] == 'v3' and 'v3** is out to every player' in discord.inside(thread)[-1]['content'])
put('Maker/mymod', b'{"schema": 1,'); rounds(1, 700)
expect('a broken file later on: what’s live stays, and they’re told once', desk.by_id('my-mod')['state'] == 'live' and 'isn’t right JSON' in discord.inside(thread)[-1]['content'], discord.inside(thread)[-1])
n = len(discord.inside(thread)); put('Maker/mymod', b'{"schema": 1,'); rounds(2, 700)
expect('', len(discord.inside(thread)) == n)
put('Maker/mymod', {**PC, 'install': {**PC['install'], 'args': '-dev'}}); rounds(1, 700)

# --- payloads -------------------------------------------------------------------------------------------------------
ELF = b'\x7fELF' + b'\0' * 60
VR = {'schema': 1, 'name': 'Pad VR', 'author': 'Maker', 'games': ['PPSA77777'], 'gameName': 'Brand New Game', 'kind': 'payload', 'summary': 'x', 'license': 'MIT', 'firmware': ['13.60'],
      'install': {'resident': {'asset': 'vr.elf', 'log': '/data/padvr/log.txt'}}}
put('Maker/padvr', VR, releases=[release('Maker/padvr', 'v1', {'vr.elf': ELF + b'1'})], parent={'full_name': 'someone/original'})
desk.submit('github.com/maker/padvr'); rounds(2)   # from the web page, without Discord
card = cards('pad-vr')[0]
expect('a payload’s card says whose tick it needs, and that it’s a fork', 'only <@1> can approve' in card['embeds'][0]['description'] and 'a fork of someone/original' in card['embeds'][0]['description'].replace('\\', ''), card)
expect('a reviewer can’t approve it, nor a mod, nor trust it', all('only theghostonline' in text(press(who, f'mv:{do}:pad-vr:1', roles=role)).lower() for who, role, do in (('11', ANN, 'ok'), ('12', BOB, 'ok'), ('12', BOB, 'trust'))))
press('1', 'mv:ok:pad-vr:1'); rounds(3)
feed = mods.build_feed()
expect('the owner can; a game the app doesn’t have comes with it', feed['mods']['pad-vr']['install']['pins'][0]['asset'] == 'vr.elf' and feed['games'] == [{'k': 'ps5:PPSA77777', 'n': 'Brand New Game', 'ids': ['PPSA77777']}] and 'Brand New Game' in mods.mod_page('pad-vr'))
expect('no Discord name in the file: no thread and no role', not desk.by_id('pad-vr').get('thread') and 'logs' not in feed['mods']['pad-vr'] and feed['mods']['my-mod']['logs'] is True)
put('Maker/padvr', releases=[release('Maker/padvr', 'v2', {'vr.elf': ELF + b'2'})]); rounds(1, 700)
expect('its update waits for the owner', desk.by_id('pad-vr')['state'] == 'review' and 'runs on the console' in desk.by_id('pad-vr')['flags'][0])
press('1', 'mv:trust:pad-vr:2'); press('1', 'mv:ok:pad-vr:2')
put('Maker/padvr', releases=[release('Maker/padvr', 'v3', {'vr.elf': ELF + b'3'})]); rounds(1, 700)
expect('once trusted, the next goes out by itself', desk.by_id('pad-vr')['state'] == 'live' and mods.build_feed()['mods']['pad-vr']['tag'] == 'v3')
put('Maker/padvr', {**VR, 'discord': 'reviewer_ann'}); rounds(3, 90000)
expect('a name put in later gets its thread and role', discord.roles.get('11') == {'r-creator', 'r-gvr'}, desk.by_id('pad-vr'))

# --- off the list ---------------------------------------------------------------------------------------------------
rev = desk.by_id('my-mod')['rev']
press('12', f'mv:pull:my-mod:{rev}', 5, {'why': 'It crashes the game since v3'}, BOB); rounds(2)
feed = mods.build_feed()
expect('taken off: out of the list, its reason with it for those who have it', 'my-mod' not in feed['mods'] and feed['pulled']['my-mod']['why'] == 'It crashes the game since v3' and feed['pulled']['my-mod']['install'])
post = next(tid for tid, one in discord.threads.items() if one.get('name', '').startswith('My Mod ·'))
expect('its post is closed with why', discord.threads[post]['locked'] and 'crashes the game' in discord.inside(post)[-1]['content'])
put('Maker/mymod', releases=[release('Maker/mymod', 'v4', MOD(4))]); press('10', 'mod:check:my-mod'); rounds(2)
row = desk.by_id('my-mod')
expect('a fixed version waits for a reviewer, and stays off meanwhile', row['state'] == 'review' and 'my-mod' not in mods.build_feed()['mods'] and 'my-mod' in mods.build_feed()['pulled'])
press('11', f'mv:ok:my-mod:{row["rev"]}', roles=ANN); rounds(3)
expect('approved, it’s back with a new post', mods.build_feed()['mods']['my-mod']['tag'] == 'v4' and 'my-mod' not in mods.build_feed()['pulled'] and sum(one.get('name', '').startswith('My Mod ·') for one in discord.threads.values()) == 2)
expect('its maker takes it off themselves', press('10', 'mod:off:my-mod')[1]['type'] == 9 and 'off the list' in text(press('10', 'mod:off:my-mod', 5, {'why': 'Rewriting it'})) and mods.build_feed()['pulled']['my-mod']['why'] == 'Rewriting it')
press('10', 'mod:check:my-mod'); rounds()
press('11', f'mv:ok:my-mod:{desk.by_id("my-mod")["rev"]}', roles=ANN); rounds()
REPOS['maker/mymod']['files'].pop('ghostvr.json'); put('Maker/mymod'); rounds(1, 700)
expect('the file gone from the repository: a day of grace', 'my-mod' in mods.build_feed()['mods'])
rounds(2, 90000)
expect('then it’s off the list', 'my-mod' in mods.build_feed()['pulled'] and 'Its maker took it off' in mods.build_feed()['pulled']['my-mod']['why'])

# --- whose it is -----------------------------------------------------------------------------------------------------
desk.submit('Timguin-87/Snowrunner-VR'); put('Timguin-87/Snowrunner-VR', releases=[release('Timguin-87/Snowrunner-VR', 'v1.2', {'dxgi.dll': b'MZ'})]); rounds()
mine = json.loads(desk.status('Timguin-87/Snowrunner-VR')['starter'])
expect('a maker the app already knows gets their file filled in', mine['id'] == 'snowrunner-vr' and mine['games'] == ['1465360'] and mine['install'] == {'exe': 'SnowRunner.exe', 'vr': 'openxr', 'overrides': ['dxgi'], 'downloads': [{'asset': 'dxgi.dll'}]}, mine)
put('Timguin-87/Snowrunner-VR', mine); desk.submit('Timguin-87/Snowrunner-VR'); rounds()
press('11', 'mv:ok:snowrunner-vr:1', roles=ANN)
listed = [mod for mod in mods.build_all() if mod['games'][0] == 'steam:1465360']
expect('sent back as it is, it takes the app’s entry over', len(listed) == 1 and listed[0]['own'] is False, [m['id'] for m in listed])
put('Thief/copy', {**PC, 'id': 'vivr'}, releases=[release('Thief/copy', 'v1', MOD(1))]); desk.submit('Thief/copy'); rounds()
expect('nobody takes another’s id', 'is the app’s own name for VIVR by thenayr' in desk.status('Thief/copy')['problems'][0])
put('Thief/copy', {**PC, 'id': 'pad-vr'}); desk.submit('Thief/copy'); rounds()
expect('', 'belongs to another mod' in desk.status('Thief/copy')['problems'][0])
put('Thief/copy', {**PC, 'id': 'dump'}, releases=[release('Thief/copy', 'v2', {'MyMod-9.zip': zipped({'eboot.bin': b'x'})})]); desk.submit('Thief/copy'); rounds()
expect('a game’s own files never reach a reviewer', 'a console game’s own program' in desk.status('Thief/copy')['problems'][0] and not cards('dump'))
REPOS['rival/miside'] = None; del REPOS['rival/miside']
put('bep/loader', releases=[release('bep/loader', 'v6', {'Loader.zip': zipped({'winhttp.dll': b'MZ'})})])
put('Rival/miside', {**PC, 'id': 'rival', 'name': 'Rival', 'games': ['2527500'], 'install': {'exe': 'MiSideFull.exe', 'vr': 'openvr', 'downloads': [{'repo': 'BepInEx/BepInEx', 'tag': 'v6', 'asset': 'Loader.zip'}, {'asset': 'MyMod-*.zip'}]}}, releases=[release('Rival/miside', 'v1', MOD(1))])
put('BepInEx/BepInEx', releases=[release('BepInEx/BepInEx', 'v6', {'Loader.zip': zipped({'winhttp.dll': b'MZ'})})])
desk.submit('Rival/miside'); rounds(); press('11', 'mv:ok:rival:1', roles=ANN)
expect('a second mod with the same loader stands beside the first, not in its place', {mod['id'] for mod in mods.build_all() if mod['games'][0] == 'steam:2527500'} == {'miside-vr', 'rival'}, desk.status('Rival/miside'))

# --- when GitHub or Discord don't answer ---------------------------------------------------------------------------------
put('Late/mod', {**PC, 'id': 'late', 'name': 'Late', 'games': ['681280'], 'discord': ''}, releases=[release('Late/mod', 'v1', MOD(1))])
GH['limited'] = True
press('13', 'mod:add', 5, {'repo': 'Late/mod'}); rounds()
expect('GitHub’s limit: they’re told, and it stays in line', 'GitHub has me waiting' in discord.replies[-1]['content'] and desk.status('Late/mod')['busy'])
GH['limited'], desk.until = False, 0
rounds()
expect('and it’s checked when GitHub answers', desk.status('Late/mod')['state'] == 'review' and len(cards('late')) == 1)
GH['down'] = True; put('Late/mod', releases=[release('Late/mod', 'v2', MOD(2))]); desk.submit('Late/mod'); rounds()
expect('GitHub down: still in line', desk.status('Late/mod')['state'] == 'checking')
GH['down'] = False; rounds(1, 120)
expect('', desk.status('Late/mod')['state'] == 'review' and desk.by_id('late')['rev'] == 2)
discord.fail = 2; desk.submit('Late/mod'); press('11', 'mv:ok:late:2', roles=ANN); rounds(); rounds(4)
expect('Discord stumbles: made up for later, once', len([one for one in discord.threads.values() if one.get('name', '').startswith('Late ·')]) == 1)
put('Slow/mod', {**PC, 'id': 'slow', 'name': 'Slow', 'games': ['681280']}, releases=[release('Slow/mod', 'v1', MOD(1))]); desk.submit('Slow/mod'); rounds(); rounds(2, 90000)
nudge = [one for one in discord.inside('review') if 'has waited' in one.get('content', '')]
expect('a card nobody looks at for a day is brought up, once a day', len(nudge) == 1 and nudge[0]['allowed_mentions']['roles'] == ['r-rev'] and '1 day for' in nudge[0]['content'], nudge)

# --- a player's fix --------------------------------------------------------------------------------------------------------
good = {'args': '-vr -force-d3d11', 'scale': 0.72, 'hands': -8, 'uevr': {'VR_RenderingMethod': '1'}}
for bad, key in (({}, 'steam:1465360'), ({'args': 'a\nb'}, 'steam:1465360'), ({'exe': '../x.exe'}, 'steam:1465360'), ({'exe': '/bin/x.exe'}, 'steam:1465360'), ({'scale': 3}, 'steam:1465360'), ({'scale': True}, 'steam:1465360'),
                 ({'hands': 5}, 'steam:1465360'), ({'env': 'X=1'}, 'steam:1465360'), ({'title': {'sharpen.txt': '1'}}, 'steam:1465360'), ({'title': {'../x': '1'}}, 'ps4:CUSA12431'),
                 ({'title': {'extras.txt': 'on'}}, 'ps4:CUSA00001'), ({'title': {'sharpen.txt': '9'}}, 'ps4:CUSA12431'), ({'uevr': {'a b': '1'}}, 'steam:1465360'), ({'uevr': {'VR_Key': '1\n2'}}, 'steam:1465360'), ({'uevr': {'Frontend_RequestedRuntime': 'openvr_api.dll'}}, 'steam:1465360'),
                 ({'uevr': {}}, 'steam:1465360'), ({'args': '-vr'}, 'ps4:CUSA12431'), ([], 'steam:1465360'), ({'branch': 'a b'}, 'steam:1465360')):
    if gd.fix_fields(key, bad, 'ps4:CUSA12431'):
        expect(f'{bad} isn’t a fix', False)
expect('a fix holds known settings and nothing else', all(gd.fix_fields('steam:1465360', {name: value}) for name, value in good.items()) and gd.fix_fields('steam:1465360', good) and gd.fix_fields('ps4:CUSA12431', {'title': {'extras.txt': 'on', 'sharpen.txt': '0.5'}}, 'ps4:CUSA12431'))
home = 'c' * 64
code = desk.link_code(home)
expect('a wrong code links nothing', 'isn’t right' in text(press('14', '', 2, name='link', options=[{'name': 'code', 'value': 'AAAAAA'}])))
expect('/link ties a console to a name', len(code) == 6 and 'Your PS5 is linked' in desk.link_up(code.lower(), {'id': '14', 'username': 'fixer', 'global_name': 'Fixer F.'}) and desk.linked(home) == 'Fixer F.' and 'isn’t right' in desk.link_up(code, {'id': '13', 'username': 'x'}))
answers = [desk.link_up('BBBBBB', {'id': '13', 'username': 'x'}) for _ in range(12)]
expect('guessing codes is stopped', 'lot of codes' in answers[-1])
mid, why = desk.share('steam:1465360', home, good, 'Starts in VR and the truck is sharp', '1.1.0', '13.60')
expect('a shared fix waits for a reviewer, with all of it on the card', mid == 'fix-steam-1465360-1' and not why)
rounds()
card = cards(mid)[0]
expect('', 'Launch arguments: `-vr -force-d3d11`' in card['embeds'][0]['description'] and 'UEVR VR_RenderingMethod = 1' in card['embeds'][0]['description'] and buttons(card) == ['Approve', 'Decline'], card)
expect('the same one again isn’t taken twice', 'already waiting' in desk.share('steam:1465360', 'd' * 64, good, 'x')[1] and desk.share('steam:nope', home, good, 'x')[1] == 'unknown game' and 'isn’t a fix' in desk.share('steam:1465360', home, {'evil': 1}, 'x')[1])
press('12', f'mv:ok:{mid}:1', roles=BOB); rounds(3)
feed = mods.build_feed()
expect('approved, it’s a fix by them in the app, with no post of its own', feed['mods'][mid]['by'] == 'Fixer F.' and feed['mods'][mid]['install'] == good and not any('Fix for' in one.get('name', '') for one in discord.threads.values()))
Store.presses = {mid: [home, 'a' * 64, 'b' * 64]}; rounds()
expect('their own console doesn’t count for them', 'r-fixer' not in discord.roles.get('14', set()))
Store.presses = {mid: [home, 'a' * 64, 'b' * 64, 'e' * 64]}; rounds()
expect('three others say it works: VR Fixer, and the owner is told', discord.roles.get('14') == {'r-fixer'} and '3 other players say it works' in cards(mid)[0]['embeds'][0]['description'])
nobody, _ = desk.share('ps4:CUSA12431', 'f' * 64, {'title': {'sharpen.txt': '0.5'}}, '')
expect('without a linked name it’s a player’s', desk.by_id(nobody)['entry']['by'] == 'A player')

expect('only who shared a fix can take it back', not desk.unshare(nobody, home) and not desk.unshare('my-mod', home) and not desk.unshare('', ''))
posted = lambda mid: discord.messages[desk.by_id(mid)['card']['msg']]
expect('whose console sent it can see what became of it, nobody else', desk.fix_state(nobody, 'f' * 64) == ('review', '') and desk.fix_state(mid, home) == ('live', '') and desk.fix_state(nobody, home) is None and desk.fix_state('my-mod', home) is None)
rounds(); waiting = desk.unshare(nobody, 'f' * 64); rounds()
expect('one still waiting is gone before anyone looks', waiting and desk.by_id(nobody)['state'] == 'declined' and buttons(posted(nobody)) == [] and not desk.unshare(nobody, 'f' * 64))
gone = desk.unshare(mid, home); rounds()
expect('one that’s live comes off the list, and nobody else puts it back', gone and mid not in mods.build_feed()['mods'] and 'took it back' in mods.build_feed()['pulled'][mid]['why'] and buttons(posted(mid)) == [])
expect('and it says so', desk.fix_state(mid, home)[0] == 'pulled' and 'took it back' in desk.fix_state(mid, home)[1])
again, why = desk.share('steam:1465360', home, good, 'Starts in VR', '1.1.0', '13.60')
expect('they can share it again', again == 'fix-steam-1465360-2' and not why)
rounds(); press('12', f'mv:ok:{again}:1', roles=BOB); rounds(3)

# --- a report for its maker --------------------------------------------------------------------------------------------------
expect('a maker with a thread gets the mod’s log and the words', desk.send_log(['fix-steam-1465360-2', 'my-mod'], 5, 'Black screen @here', ['SnowRunner', 'firmware 13.60'], {'mod.log': 'line'}) and discord.files[-1] == (thread, {'mod.log': 'line'})
       and '\\@here' in discord.inside(thread)[-1]['content'] and discord.inside(thread)[-1]['allowed_mentions'] == {'parse': []})
expect('one without gets nothing', desk.send_log(['late'], 5, 'x', ['x'], {'mod.log': 'line'}) is False)

# --- the app takes what comes out -----------------------------------------------------------------------------------------------
temp = Path(tempfile.mkdtemp(prefix='gvr-desk-app-'))
swaps = {"'@ps5-react/core'": "'./core.mjs'", "'../catalog/index.js'": "'./core.mjs'", "'./fixes.js'": "'./fixes.mjs'", "'./state.js'": "'./core.mjs'"}
(temp / 'core.mjs').write_text("export const FileSystem = {readFile() { throw new Error(); }}, Http = {}, DATA_DIR = '/x', note = () => {}, prefs = {}, setPref = () => {}, addGames = () => {}, adoptMod = () => {}, gameByKey = () => null, playAs = () => {};")
for name in ('fixes', 'modfeed'):
    body = (DATA / f'{name}.js').read_text()
    for a, b in swaps.items():
        body = body.replace(a, b)
    (temp / f'{name}.mjs').write_text(re.sub(r"(import \w+ from '[^']+\.json')", r"\1 with {type: 'json'}", body))
    for data in re.findall(r"import \w+ from '\./([\w-]+\.json)'", body):   # every data file the two read, new ones too
        shutil.copy(DATA / data, temp)
mods.desk.rows['maker/mymod'].update(off='')   # every kind there at once
feed = json.loads(json.dumps(mods.build_feed()).replace('http://127.0.0.1', 'https://127.0.0.1'))
(temp / 'feed.json').write_text(json.dumps(feed))
(temp / 'run.mjs').write_text("import {checkFeed} from './modfeed.mjs'; import {readFileSync} from 'node:fs';\nconst {feed, dropped} = checkFeed(JSON.parse(readFileSync(process.argv[2], 'utf8')), Boolean);\n"
                              "console.log(JSON.stringify({dropped, mods: feed.mods, games: feed.games, pulled: Object.keys(feed.pulled), makers: feed.makers}));")
ran = subprocess.run(['node', '--no-warnings', str(temp / 'run.mjs'), str(temp / 'feed.json')], capture_output=True, text=True)
theirs = json.loads(ran.stdout or '{}')
expect('the app takes every mod in the feed, and the new game', theirs.get('dropped') == 0 and set(theirs['mods']) == set(feed['mods']) and len(feed['mods']) >= 6 and theirs['games'][0]['k'] == 'ps5:PPSA77777', ran.stderr or theirs)
expect('with whose it is and the banner', theirs['mods']['my-mod']['repo'] == 'Maker/mymod' and theirs['mods']['my-mod']['maker'] == 'maker' and theirs['mods']['my-mod']['logs'] is True and (not ffmpeg or theirs['mods']['my-mod']['banner']), theirs['mods']['my-mod'])

# --- the size of it ---------------------------------------------------------------------------------------------------------------
for n in range(250):
    desk.submit(f'spam/mod{n}')
expect('a flood of links is stopped', desk.submit('spam/more')[1].startswith('A lot of mods') and desk.submit('not a link')[1].startswith('That isn’t a GitHub') and desk.submit('a/..')[1])
everything = json.dumps([one[2] for one in discord.log], ensure_ascii=False)
expect('no message can ping everyone', not any(isinstance(b, dict) and 'everyone' in json.dumps(b.get('allowed_mentions', {})) for _, _, b in discord.log)
       and all('allowed_mentions' in b for m, p, b in discord.log if m == 'POST' and p.endswith('/messages')))
server.shutdown()
print(f'gvr desk: {"all passed" if not failed else f"{failed} FAILED"}')
sys.exit(bool(failed))
