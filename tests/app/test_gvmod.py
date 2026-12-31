#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""PS5 game file mods from end to end on made-up games: tools/gvmod.py makes a pack with none of the game in it, and
gv_tool.c (the console's own code, built here with the address and undefined behaviour checks) rebuilds it, puts it beside
an existing backport, updates it and takes it out again, with the game's own files the same byte for byte throughout."""
import hashlib
import http.server
import json
import os
import random
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import threading
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'tools'))
import gvmod  # noqa: E402

WORK = Path(os.path.realpath(tempfile.mkdtemp(prefix='gvmod-')))
TOOL = WORK / 'gv-tool'
T = 'PPSA99001'
checks = 0


def ok(what, good, more=''):
    global checks
    checks += 1
    if not good:
        print(f'FAIL {what} {more}')
        shutil.rmtree(WORK, ignore_errors=True)
        sys.exit(1)
    print(f'ok   {what}')


def put(root, files):
    for path, data in files.items():
        full = Path(root, path)
        full.parent.mkdir(parents=True, exist_ok=True)
        full.write_bytes(data)


def tree(root):
    return {str(p.relative_to(root)): hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(Path(root).rglob('*')) if p.is_file()}


def refuses(what, call, says):
    try:
        call()
    except (gvmod.Refused, ValueError) as error:
        return ok(what, says in str(error), str(error))
    ok(what, False, 'went through')


r = random.Random(7)
param = lambda title=T, version='01.000.000': json.dumps({'titleId': title, 'contentVersion': version, 'masterVersion': '01.00'}, indent=1).encode()
PAK = r.randbytes(9 << 20)
EBOOT = b'\x7fELF' + r.randbytes(3 << 20)
GAME = {'sce_sys/param.json': param(), 'eboot.bin': EBOOT, 'data/main.pak': PAK, 'data/other.pak': r.randbytes(3 << 20),
        'text/en.json': b'{"hello": "world",\n' + b'"line": "text",\n' * 60 + b'"end": 1}', 'empty.bin': b''}
game = WORK / 'game'
put(game, GAME)
before = tree(game)

# --- the pack ------------------------------------------------------------------------------------------------------------
mine = r.randbytes(700000)
edited = PAK[:2 << 20] + b'VR!' + PAK[(2 << 20) + 1:5 << 20] + mine[:90000] + PAK[5 << 20:]
changed_boot = bytearray(EBOOT)
changed_boot[500000:500008] = b'\x90' * 8
MOD = {'data/main.pak': edited, 'eboot.bin': bytes(changed_boot), 'vr/camera.bin': mine, 'vr/deep/copied.pak': GAME['data/other.pak'][100000:2500000] + b'mine',
       'text/en.json': GAME['text/en.json'].replace(b'"end": 1', b'"end": 2'), 'vr/none.txt': b''}
modded = WORK / 'modded'
put(modded, {**GAME, **MOD})
pack = str(WORK / 'MyMod-1.0.zip')
plan, told = gvmod.make(str(game), str(modded), pack)
by = {one['path']: one for one in plan['files']}
ok('only what changed or is new goes in', sorted(by) == sorted(MOD), sorted(by))
ok('an edited file is the game’s with the edit', by['data/main.pak']['new'] == 90003 and by['eboot.bin']['new'] == 8, by['data/main.pak'])
ok('an added file that is game data is a list of pieces', by['vr/deep/copied.pak']['new'] == 4, by['vr/deep/copied.pak'])
ok('a small text keeps only its edit', by['text/en.json']['new'] < 4, by['text/en.json'])
with zipfile.ZipFile(pack) as z:
    ok('a pack is its plan and its data', sorted(z.namelist()) == ['gvmod.bin', 'gvmod.txt'])
    own = z.read('gvmod.bin')
