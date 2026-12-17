#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""tools/gvr_recipes.py: its rules are the app's (thousands of damaged recipes judged by both), a maker's ghostvr.json
becomes the recipe the app installs by, what's wrong is said in words, and what may never be in a mod is found in its files."""
import copy, hashlib, io, json, random, re, subprocess, sys, tempfile, threading, zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DATA = ROOT / 'app/ghost-vr/src/data'
sys.path.append(str(ROOT / 'tools'))
import gvr_recipes as gr

failed = 0
def expect(name, ok, more=''):
    global failed
    failed += not ok
    print(f'{"ok  " if ok else "FAIL"} {name}{"" if ok else f": {more}"}')


own = {name: json.loads((DATA / f'{name}.json').read_text()) for name in gr.SCHEMA if name != 'filemods'}   # the feed's only: the app carries none

# --- the same rules as the app -----------------------------------------------------------------------
rand = random.Random(7)
ODD = ['', '..', '../x', '/abs', 'a\\b', 'http://plain.example', 'https://x.example/', 'a/b', 'a/b/c', 'owner/na me', 'x.elf', 'X.ELF\n', '/data/mymod/log.txt', '/data/ghostvr/x',
       '/data/a/../b', '/data/other/x.txt', 'a' * 64, 'A' * 64, 'PPSA12345', 'PPSA1234', 'CUSA00001', 'v1.0', 'v 1', 'K = 1', 'K=1\nE=2', 0, -1, 5, 1.5, True, False, None, [], {},
       ['x'], [1], [[]], {'x': 1}, 'x' * 2001, ['a'] * 65, 'https://github.com/a/b/releases/download/v1/x.zip', 'https://github.com/a/../x.zip', 'é', '٣']
KEYS = ['steam:1', 'ps5:PPSA12345', 'ps5:PPSA1234', 'ps4:CUSA00001', 'a-set', 'A-set', 'x', 'steam:', 'mod:é', 'quest:a.b_c-1', 'other:1', 'steam:1\n']


def places(value, at=()):
    yield at
    for key, one in value.items() if isinstance(value, dict) else enumerate(value) if isinstance(value, list) else ():
        yield from places(one, (*at, key))


def damage(entry):
    entry = copy.deepcopy(entry)
    for _ in range(rand.choice((1, 1, 1, 2, 3))):
        at = rand.choice([one for one in places(entry) if one] or [None])
        if at is None:
            return entry
        here = entry
        for key in at[:-1]:
            here = here[key]
        what = rand.random()
        if what < .2 and isinstance(here, dict):
            del here[at[-1]]
        elif what < .4 and isinstance(here, dict):
            here[rand.choice(['sha256', 'tag', 'pins', 'kit', 'says', 'backend', 'profile', 'once', 'resident', 'parts', 'own', 'steam_dir', 'evil', 'from', 'repo', 'files', 'stop', 'year', 'pre'])] = rand.choice(ODD)
        else:
            here[at[-1]] = copy.deepcopy(rand.choice(ODD))
    return entry


own['filemods'] = {f'mod-{i}': {'titles': ['PPSA04405'], 'versions': ['01.000.000'], 'url': f'https://github.com/a/b/releases/download/v{i}/Mod.zip', 'bytes': 5 + i, 'sha256': 'a' * 64,
                               'size': 900, 'changes': bool(i % 2)} for i in range(40)}
cases = [(name, key, entry) for name in own for key, entry in own[name].items()]
clean = len(cases)
good = [(name, key, entry) for name, key, entry in cases if name != 'uevrpacks'] * 3 + rand.sample([one for one in cases if one[0] == 'uevrpacks'], 60) + [('uevrpacks', 'steam:502500', own['uevrpacks']['steam:502500'])] * 40
for _ in range(9000):
    name, key, entry = rand.choice(good)
    cases.append((name, key if rand.random() < .85 else rand.choice(KEYS), damage(entry)))