whole = b''.join(GAME.values())
ok('none of the game is in it', len(own) == plan['data'] and not any(own[i:i + 32] in whole for i in range(0, len(own) - 32, 512)))
ok('it says a program changed', any('eboot.bin (changed' in one for one in told), told)
again = str(WORK / 'again.zip')
gvmod.make(str(game), str(modded), again, jobs=1)
ok('the same folders make the same pack', Path(again).read_bytes() == Path(pack).read_bytes())
only = WORK / 'only'
put(only, MOD)
gvmod.make(str(game), str(only), again)
ok('a folder with only the mod’s files makes it too', Path(again).read_bytes() == Path(pack).read_bytes())
gvmod.rebuild(pack, str(game), str(WORK / 'tried'))
ok('try gives back exactly the modded files', tree(WORK / 'tried') == tree(only))
ok('it names the titles and versions', plan['titles'] == [T] and plan['versions'] == ['01.000.000'])
ok('the starting ghostvr.json fits it', gvmod.starter(plan, 'MyMod-1.0.zip')['install'] == {'asset': 'MyMod-*.zip'})


def mod_of(files, name='one'):
    folder = WORK / f'mod-{name}'
    shutil.rmtree(folder, ignore_errors=True)
    put(folder, files)
    return lambda: gvmod.make(str(game), str(folder), str(WORK / 'no.zip'))


refuses('a whole other program isn’t a mod', mod_of({'eboot.bin': r.randbytes(3 << 20)}), 'holds the changes, not the program')
refuses('nor a console library', mod_of({'sce_module/libSceFios2.prx': b'x' * 900}), 'the console’s own libraries')
refuses('nor a fakelib', mod_of({'fakelib/my.sprx': b'x'}), 'the console’s own libraries')
refuses('nor keys', mod_of({'sce_sys/keystone': b'x' * 96}), 'keys')
refuses('nor a package', mod_of({'game.pkg': b'x'}), 'a whole game')
refuses('nor the game as it is', mod_of(GAME), 'nothing the game doesn’t have')
refuses('a folder too high is told apart', mod_of({'MyGame/' + path: data for path, data in GAME.items()}), 'one folder too high')
refuses('a path with other capitals is told apart', mod_of({'Data/main.pak': b'x'}), 'small letters from capitals')
refuses('another title id is told apart', mod_of({'sce_sys/param.json': param('PPSA99002')}), f'has to stay {T}')
ok('a refused mod leaves nothing', not (WORK / 'no.zip').exists() and not (WORK / 'no.zip.part').exists())

# --- the console ---------------------------------------------------------------------------------------------------------
env = {**os.environ, 'GV_TOOL_OUT': str(TOOL), 'GV_TOOL_CFLAGS': '-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined'}
subprocess.run([REPO / 'engine/build_tool.sh', 'mac'], env=env, check=True, capture_output=True)


def tool(verb, **args):
    text = '\n'.join(['GVT1', verb, *(f'{k}={v}' for k, v in args.items()), '', ''])
    run = subprocess.run([TOOL], input=text.encode(), capture_output=True)
    if b'Sanitizer' in run.stderr or b'runtime error' in run.stderr:
        ok(f'{verb} runs clean', False, run.stderr.decode()[-3000:])
    lines = run.stdout.decode().splitlines()
    return lines[-1] if lines else ''


class Console:
    """A made-up console: the game as a folder, an image or a package, and what ShadowMount keeps about it."""
    def __init__(self, name, kind='folder', version='01.000.000', files=None):
        self.root = WORK / f'console-{name}'
        self.source = {'folder': 'mnt/ext1/homebrew/MyGame', 'image': 'mnt/shadowmnt/MyGame_1a2b'}.get(kind)
        app = self.root / 'user/app' / T
        app.mkdir(parents=True)
        (self.root / 'data/homebrew').mkdir(parents=True)
        put(self.root / 'user/appmeta' / T, {'param.json': param(version=version)})
        if kind == 'package':
            (app / 'app.pkg').write_bytes(b'\x7fFIH')
        else:
            put(self.root / (self.source if kind == 'folder' else 'image'), {**(files or GAME), 'sce_sys/param.json': param(version=version)})
            (app / 'mount.lnk').write_text(f'/{self.source}')
        self.record, self.result = self.root / 'data/record.txt', self.root / 'data/result.txt'
        self.target = self.root / 'data/homebrew/backports' / T
        self.stage = self.target.parent / f'.ghostvr-{T}'

    def info(self):
        return json.loads(tool('modinfo', title=T, root=self.root)[3:])

    def unpack(self, zip_path):
        shutil.rmtree(self.root / 'data/pack', ignore_errors=True)
        with zipfile.ZipFile(zip_path) as z:
            z.extractall(self.root / 'data/pack')

    def install(self, zip_path, mod='mymod', **more):
        self.unpack(zip_path)
        return tool('modput', title=T, mod=mod, sha256=hashlib.sha256(Path(zip_path).read_bytes()).hexdigest(), root=self.root, record=self.record,
                    result=self.result, **{'from': self.root / 'data/pack'}, **more)

    def remove(self):
        return tool('modout', title=T, root=self.root, record=self.record)


one = Console('folder')
ok('what the game is here', one.info()['kind'] == 'folder' and one.info()['readable'] and one.info()['version'] == '01.000.000' and not one.info()['backport'], one.info())
source = tree(one.root / one.source)
said = one.install(pack)
ok('a pack goes in', said.startswith('ok {"files":6'), said)
ok('its files are the modded ones exactly', tree(one.target) == tree(only))
ok('the game’s own files are the same', tree(one.root / one.source) == source)
ok('its record is whole', 'state on' in one.record.read_text() and f'root /data/homebrew/backports/{T}' in one.record.read_text() and 'made 1' in one.record.read_text())
ok('nothing is left over', not one.stage.exists())
ok('everything is readable by the game', not [p for p in one.target.rglob('*') if p.stat().st_mode & 0o777 != 0o777])
said = one.remove()
ok('Remove takes it all out', said == 'ok {"files":6}' and not one.target.exists() and not one.record.exists(), said)
ok('and leaves the game as it was', tree(one.root / one.source) == source)
ok('there is nothing to remove after it', one.remove().startswith('fail there’s no record'))

# an existing backport
both = Console('merge')
theirs = {'sce_sys/param.json': param(), 'fakelib/libSceThing.sprx': b'theirs', 'data/patch.pak': b'their patch', 'text/fr.json': b'{}'}
put(both.target, theirs)
kept = tree(both.target)
ok('a backport that’s there is seen', both.info()['backport'])
ok('a mod goes in beside it', both.install(pack).startswith('ok') and tree(both.target) == {**kept, **tree(only)})
ok('and comes out without touching it', both.remove().startswith('ok') and tree(both.target) == kept)
ok('its empty folders go with it', not (both.target / 'vr').exists() and (both.target / 'text').is_dir())
put(both.target, {'data/main.pak': b'their own'})
kept = tree(both.target)
said = both.install(pack)
ok('two that change the same file don’t mix', said.startswith('fail the game has a backport with its own data/main.pak') and tree(both.target) == kept and not both.record.exists(), said)
(both.target / 'data/main.pak').unlink()
put(both.target, {'vr': b'a file'})
ok('nor a file where the mod has a folder', both.install(pack).startswith('fail the game’s backport has a file called vr'))

# the folder ShadowMount uses
ini = Console('paths')
put(ini.root, {'data/shadowmount/config.ini': b'# scanpath=/data/no\ndebug=1\n  scanpath = /mnt/ext1/homebrew/ \nSCANPATH=/data/etaHEN/games\n',
               f'data/etaHEN/games/backports/{T}/x': b'1', f'data/homebrew/backports/{T}/x': b'2', f'mnt/ext0/homebrew/backports/{T}/x': b'3'})