folder = Path(tempfile.mkdtemp(prefix='gvr-recipes-'))
(folder / 'fixes.mjs').write_text((DATA / 'fixes.js').read_text().replace("import {FileSystem, Http} from '@ps5-react/core';", 'const FileSystem = {readFile() { throw new Error(); }}, Http = {};')
                                  .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/x', note = () => {};"))
(folder / 'cases.json').write_text(json.dumps(cases))
(folder / 'run.mjs').write_text("import {validEntry} from './fixes.mjs'; import {readFileSync} from 'node:fs';\n"
                                "console.log(JSON.stringify(JSON.parse(readFileSync(process.argv[2], 'utf8')).map(([n, k, e]) => { try { return validEntry(n, k, e); } catch (x) { return String(x); } })));")
js = json.loads(subprocess.run(['node', '--no-warnings', str(folder / 'run.mjs'), str(folder / 'cases.json')], capture_output=True, text=True).stdout or '[]')
mine = []
for name, key, entry in cases:
    try:
        mine.append(gr.valid_entry(name, key, entry))
    except Exception as error:
        mine.append(repr(error))
apart = [(case, a, b) for case, a, b in zip(cases, js, mine) if a != b]
expect('every recipe the app carries passes both', all(js[:clean]) and all(mine[:clean]))
expect(f'{len(cases) - clean} damaged ones get the same answer from both', len(js) == len(cases) and not apart, f'{len(apart)} differ, first {json.dumps(apart[:1])[:700]}')
expect('and both answers come up often', min(sum(one is True for one in mine[clean:]), sum(one is False for one in mine[clean:])) > 800, sum(one is True for one in mine[clean:]))

# --- a GitHub of our own ------------------------------------------------------------------------------
FILES, ranged = {}, []


class GitHub(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        data, part = FILES[self.path], self.headers.get('Range')
        if part:
            a, b = part[6:].split('-')
            ranged.append(part)
            total, data = len(data), data[int(a):int(b) + 1]
            self.send_response(206)
            self.send_header('Content-Range', f'bytes {a}-{b}/{total}')
        else:
            self.send_response(200)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)


server = ThreadingHTTPServer(('127.0.0.1', 0), GitHub)
threading.Thread(target=server.serve_forever, daemon=True).start()


def zipped(files):
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(name, data)
    return out.getvalue()


def release(repo, tag, day, files, digest=True, **more):
    assets = []
    for name, data in files.items():
        path = f'/{repo}/releases/download/{tag}/{name}'.replace(' ', '%20')
        FILES[path] = data
        assets.append({'name': name, 'size': len(data), 'digest': f'sha256:{hashlib.sha256(data).hexdigest()}' if digest else None,
                       'browser_download_url': f'http://127.0.0.1:{server.server_port}{path}'})
    return {'tag_name': tag, 'published_at': f'{day}T10:00:00Z', 'draft': False, 'prerelease': False, 'body': '', 'assets': assets, **more}


ELF = b'\x7fELF' + b'\0' * 60
RELEASES = {}
look = gr.Look({'steam:1465360': ['SnowRunner', 'mod'], 'ps5:PPSA38500': ['Grand Theft Auto VI', 'ps5vr'], 'ps4:CUSA12392': ['Astro Bot', 'psvr'], 'meta:abc': ['A Quest game', 'quest']},
               {'PPSA38500': 'ps5:PPSA38500', 'PPSA01547': 'ps5:PPSA38500', 'CUSA12392': 'ps4:CUSA12392', 'CUSA12407': 'ps4:CUSA12392'})


def run(raw, repo='me/mymod'):
    """The whole way: (entry, problems, what a reviewer is told, console code, mod)."""
    mod, bad = gr.read_manifest(raw, repo, look)
    if bad:
        return None, bad, [], False, mod
    _, bad = gr.pick_files(mod, lambda name: RELEASES.get(name, []))
    if bad:
        return None, bad, [], False, mod
    never, notes, console = gr.check_files(mod)
    if never:
        return None, never, notes, console, mod
    entry, bad = gr.finish(mod)
    return entry, bad, notes, console, mod


BASE = {'schema': 1, 'name': 'My Mod', 'author': 'Me', 'summary': 'Puts it in VR'}
PC = {**BASE, 'games': ['1465360'], 'kind': 'pcfiles', 'install': {'exe': 'SnowRunner.exe', 'vr': 'openxr', 'overrides': ['dxgi'], 'downloads': [{'asset': 'MyMod-*.zip', 'keep': ['my.ini']}]}}
RELEASES['me/mymod'] = [release('me/mymod', 'v1.0', '2026-12-01', {'MyMod-1.0.zip': zipped({'dxgi.dll': b'MZ', 'my.ini': b'a=1'})}),
                        release('me/mymod', 'v1.1', '2026-12-10', {'MyMod-1.1 (full).zip': zipped({'dxgi.dll': b'MZ2', 'my.ini': b'a=1'})}),
                        release('me/mymod', 'v1.2', '2026-12-12', {'notes.txt': b'soon'}),
                        release('me/mymod', 'v9', '2026-12-15', {'MyMod-9.zip': b''}, draft=True)]

# --- what a maker writes becomes the app's recipe --------------------------------------------------------
entry, bad, notes, console, mod = run(PC)
expect('a PC mod', entry and not bad and entry['games'] == ['steam:1465360'] and entry['install']['overrides'] == 'dxgi=n,b' and mod['id'] == 'my-mod', bad)
part = entry['install']['parts'][0]
expect('the newest release that has its files, held to that file', entry['tag'] == 'v1.1' and part['tag'] == 'v1.1' and part['asset'] == '^MyMod\\-1\\.1\\ \\(full\\)\\.zip$'
       and part['sha256'] == hashlib.sha256(FILES['/me/mymod/releases/download/v1.1/MyMod-1.1%20(full).zip']).hexdigest() and entry['updated'] == '2026-12-10', part)
expect('the reviewer is told of the DLL', notes == ['1 Windows program file: dxgi.dll'] and not console, notes)
expect('and the file was read where it is', ranged and len(ranged) <= 3)
logged = run({**PC, 'install': {**PC['install'], 'log': 'MyMod/log.txt'}})[0]
expect('its own log is named, so reports of the game bring it', logged and logged['install']['log'] == 'MyMod/log.txt' and 'log' not in entry['install'])
expect('and the file made from a recipe keeps it', gr.manifest_of({**logged, 'id': 'my-mod', 'by': 'Me'}, 'me/mymod')['install']['log'] == 'MyMod/log.txt')
node = subprocess.run(['node', '-e', f'console.log(new RegExp({json.dumps(part["asset"])}, "i").test("MyMod-1.1 (full).zip"), new RegExp({json.dumps(part["asset"])}, "i").test("MyMod-1x1 (full).zip"))'], capture_output=True, text=True).stdout
expect('the app’s own matching finds exactly that file', node.strip() == 'true false', node)
for shape in ('https://store.steampowered.com/app/1465360/SnowRunner/', 'steam:1465360', 1465360):
    expect(f'the game may be written as {shape}', (run({**PC, 'games': [shape]})[0] is not None) == isinstance(shape, str))

RELEASES['me/vr'] = [release('me/vr', 'v2', '2026-12-10', {'enable.elf': ELF + b'1', 'auto.elf': ELF + b'2'}, prerelease=True)]
PAYLOAD = {**BASE, 'games': ['PPSA38500', 'PPSA01547'], 'gameVersions': ['01.002'], 'firmware': ['13.60'], 'kind': 'payload',
           'install': {'resident': {'asset': 'auto.elf', 'log': '/data/mymod/auto.txt', 'ready': 'up'}, 'once': {'asset': 'enable.elf', 'log': '/data/mymod/on.txt', 'undo': '/data/mymod/off', 'done': ['x'], 'ok': ['x']}}}
entry, bad, notes, console, mod = run(PAYLOAD, 'me/vr')
expect('a payload mod, both region ids one game', entry and entry['games'] == ['ps5:PPSA38500'] and entry['install']['titles'] == ['PPSA38500', 'PPSA01547'] and entry['install']['version'] == '01.002', bad)
expect('its files pinned, the pre-release said, console code found', len(entry['install']['pins']) == 2 and entry['install']['tag'] == 'v2' and entry['install']['pre'] is True and console)
entry, bad, *_ , mod = run({**PAYLOAD, 'games': ['PPSA11111', 'PPSA22222'], 'gameName': 'Brand New'}, 'me/vr')
expect('a game Ghost VR doesn’t have comes with its name, its regions one game', entry and entry['games'] == ['ps5:PPSA11111'] and mod['game'] == {'k': 'ps5:PPSA11111', 'n': 'Brand New', 'ids': ['PPSA11111', 'PPSA22222']}, bad)
expect('without a name it says so', any('gameName' in one for one in run({**PAYLOAD, 'games': ['PPSA11111']}, 'me/vr')[1]))
simple = {**PAYLOAD, 'install': {'resident': {'asset': 'auto.elf'}}}
expect('one payload alone is enough', run(simple, 'me/vr')[0] is not None, run(simple, 'me/vr')[1])

RELEASES['me/uevr'] = [release('me/uevr', '3.0', '2026-12-10', {'Game-Win64-Shipping.zip': zipped({'config.txt': b'x', 'scripts/a.lua': b'x'}), 'UEVR.zip': zipped({'UEVRBackend.dll': b'MZ'})}, digest=False)]
entry, bad, *_ = run({**BASE, 'games': ['1465360'], 'kind': 'uevr', 'install': {'profile': 'Game-*.zip', 'uevr': {'asset': 'UEVR.zip'}}}, 'me/uevr')
expect('a UEVR profile with its own build; files from before GitHub kept checksums are hashed here', entry and entry['install']['profile']['asset'] == 'Game-Win64-Shipping.zip'
       and entry['install']['profile']['sha256'] == hashlib.sha256(FILES['/me/uevr/releases/download/3.0/Game-Win64-Shipping.zip']).hexdigest() and entry['install']['backend']['tag'] == '3.0', bad)
RELEASES['me/ps4'] = [release('me/ps4', 'v1', '2026-12-10', {'set.zip': zipped({'data/a.dds': b'x'})})]
RELEASES['me/ps4'][0]['assets'][0]['browser_download_url'] = real = 'https://github.com/me/ps4/releases/download/v1/set.zip'
mod, bad = gr.read_manifest({**BASE, 'games': ['CUSA12392'], 'kind': 'ps4files', 'install': {'asset': 'set.zip', 'label': 'Skins'}}, 'me/ps4', look)
gr.pick_files(mod, RELEASES.get); mod['files'][0]['sha256'] = 'a' * 64
entry, bad = gr.finish(mod)
expect('a PS4 file set', not bad and entry['install'] == {'label': 'Skins', 'titles': ['CUSA12392'], 'url': real, 'bytes': entry['install']['bytes'], 'sha256': 'a' * 64}, bad)
# a PS5 game file mod: what it's for and what it takes comes from its pack
import gvmod  # noqa: E402
with tempfile.TemporaryDirectory() as made:
    made, body = Path(made), rand.randbytes(400000)
    for root, files in (('game', {'sce_sys/param.json': b'{"titleId": "PPSA04405", "contentVersion": "01.000.000"}', 'a.pak': body, 'eboot.bin': b'\x7fELF' + body[:90000]}),
                        ('data', {'a.pak': body[:1000] + b'vr' + body[1000:]}), ('code', {'eboot.bin': b'\x7fELF' + body[:500] + b'vr' + body[502:90000], 'new.prx': b'x'})):
        for path, data in files.items():
            (made / root / path).parent.mkdir(parents=True, exist_ok=True)
            (made / root / path).write_bytes(data)
    PACK = {}
    for root in ('data', 'code'):
        gvmod.make(str(made / 'game'), str(made / root), str(made / f'{root}.zip'), titles=['PPSA04406'])
        PACK[root] = (made / f'{root}.zip').read_bytes()
FILE_MOD = {**BASE, 'games': ['PPSA04405'], 'gameName': 'Horror', 'kind': 'ps5files', 'install': {'asset': 'Mod-*.zip'}}


def packed(data, raw=FILE_MOD):
    RELEASES['me/files'] = [release('me/files', 'v1', '2026-12-10', {'Mod-1.0.zip': data})]
    url = 'https://github.com/me/files/releases/download/v1/Mod-1.0.zip'
    entry, bad, notes, console, _ = run(raw, 'me/files')
    if bad and 'the way ghostvr.json says' in bad[0]:   # the app only takes GitHub's own address, and this one is the test's
        mod, _ = gr.read_manifest(raw, 'me/files', look)
        gr.pick_files(mod, RELEASES.get)
        gr.check_files(mod)
        mod['files'][0]['found']['browser_download_url'] = url
        entry, bad = gr.finish(mod)
    return entry, bad, notes, console


entry, bad, notes, console = packed(PACK['data'])
expect('a PS5 game file mod', not bad and entry['install']['titles'] == ['PPSA04405', 'PPSA04406'] and entry['versions'] == ['01.000.000'] and entry['install']['changes'] and entry['install']['size'] == 400002 and not console, (bad, entry))
expect('the reviewer reads what’s new in it', '2 bytes of new data' in notes[0], notes)
entry, bad, notes, console = packed(PACK['code'])
expect('one with code for the console is the owner’s to approve', not bad and console and 'eboot.bin (changed' in notes[0], (bad, notes))
for what, data, raw, words in (('a plain zip', zipped({'a.pak': b'x'}), FILE_MOD, 'isn’t a pack gvmod.py made'), ('a pack with more in it', PACK['data'], {**FILE_MOD, 'games': ['PPSA04405', 'PPSA04407']}, 'isn’t for PPSA04407'),
                               ('another version', PACK['data'], {**FILE_MOD, 'gameVersions': ['01.002.000']}, 'isn’t for game version 01.002.000'),
                               ('a plan that’s cut short', zipped({'gvmod.txt': b'gvmod 1\ntitle PPSA04405\n'}), FILE_MOD, 'isn’t whole'),
                               ('a whole program', zipped({'gvmod.txt': f'gvmod 1\ntitle PPSA04405\nversion 01.000.000\nfile 9 {"0" * 64} eboot.bin\ndata 0 9\nend 1 9\n'.encode(), 'gvmod.bin': b'x' * 9}), FILE_MOD, 'holds the changes'),
                               ('keys', zipped({'gvmod.txt': f'gvmod 1\ntitle PPSA04405\nversion 01.000.000\nfile 9 {"0" * 64} sce_sys/keystone\ndata 0 9\nend 1 9\n'.encode(), 'gvmod.bin': b'x' * 9}), FILE_MOD, 'keys')):
    entry, bad, *_ = packed(data, raw)
    expect(f'{what} isn’t taken', entry is None and any(words in one for one in bad), bad)
RELEASES['other/loader'] = [release('other/loader', 'v6', '2024-01-01', {'Loader.zip': zipped({'winhttp.dll': b'MZ'})})]
two = json.loads(json.dumps(PC)); two['install']['downloads'].insert(0, {'repo': 'other/loader', 'tag': 'v6', 'asset': 'Loader.zip'})
entry, bad, notes, *_ = run(two)
expect('a loader from someone else’s repository, at the release the maker tested', entry and [p['repo'] for p in entry['install']['parts']] == ['other/loader', 'me/mymod'] and entry['tag'] == 'v1.1' and notes[0].startswith('Loader.zip: '), bad)


# --- what's wrong is said in words -------------------------------------------------------------------------
def says(name, raw, words, repo='me/mymod'):
    entry, bad, *_ = run(raw, repo)
    expect(name, entry is None and any(words in one for one in bad), bad)


without = lambda raw, *path: (lambda c: (__import__('functools').reduce(lambda d, k: d[k], path[:-1], c).pop(path[-1]), c)[1])(copy.deepcopy(raw))
says('not an object', [], 'has to be an object')
says('a field that isn’t known', {**PC, 'donations': 'x'}, '`donations` isn’t something')
says('a missing name', without(PC, 'name'), '`name` is missing')
says('a file to keep in a UEVR profile', {**BASE, 'games': ['1465360'], 'kind': 'uevr', 'install': {'profile': 'Game-*.zip', 'downloads': [{'asset': 'x.zip', 'keep': ['a.txt']}]}}, 'keep` is for files beside the game', 'me/uevr')
says('a long summary', {**PC, 'summary': 'x' * 141}, '141 characters')
says('a game that isn’t known', {**PC, 'games': ['999']}, 'isn’t in Ghost VR’s list yet')
says('a game that makes no sense', {**PC, 'games': ['SnowRunner']}, 'doesn’t know “SnowRunner”')
says('a PS4 game for a payload', {**PAYLOAD, 'games': ['CUSA12392']}, 'isn’t a PS5 game', 'me/vr')
says('a fix, which needs no repository', {**PC, 'kind': 'settings'}, 'needs no repository')
says('a kind that isn’t one', {**PC, 'kind': 'zip'}, '`kind` has to be one of')
says('no program named', without(PC, 'install', 'exe'), '`install.exe` is missing')
for path in ('../x.log', 'C:/x.log', 'save/profile.sav', '/data/x.log'):
    says(f'a log at {path}', {**PC, 'install': {**PC['install'], 'log': path}}, '`install.log` has to be a log')
says('a path out of the download', {**PC, 'install': {**PC['install'], 'downloads': [{'asset': 'MyMod-*.zip', 'from': '../..'}]}}, 'paths stay inside')
says('someone else’s file without the release', {**PC, 'install': {**PC['install'], 'downloads': [{'asset': 'x.zip', 'repo': 'a/b'}]}}, 'needs the release you tested')
says('logs in two folders', {**PAYLOAD, 'install': {**PAYLOAD['install'], 'resident': {'asset': 'auto.elf', 'log': '/data/other/x.txt'}}}, 'one folder of your own', 'me/vr')
says('logs in Ghost VR’s folder', {**PAYLOAD, 'install': {'resident': {'asset': 'auto.elf', 'log': '/data/ghostvr/x.txt'}}}, 'one folder of your own', 'me/vr')
says('a file the release doesn’t have', {**PC, 'install': {**PC['install'], 'downloads': [{'asset': 'Nope-*.zip'}]}}, 'It has notes.txt')
says('no release at all', PC, 'has no release yet', 'me/empty')
says('a web address that isn’t https', {**PC, 'links': {'donate': 'javascript:alert(1)'}}, '`links.donate`')
says('a Discord link that isn’t an invite', {**PC, 'links': {'discord': 'https://example.com/x'}}, 'Discord invite')
says('a picture from elsewhere', {**PC, 'banner': 'https://x.example/a.png'}, 'in your repository')
says('a launch argument list that isn’t text', {**PC, 'install': {**PC['install'], 'args': ['-vr']}}, '`install.args` has to be text')
entry, *_ = run({**PC, 'name': 'Evil\u202emod\n', 'credits': [{'name': 'A', 'for': 'x' * 200, 'url': 'http://plain.example'}]})
expect('text is one plain line, a plain http credit loses its link', entry['name'] == 'Evil mod' and entry['credits'] == [{'name': 'A', 'for': 'x' * 80}], entry)

# --- what's in the files ---------------------------------------------------------------------------------------
def holding(files, raw=PC, name='MyMod-2.0.zip', data=None):
    RELEASES['me/x'] = [release('me/x', 'v2', '2026-12-16', {name: data if data is not None else zipped(files)})]
    return run(raw, 'me/x')


for what, files, words in (('a game’s eboot', {'game/eboot.bin': b'x'}, 'own program'), ('a package', {'a/Game.PKG': b'x'}, 'a whole game'), ('a firmware', {'PS5UPDATE.PUP': b'x'}, 'firmware'),
                           ('keys', {'keys/prod.keys': b'x'}, 'keys'), ('a console library', {'sce_module/libSceFios2.prx': b'x'}, 'console’s own libraries'),
                           ('the game’s exe', {'sub/snowrunner.EXE': b'x'}, 'the game’s own program'), ('a path out', {'../../evil.dll': b'x'}, 'leaves the mod'),
                           ('a drive path', {'C:\\Windows\\a.dll': b'x'}, 'leaves the mod'), ('nothing', {}, 'is empty')):
    entry, bad, *_ = holding(files)
    expect(f'{what} is never taken', entry is None and any(words in one for one in bad), bad)
expect('a zip that isn’t one is said', 'isn’t a zip that opens' in holding({}, data=b'<html>')[1][0])
entry, bad, notes, console, _ = holding({'steam_api64.dll': b'x', 'setup.bat': b'x', 'more.7z': b'x', 'x.prx': ELF})
expect('a reviewer is told of a Steam library, a script, an archive and console code', entry and len(notes) == 4 and console, notes)
RELEASES['me/vr2'] = [release('me/vr2', 'v2', '2026-12-10', {'auto.elf': b'MZ not a payload'})]
says('a payload that isn’t one', simple, 'isn’t a payload', 'me/vr2')
big = zipped({f'data/{i:05}.bin': rand.randbytes(200) for i in range(9000)})
ranged.clear()
entry, bad, *_ = holding({}, data=big)
expect(f'a big zip ({len(big) >> 10} KB) is judged by its list alone', entry and len(ranged) * gr.Remote.PART < len(big), (bad, len(ranged)))

start = {'a': ['x', 'y, z'], 'b': [], 'c': [{'d': ['1']}], 'e': ['long' * 30, 'q']}
expect('a starter keeps short lists on one line and says the same', json.loads(gr.pretty(start)) == start and '"a": ["x", "y, z"]' in gr.pretty(start) and '["1"]' in gr.pretty(start), gr.pretty(start))

# --- a file to begin with -----------------------------------------------------------------------------------------
for repo, games in (('me/vr', ['PPSA38500']), ('me/mymod', ['1465360']), ('me/uevr', ['1465360'])):
    start = gr.starter(repo, [one for one in RELEASES[repo] if one['tag_name'] not in ('v1.2', 'v9')][::-1])
    start.update(games=games)
    start.pop('banner')
    entry, bad, *_ = run(start, repo)
    expect(f'the starter for {repo} works once the game is filled in', entry is not None, bad)

# --- the guide for makers ------------------------------------------------------------------------------------------
guide = (ROOT / 'docs/manual/make-mods.md').read_text()
games = json.loads((ROOT / 'app/ghost-vr/src/catalog/catalog.json').read_text())['games']
catalog = gr.Look({one['k']: [one['n'], one['t']] for one in games}, {title: one['k'] for one in games for ids in (one.get('i') or {}).values() if isinstance(ids, list) for title in ids})
examples = [json.loads(one) for one in re.findall(r'```json\n(.*?)```', guide, re.S)]
expect('the guide has an example of every kind', sorted(one['kind'] for one in examples) == sorted(gr.INSTALL), [one['kind'] for one in examples])
for one in examples:
    mod, bad = gr.read_manifest(one, 'me/example', catalog)
    expect(f'the guide’s {one["kind"]} example is taken as it stands', mod is not None and not bad, bad)
told = set(re.findall(r'`(\w+)`', guide))
fields = {f for f in gr.MANIFEST if f not in ('$schema', 'install')} | set(gr.LINKS) | set(gr.DOWNLOAD) | {f for kind in gr.INSTALL.values() for f in kind} | set(gr.ONCE) | set(gr.RESIDENT)
expect('the guide explains every field there is', not fields - told, sorted(fields - told))

server.shutdown()
print(f'gvr recipes: {"all passed" if not failed else f"{failed} FAILED"}')
sys.exit(bool(failed))