ok('config.ini’s folders are looked at in its order', ini.info()['target'] == f'/data/etaHEN/games/backports/{T}', ini.info())
put(ini.root, {f'mnt/ext1/homebrew/backports/{T}/x': b'4'})
ok('the first one with a backport wins', ini.info()['target'] == f'/mnt/ext1/homebrew/backports/{T}')

# what stops a mod
other = Console('version', version='01.002.000')
said = other.install(pack)
ok('another version of the game', said == 'fail the mod is for game version 01.000.000, and this console has 01.002.000', said)
dump = Console('dump', files={**GAME, 'eboot.bin': EBOOT[:-1] + b'\x00'})
said = dump.install(pack)
ok('another dump of the game', said.startswith('fail eboot.bin isn’t the one this mod was made from') and not dump.target.exists(), said)
middle = bytearray(PAK)
middle[3 << 20] ^= 1
dump = Console('middle', files={**GAME, 'data/main.pak': bytes(middle)})
said = dump.install(pack)
ok('a game file that differs deep inside', 'data/main.pak didn’t come out right' in said and not dump.target.exists() and not dump.stage.exists() and not dump.record.exists(), said)
full = Console('full', files=GAME)
with open(full.root / full.source / 'huge.bin', 'wb') as f:
    f.truncate(90 << 40)
huge = WORK / 'huge.zip'
edges = hashlib.sha256(bytes(2 << 20)).hexdigest()
with zipfile.ZipFile(huge, 'w') as z:
    z.writestr('gvmod.txt', f'gvmod 1\ntitle {T}\nversion 01.000.000\nbase 0 {90 << 40} {edges} huge.bin\nfile {80 << 40} {"0" * 64} big.bin\ncopy 0 0 {80 << 40}\nend 1 {80 << 40}\n')
said = full.install(huge)
ok('a full drive, before anything is written', 'GB free' in said and not full.stage.exists() and not full.record.exists(), said)
package = Console('package', kind='package')
ok('an installed package is told apart', package.info()['kind'] == 'package' and package.info()['version'] == '01.000.000', package.info())
ok('it takes no changed files', 'installed package' in package.install(pack))
adds = str(WORK / 'adds.zip')
folder = WORK / 'adds'
put(folder, {'plugin/mine.prx': b'\x7fELFmine', 'plugin/set.ini': b'a=1'})
gvmod.make(str(game), str(folder), adds)
ok('but a mod that only adds goes in', package.install(adds).startswith('ok {"files":2') and len(tree(package.target)) == 2)
stop = WORK / 'stop'
stop.write_text('')
halt = Console('stop')
big = WORK / 'bigmod'
put(big, {'long.bin': PAK + PAK})
gvmod.make(str(game), str(big), str(WORK / 'big.zip'))
ok('Stop stops it and leaves nothing', halt.install(WORK / 'big.zip', stop=stop) == 'fail Cancelled' and not halt.stage.exists() and not halt.target.exists())

# updates
second = WORK / 'second'
put(second, {'data/main.pak': PAK[:100] + b'V2' + PAK[100:], 'vr/camera.bin': mine[:5000], 'vr/new/more.bin': b'more'})
pack2 = str(WORK / 'MyMod-2.0.zip')
gvmod.make(str(game), str(second), pack2)
up = Console('update')
put(up.target, {'theirs.bin': b'x'})
up.install(pack)
ok('a newer version takes the old one’s place', up.install(pack2).startswith('ok') and tree(up.target) == {**tree(second), 'theirs.bin': hashlib.sha256(b'x').hexdigest()}, tree(up.target))
ok('the old one’s folders are gone', not (up.target / 'vr/deep').exists() and not (up.target / 'text').exists())
ok('and it comes out whole', up.remove() == 'ok {"files":3}' and tree(up.target) == {'theirs.bin': hashlib.sha256(b'x').hexdigest()})

# a power cut
cut = Console('cut')
put(cut.target, {'theirs.bin': b'x'})
cut.install(pack)
text = cut.record.read_text()
cut.remove()
cut.record.write_text(text.replace('state on', 'state placing'))
put(cut.target, {path: MOD[path] for path in ('data/main.pak', 'eboot.bin')})
put(cut.stage, {'vr/camera.bin': mine})
ok('a mod cut off while it went in is cleaned up', cut.remove() == 'ok {"files":2}' and tree(cut.target) == {'theirs.bin': hashlib.sha256(b'x').hexdigest()} and not cut.stage.exists())
put(cut.stage, {'data/half.pak': b'half'})
ok('one cut off while it was built is no trouble for the next', cut.install(pack).startswith('ok') and not cut.stage.exists())
(cut.target / 'vr/camera.bin').write_bytes(b'changed since')
ok('a file that isn’t ours any more stays', cut.remove() == 'ok {"files":5}' and (cut.target / 'vr/camera.bin').read_bytes() == b'changed since')


# a game in an image: only ShadowMount opens it, and only once Ghost VR has closed
class Smp(http.server.BaseHTTPRequestHandler):
    calls, busy, image = [], 2, None

    def log_message(self, *_):
        pass

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        if not self.path.endswith('/version'):   # modinfo only asks whether it's there
            Smp.calls.append((self.path.rsplit('/', 1)[1], body))
        code = 200
        if self.path.endswith('/mount'):
            code = 409 if Smp.busy else 200
            Smp.busy -= bool(Smp.busy)
            if code == 200:
                Smp.image.root.joinpath(Smp.image.source).parent.mkdir(parents=True, exist_ok=True)
                (Smp.image.root / 'image').rename(Smp.image.root / Smp.image.source)
        elif self.path.endswith('/unmount'):
            (Smp.image.root / Smp.image.source).rename(Smp.image.root / 'image')
        self.send_response(code)
        self.end_headers()
        self.wfile.write(b'{"status":0}')


server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Smp)
threading.Thread(target=server.serve_forever, daemon=True).start()
os.environ['GV_SMP_PORT'] = str(server.server_address[1])
image = Smp.image = Console('image', kind='image')
told = image.info()
ok('a game in an image is told apart', told == {**told, 'kind': 'image', 'readable': False, 'version': '01.000.000'}, told)
said = image.install(pack)
ok('it asks for Ghost VR to close', said == 'fail closed' and not Smp.calls, said)
source = tree(image.root / 'image')
said = image.install(pack, wait='PPSA99480', reopen='PPSA99480')
ok('then it waits for ShadowMount and puts the mod in', said == 'ready' and image.result.read_text() == 'ok mymod\n' and tree(image.target) == tree(only), said)
ok('it mounts read only and lets go after', [c[0] for c in Smp.calls] == ['mount'] * 3 + ['unmount'] and Smp.calls[0][1] == {'title_id': T, 'mode': 'ro'}, Smp.calls)
ok('the image holds what it held', tree(image.root / 'image') == source)
ok('a mod that only adds needs no image', Console('image2', kind='image').install(adds).startswith('ok'))
server.shutdown()
server.server_close()
image.remove()
said = image.install(pack, wait='PPSA99480')
ok('without ShadowMount it says so', said == 'ready' and image.result.read_text() == 'fail ShadowMount isn’t running\n', image.result.read_text())

# --- finished files out of the maker's own download, and the PS VR2 mark --------------------------------------------------------
LIST = 'system_data/priv/mms/appinfo.db'


def titles(con, value, rows=1):
    """The console's list of titles, as FW 14.23 has it: one number a key."""
    path = con.root / LIST
    path.parent.mkdir(parents=True, exist_ok=True)
    path.unlink(missing_ok=True)
    db = sqlite3.connect(path)
    db.execute('CREATE TABLE tbl_appinfo(titleId TEXT NOT NULL,metaDataId TEXT,key INT NOT NULL,val,PRIMARY KEY(titleId, metaDataId, key))')
    for title, key, val in [(T, 'ATTRIBUTE', 7), ('PPSA99002', 'ATTRIBUTE3', 64), (T, 'TITLE', 'My Game')]:
        db.execute('INSERT INTO tbl_appinfo VALUES(?,?,?,?)', (title, 'prior:internal:0', key, val))
    for i in range(rows):
        db.execute('INSERT INTO tbl_appinfo VALUES(?,?,?,?)', (T, f'prior:internal:{i}', 'ATTRIBUTE3', value))
    db.commit()
    db.close()


def listed(con, change=None):
    db = sqlite3.connect(con.root / LIST)
    if change is not None:
        db.execute("UPDATE tbl_appinfo SET val=? WHERE titleId=? AND key='ATTRIBUTE3'", (change, T))
        db.commit()
    rows = {(title, key): val for title, key, val in db.execute('SELECT titleId, key, val FROM tbl_appinfo')}
    db.close()
    assert rows[T, 'ATTRIBUTE'] == 7 and rows['PPSA99002', 'ATTRIBUTE3'] == 64 and rows[T, 'TITLE'] == 'My Game'
    return rows.get((T, 'ATTRIBUTE3'))


WAS, VR2 = 0x60040, 0x60440
vr_param = json.dumps({'attribute': 536870912, 'attribute2': 0, 'attribute3': VR2, 'contentVersion': '01.000.000', 'titleId': T}).encode()
VR = {'eboot.bin': r.randbytes(5 << 20), 'data/patch_008.pak': r.randbytes(300), 'sce_module/vr.prx': b'finished', 'sce_sys/param.json': vr_param}


def finished(files, name='finished', lies=None, flat=False):
    """A maker's zip of whole files, with the plan the app writes for it."""
    path = WORK / f'{name}.zip'
    lines = ['gvmod 1', f'title {T}', 'version 01.000.000']
    for at, blob in files.items():
        lines += [f'file {len(blob)} {hashlib.sha256(blob).hexdigest()} {at}', f'take {len(blob)} VR Mode (1)/{at}']
    lines.append(f'end {len(files)} {sum(map(len, files.values()))}')
    with zipfile.ZipFile(path, 'w') as z:
        z.writestr('gvmod.txt', '\n'.join(lines) + '\n')
        z.writestr('VR Mode (1)/ReadMe.txt', 'not listed, so it stays out')
        for at, blob in {**files, **(lies or {})}.items():
            z.writestr(f'VR Mode (1)/{at}', blob)
    return path


vr = finished(VR)
con = Console('vr2')
titles(con, WAS)
source = tree(con.root / con.source)
said = con.install(vr)
ok('finished files go in from where they are in the download', said.startswith('ok {"files":4') and tree(con.target) == {k: hashlib.sha256(v).hexdigest() for k, v in VR.items()}, said)
ok('moved, not copied: the download has none of them left', sorted(tree(con.root / 'data/pack')) == ['VR Mode (1)/ReadMe.txt', 'gvmod.txt'])
ok('the game can read them, and is as it was', not [p for p in con.target.rglob('*') if p.stat().st_mode & 0o777 != 0o777] and tree(con.root / con.source) == source)
ok('the title is marked for PS VR2', listed(con) == VR2 and f'\nvr2 {WAS}\n' in con.record.read_text())
con.install(finished({**VR, 'eboot.bin': b'newer'}, 'newer'))
ok('a newer version keeps what it was before the first', listed(con) == VR2 and f'\nvr2 {WAS}\n' in con.record.read_text())
mark = lambda: tool('modmark', title=T, root=con.root, record=con.record)
ok('a title that’s marked is left alone at a start', mark() == 'ok {"marked":false}')
listed(con, 0x40)
ok('one the console added anew is marked again', mark() == 'ok {"marked":true}' and listed(con) == 0x440 and '\nvr2 64\n' in con.record.read_text() and 'state on' in con.record.read_text())
ok('Remove puts the number back', con.remove() == 'ok {"files":4}' and listed(con) == 0x40 and not con.target.exists())
ok('and nothing is marked after it', mark() == 'ok {"marked":false}' and listed(con) == 0x40)
con.install(vr)
listed(con, 0x99440)
ok('a number that somebody else changed stays', con.remove().startswith('ok') and listed(con) == 0x99440)
con.install(vr)
ok('a game that was for PS VR2 already isn’t unmarked', '\nvr2 ' not in con.record.read_text() and con.remove().startswith('ok') and listed(con) == 0x99440)
listed(con, WAS)
con.install(vr)
con.install(pack2)
ok('a mod without VR in its place takes the mark out', listed(con) == WAS and '\nvr2 ' not in con.record.read_text() and tree(con.target) == tree(second))
con.remove()

nothing = lambda c: not c.target.exists() and not c.stage.exists() and not c.record.exists()
for what, rows in (('no such title', 0), ('two of them', 2)):
    titles(con, WAS, rows)
    said = con.install(vr)
    ok(f'a list with {what} stops it before anything changes', 'has no entry for the game' in said and nothing(con), said)
(con.root / LIST).unlink()
ok('and so does no list', 'has no entry for the game' in con.install(vr) and nothing(con) and not (con.root / LIST).exists())
titles(con, WAS)
(con.root / LIST).chmod(0o444)
said = con.install(vr)
ok('a list that can’t be written leaves no half a mod', 'can’t be changed right now' in said and nothing(con) and listed(con) == WAS, said)
(con.root / LIST).chmod(0o644)
con.install(vr)
(con.root / LIST).chmod(0o444)
ok('nor half a removal', con.remove().startswith('fail the console’s list') and con.record.exists() and len(tree(con.target)) == 4)
(con.root / LIST).chmod(0o644)
text = con.record.read_text()
con.record.write_text(text.replace('state on', 'state placing'))
ok('one cut off after the mark is unmarked too', mark() == 'ok {"marked":false}' and con.remove().startswith('ok') and listed(con) == WAS)

said = con.install(finished(VR, 'swapped', {'eboot.bin': r.randbytes(5 << 20)}))
ok('a file that isn’t the checked one', said == 'fail eboot.bin isn’t the one that was checked' and nothing(con) and listed(con) == WAS, said)
said = con.install(finished(VR, 'short', {'data/patch_008.pak': b'short'}))
ok('one that isn’t whole', said == 'fail the download has no whole data/patch_008.pak' and nothing(con), said)
con.unpack(vr)
(con.root / 'data/pack/VR Mode (1)/eboot.bin').unlink()
(con.root / 'data/pack/VR Mode (1)/eboot.bin').symlink_to(con.root / con.source / 'eboot.bin')
said = tool('modput', title=T, mod='x', sha256='0' * 64, root=con.root, record=con.record, **{'from': con.root / 'data/pack'})
ok('a link isn’t a file', said == 'fail the download has no whole eboot.bin' and nothing(con), said)
ok('Stop leaves nothing of it', con.install(vr, stop=WORK) == 'fail Cancelled' and nothing(con) and listed(con) == WAS)
late = Console('vr2-image', kind='image')
titles(late, WAS)
ok('a game in an image needs nothing opened for it', late.install(vr).startswith('ok {"files":4') and listed(late) == VR2)
one_file = finished({'a.bin': b'12345'})
with zipfile.ZipFile(one_file) as z:
    lines = z.read('gvmod.txt').decode().split('\n')
for what, line in (('half of a file', 'take 4 VR Mode (1)/a.bin'), ('more than the file', 'take 6 VR Mode (1)/a.bin'), ('a path out of the download', 'take 5 ../a.bin'),
                   ('an absolute path', 'take 5 /etc/hosts'), ('no path', 'take 5 '), ('no length', 'take a.bin')):
    con.unpack(one_file)
    (con.root / 'data/pack/gvmod.txt').write_text('\n'.join([*lines[:4], line, *lines[5:]]))
    said = tool('modput', title=T, mod='x', sha256='0' * 64, root=con.root, record=con.record, **{'from': con.root / 'data/pack'})
    ok(f'a plan can’t take {what}', 'plan isn’t right at line 5' in said and nothing(con), said)
refuses('and a maker’s pack can’t take any: that plan is the app’s own', lambda: gvmod.read_plan(lines[:-1]), '')

# --- a plan nobody's tool made ----------------------------------------------------------------------------------------------
with zipfile.ZipFile(pack) as z:
    good = z.read('gvmod.txt').decode().split('\n')[:-1]
    data = z.read('gvmod.bin')
fuzz = Console('fuzz')
outside = tree(WORK / 'game')


def both_say(lines):
    """Whether gvmod.py and the console take a plan: they have to agree."""
    folder = fuzz.root / 'data/pack'
    put(folder, {'gvmod.txt': ('\n'.join(lines) + '\n').encode(), 'gvmod.bin': data})
    try:
        plan = gvmod.read_plan(lines)
        py = T in plan['titles'] and '01.000.000' in plan['versions'] and plan['data'] == len(data)
    except ValueError:
        py = False
    said = tool('modput', title=T, mod='fuzz', sha256='0' * 64, root=fuzz.root, record=fuzz.record, **{'from': folder})
    c = not any(one in said for one in ('plan isn’t right', 'made for a newer', 'isn’t for', 'is for game version', 'the pack isn’t whole'))
    if fuzz.record.exists():
        fuzz.remove()
    return py, c, said


ok('the two agree on a good plan', both_say(good)[:2] == (True, True))
BAD = {'an absolute path': ('file 0 ' + '0' * 64 + ' /etc/x'), 'a path out of the folder': 'file 0 ' + '0' * 64 + ' a/../../x', 'a path with a backslash': 'file 0 ' + '0' * 64 + ' a\\b',
       'a path with an empty part': 'file 0 ' + '0' * 64 + ' a//b', 'a negative length': 'data 0 -5', 'a piece from no file': 'copy 99 0 10', 'a piece from past the end': f'copy 0 {len(PAK)} 10',
       'a number too big': 'copy 0 99999999999999999999 10', 'an unknown word': 'exec /bin/sh', 'no word at all': ''}
for what, bad in BAD.items():
    lines = [*good[:-1], bad, good[-1]]
    py, c, said = both_say(lines)
    ok(f'neither takes {what}', not py and not c, said)
for i in range(250):
    lines = list(good)
    at = r.randrange(len(lines))
    how = r.randrange(5)
    if how == 0:
        del lines[at]
    elif how == 1:
        lines[at] = lines[at][:r.randrange(len(lines[at]) + 1)]
    elif how == 2:
        lines.insert(at, r.choice(lines))
    elif how == 3:
        words = lines[at].split(' ')
        words[r.randrange(len(words))] = r.choice(['0', '1', '-1', '4096', '999999999999999', '', 'x', '..'])
        lines[at] = ' '.join(words)
    else:
        lines = lines[:at]
    py, c, said = both_say(lines)
    if py != c:
        ok(f'the two agree on a broken plan ({i})', False, f'{py} {c} {said} {set(lines) ^ set(good)}')
ok('they agree on 250 broken plans', True)
ok('and nothing got out of the folder', tree(WORK / 'game') == outside and not fuzz.target.exists() and not fuzz.stage.exists() and before == tree(game))

shutil.rmtree(WORK)
print(f'gvmod: {checks} checks passed')
