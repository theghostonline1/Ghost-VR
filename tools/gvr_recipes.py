#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""ghostvr.json: the file a VR mod's maker keeps in their own repository so Ghost VR can install the mod. This checks it,
finds the release files it names, looks inside them, and turns it into the recipe the app installs by. The site uses it
for every mod (gvr_desk.py); a maker can run it on their own PC before they send anything:

    python3 gvr_recipes.py <owner/repo>                   checks ghostvr.json in the repository and its newest release
    python3 gvr_recipes.py <owner/repo> my/ghostvr.json   the same with a file that isn't in the repository yet
    python3 gvr_recipes.py --start <owner/repo>           prints a ghostvr.json to begin with

Only Python 3.8 or newer is needed, and gvmod.py beside it for a PS5 game file mod. docs/manual/make-mods.md explains every field.

The rules here are the app's own (app/ghost-vr/src/data/fixes.js validEntry), which checks each recipe again on the
console; tests/app/test_gvr_recipes.py holds the two against each other.
"""
import fnmatch
import hashlib
import io
import json
import re
import sys
import unicodedata
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path

GITHUB = 'https://api.github.com'
RAW = 'https://raw.githubusercontent.com'
MAX_FILE = 4 * 1024 ** 3   # a release file bigger than this isn't a mod
MAX_PLAN = 64 * 1024 ** 2  # the list of pieces in a PS5 game file mod

# --- the app's rules (fixes.js), word for word --------------------------------------------------------------------------
S, N, B, LIST = 'text', 'number', 'yes or no', ['text']
PART = {'repo': S, 'asset': S, 'from': S, 'to': S, 'root': B, 'tag': S, 'files': LIST, 'keep': LIST, 'sha256': S, 'nexus': S, 'gid': N,
        'places': [{'from': S, 'to': S, 'files': LIST, 'keep': LIST, 'make': S}]}
RELEASE = {'repo': S, 'asset': S, 'from': S, 'tag': S, 'sha256': S, 'nexus': S, 'gid': N}
OWN_MOD = {'name': S, 'by': S, 'page': S, 'gives': S, 'archive': S, 'mark': S, 'profile': S, 'copies': [{'from': S, 'to': S, 'optional': B}],
           'folders': LIST, 'overrides': S, 'ini': {'file': S, 'set': LIST}, 'config': LIST, 'blank': LIST, 'drop': LIST, 'parts': [PART]}
ONCE = {'asset': S, 'log': S, 'undo': S, 'done': LIST, 'ok': LIST}
RESIDENT = {'asset': S, 'log': S, 'ready': S, 'stop': S, 'lock': S, 'closed': S}
SCHEMA = {
    'modrecipes': {'game': S, 'mod': S, 'by': S, 'page': S, 'exe': S, 'args': S, 'overrides': S, 'vr': S, 'checked': S, 'log': S, 'publisher': S,
                   'writes': [{'path': S, 'text': S}], 'parts': [PART]},
    'uevrpacks': {'archive': S, 'backend': RELEASE, 'profile': RELEASE, 'rev': S, 'says': S, 'kit': S, 'parts': [PART], 'own': OWN_MOD},
    'payloadmods': {'game': S, 'ids': LIST, 'titles': LIST, 'version': S, 'firmware': LIST, 'year': N, 'art': LIST, 'mod': S, 'by': S, 'page': S,
                    'repo': S, 'pre': B, 'checked': S, 'play': LIST, 'fix': LIST, 'once': ONCE, 'resident': RESIDENT, 'tag': S,
                    'pins': [{'asset': S, 'sha256': S}], 'report': [{'log': S, 'as': S}], 'context': LIST},
    'titlemods': {'label': S, 'titles': LIST, 'url': S, 'bytes': N, 'sha256': S},
    'filemods': {'titles': LIST, 'versions': LIST, 'url': S, 'bytes': N, 'sha256': S, 'size': N, 'changes': B},
}
BY_ID = ('ps4files', 'ps5files')   # these recipes go by the mod's id, the others by its games
FILE_OF = {'payload': 'payloadmods', 'ps4files': 'titlemods', 'ps5files': 'filemods', 'pcfiles': 'modrecipes', 'uevr': 'uevrpacks'}
KEY = re.compile(r'(steam|ps4|ps5|vive|meta|quest|mod):[\w.-]{1,80}', re.A)
REPO = re.compile(r'[\w.-]+/[\w.-]+', re.A)
NEXUS_MOD = re.compile(r'[A-Za-z0-9]{2,60}/\d{1,7}', re.A)
FOLDER = re.compile(r'[\w-]{1,40}', re.A)
INI_SET = re.compile(r'\w{1,60} ?= ?[\w.]{1,60}', re.A)
LOG_FILE = re.compile(r'(?:[\w .()+-]+/)*(?:[\w .()+-]+\.log|[\w .()+-]*log[\w .()+-]*\.txt)', re.I | re.A)
ELF = re.compile(r'[\w.-]{1,80}\.elf', re.A)
OWN = re.compile(r'/data/([\w.-]+)/(?:[\w.-]+/)*[\w.-]+', re.A)
SHA256 = re.compile(r'[0-9a-f]{64}')
SET = re.compile(r'[a-z0-9][a-z0-9-]{1,60}')
TAG = re.compile(r'[\w.+-]{1,80}', re.A)
ZIP_URL = re.compile(r'https://(github\.com|theghostonline\.dev)/[\w./%+-]+\.zip', re.A)
PPSA, CUSA = re.compile(r'PPSA\d{5}', re.A), re.compile(r'CUSA\d{5}', re.A)
GAME_VERSION = re.compile(r'\d{2}\.\d{3}\.\d{3}', re.A)
TAKEN_FOLDERS = ('pldmgr', 'ghostvr', 'tgovr', 'user', 'system')


def wrong(value, shape, where):
    """What in `value` isn't of `shape`, as sentences; none when it fits."""
    if shape == S:
        return [] if isinstance(value, str) and len(value) <= 2000 else [f'`{where}` has to be text']
    if shape == N:
        return [] if isinstance(value, (int, float)) and not isinstance(value, bool) else [f'`{where}` has to be a number']
    if shape == B:
        return [] if isinstance(value, bool) else [f'`{where}` has to be true or false']
    if isinstance(shape, list):
        if not isinstance(value, list) or len(value) > 64:
            return [f'`{where}` has to be a list' + (' of at most 64' if isinstance(value, list) else '')]
        return [one for i, item in enumerate(value) for one in wrong(item, shape[0], f'{where}[{i}]')]
    if not isinstance(value, dict):
        return [f'`{where}` has to be an object in {{ }}']
    out = []
    for field, item in value.items():
        if field not in shape:
            out.append(f'`{where}.{field}` isn’t something Ghost VR knows. Known here: {", ".join(shape)}')
        else:
            out += wrong(item, shape[field], f'{where}.{field}')
    return out


def relative(path):
    return not path.startswith('/') and '\\' not in path and '..' not in path.split('/')


def safe_payload(entry):
    once, resident = entry.get('once'), entry.get('resident') or {}
    report = entry.get('report') or []
    paths = [p for p in ((once or {}).get('log'), (once or {}).get('undo'), resident.get('log'), resident.get('stop'), resident.get('lock'),
                         *(one.get('log') or '/' for one in report)) if p]
    matches = [OWN.fullmatch(path) for path in paths]
    folders = {m.group(1) if m else None for m in matches}
    return bool(REPO.fullmatch(entry.get('repo', '')) and ELF.fullmatch(resident.get('asset', ''))
                and (once is None or (ELF.fullmatch(once.get('asset', '')) and once.get('log') and once.get('undo') and once.get('done') and once.get('ok')))
                and entry.get('titles') and all(PPSA.fullmatch(one) for one in entry['titles'])
                and all(matches) and all('..' not in path.split('/') for path in paths) and len(folders) <= 1 and not folders & set(TAKEN_FOLDERS)
                and (not entry.get('page') or entry['page'].startswith('https://')) and (not entry.get('tag') or TAG.fullmatch(entry['tag']))
                and all(ELF.fullmatch(pin.get('asset', '')) and SHA256.fullmatch(pin.get('sha256', '')) for pin in entry.get('pins') or [])
                and all(REPORT_AS.fullmatch(one.get('as') or '') for one in report) and len({one.get('as') for one in report}) == len(report))


# The names a payload mod's other logs go in a report under (fixes.js REPORT_AS, modlogs.js): mod-*.log, never mod-setup.log.
REPORT_AS = re.compile(r'mod-(?!setup\.log$)[a-z0-9-]{1,40}\.log', re.A)


def safe_title_mod(entry):
    return bool(ZIP_URL.fullmatch(entry.get('url', '')) and '..' not in entry['url'] and SHA256.fullmatch(entry.get('sha256', ''))
                and entry.get('bytes', 0) > 0 and entry.get('label') and entry.get('titles') and all(CUSA.fullmatch(one) for one in entry['titles']))


def safe_file_mod(entry):
    return bool(ZIP_URL.fullmatch(entry.get('url', '')) and '..' not in entry['url'] and SHA256.fullmatch(entry.get('sha256', ''))
                and entry.get('bytes', 0) > 0 and entry.get('size', 0) > 0 and isinstance(entry.get('changes'), bool)
                and entry.get('titles') and all(PPSA.fullmatch(one) for one in entry['titles'])
                and entry.get('versions') and all(GAME_VERSION.fullmatch(one) for one in entry['versions']))


def safe(entry):
    own = entry.get('own') or {}
    parts = [*(entry.get('parts') or []), *(own.get('parts') or [])]
    releases = [one for one in (*parts, entry.get('backend'), entry.get('profile')) if one]
    paths = [entry.get('exe'), entry.get('archive'), *(p for whole in releases for part in (whole, *(whole.get('places') or [])) for p in (part.get('from'), part.get('to'), *(part.get('files') or []), *(part.get('keep') or []))),
             *(one.get('path') for one in entry.get('writes') or []), own.get('mark'), own.get('profile'), (own.get('ini') or {}).get('file'), *(own.get('folders') or []), *(own.get('blank') or []), *(own.get('drop') or []),
             *(p for copy in own.get('copies') or [] for p in (copy.get('from'), copy.get('to')))]
    return bool(all('repo' not in one or REPO.fullmatch(one['repo']) for one in releases) and all(relative(path) for path in paths if path)
                and all('nexus' not in one or (NEXUS_MOD.fullmatch(one['nexus']) and one.get('gid', 0) > 0 and one['gid'] == int(one['gid']) and not one.get('repo')) for one in releases)
                and all((not one.get('sha256') or SHA256.fullmatch(one['sha256'])) and (not one.get('tag') or TAG.fullmatch(one['tag'])) for one in releases)
                and all(not page or page.startswith('https://') for page in (entry.get('page'), own.get('page')))
                and (not entry.get('kit') or FOLDER.fullmatch(entry['kit']))
                and (not entry.get('log') or (LOG_FILE.fullmatch(entry['log']) and relative(entry['log'])))
                and all(INI_SET.fullmatch(pair) for pair in [*((own.get('ini') or {}).get('set') or []), *(own.get('config') or [])])
                and (entry.get('own') is None or (own.get('name') and own.get('archive') and own.get('mark') and own.get('copies'))))


def valid_entry(name, key, entry):
    """Whether the app would take this recipe (fixes.js validEntry)."""
    if name not in SCHEMA or wrong(entry, SCHEMA[name], 'install'):
        return False
    if name == 'payloadmods':
        return bool(re.fullmatch(r'ps5:PPSA\d{5}', key, re.A)) and safe_payload(entry)
    if name == 'titlemods':
        return bool(SET.fullmatch(key)) and safe_title_mod(entry)
    if name == 'filemods':
        return bool(SET.fullmatch(key)) and safe_file_mod(entry)
    return bool(KEY.fullmatch(key)) and safe(entry)


# --- ghostvr.json -------------------------------------------------------------------------------------------------------
DOWNLOAD = {'asset': S, 'repo': S, 'tag': S, 'from': S, 'only': LIST, 'keep': LIST}
INSTALL = {   # what the maker writes; the rest of the app's recipe comes from the other fields and the release itself
    'payload': {'resident': RESIDENT, 'once': ONCE, 'play': LIST, 'fix': LIST},
    'pcfiles': {'exe': S, 'vr': S, 'args': S, 'overrides': LIST, 'log': S, 'downloads': [DOWNLOAD]},
    'uevr': {'profile': S, 'uevr': RELEASE, 'says': S, 'downloads': [DOWNLOAD]},
    'ps4files': {'asset': S, 'label': S},
    'ps5files': {'asset': S},
}
LINKS = {'source': S, 'discord': S, 'donate': S, 'page': S}
MANIFEST = {'$schema': S, 'schema': N, 'id': S, 'name': S, 'author': S, 'discord': S, 'games': LIST, 'gameName': S, 'gameVersions': LIST, 'firmware': LIST,
            'kind': S, 'install': None, 'summary': S, 'banner': S, 'card': S, 'shots': LIST, 'links': LINKS, 'credits': [{'name': S, 'for': S, 'url': S}], 'license': S}
NOT_YET = {'settings': 'A settings fix needs no repository: share it from the game’s page in Ghost VR.'}
PAGE = re.compile(r'https://[\w.-]+\.[a-z]{2,}(/[^\s"\'<>\\]*)?', re.I | re.A)
INVITE = re.compile(r'https://(discord\.gg|discord\.com/invite)/[\w-]+', re.A)
PICTURE = re.compile(r'[\w./ -]{1,200}\.(png|jpe?g|webp)', re.I | re.A)


def slug(text):
    """As the app makes an id from a name (community.js slugOf)."""
    plain = unicodedata.normalize('NFKD', str(text or '')).lower()
    return re.sub(r'^-|-$', '', re.sub(r'[^a-z0-9]+', '-', plain))[:48] or 'mod'


def line(text, most):
    """One line of plain text, without the characters that turn a line around."""
    return re.sub('[\x00-\x1f\x7f​-‏‪-‮⁦-⁩]+', ' ', str(text or '')).strip()[:most]


def game_key(text, look):
    """A game as the app's list names it, from what a maker would write: CUSA12392, PPSA38500, 1465360, a Steam page or the key."""
    text = str(text).strip()
    m = re.fullmatch(r'(?:https?://store\.steampowered\.com/app/)?(\d{1,9})(?:/.*)?', text)
    if m:
        return f'steam:{m.group(1)}'
    title = re.sub(r'^ps[45]:', '', text, flags=re.I).upper()
    if PPSA.fullmatch(title) or CUSA.fullmatch(title):
        return look.titles.get(title) or (f'ps5:{title}' if title.startswith('P') else '')
    return text if KEY.fullmatch(text) and text in look.listed else ''


class Look:
    """The app's games: key -> [name, type, ...] and title id -> key."""
    def __init__(self, listed=None, titles=None):
        self.listed, self.titles = listed or {}, titles or {}


def read_manifest(raw, repo, look):
    """(mod, problems) from a ghostvr.json. The mod has `entry` (what the feed will have, with an unfinished `install`), `files` (the
    release files it needs) and `pictures` (as the maker wrote them); it's None when there are problems."""
    if not isinstance(raw, dict):
        return None, ['ghostvr.json has to be an object in { }']
    bad = []
    for field, value in raw.items():
        if field not in MANIFEST:
            bad.append(f'`{field}` isn’t something Ghost VR knows. Known: {", ".join(f for f in MANIFEST if f != "$schema")}')
        elif MANIFEST[field] is not None:
            bad += wrong(value, MANIFEST[field], field)
    if bad:
        return None, bad
    if raw.get('schema') != 1:
        bad.append('`schema` has to be 1')
    for field, about in (('name', 'the mod’s name'), ('author', 'your name as you want it shown'), ('summary', 'one line on what it does'), ('kind', 'one of payload, pcfiles, uevr, ps4files, ps5files'),
                         ('games', 'the games it’s for'), ('install', 'how it goes in')):
        if not raw.get(field):
            bad.append(f'`{field}` is missing: {about}')
    kind = raw.get('kind')
    if kind in NOT_YET:
        return None, [NOT_YET[kind]]
    if kind and kind not in INSTALL:
        bad.append(f'`kind` has to be one of {", ".join(INSTALL)}')
    if bad:
        return None, bad
    if not REPO.fullmatch(repo):
        return None, ['the repository has to be owner/name on GitHub']
    install = raw['install']
    bad += wrong(install, INSTALL[kind], 'install')
    if len(raw['summary']) > 140:
        bad.append(f'`summary` is {len(raw["summary"])} characters, 140 is the most')
    ident = raw.get('id') or slug(raw['name'])
    if not SET.fullmatch(ident):
        bad.append('`id` has to be small letters, digits and dashes')
    keys, regions = [], []   # the PS5 ids Ghost VR doesn't have yet are one game's regions: the first names it
    for game in raw['games']:
        key = game_key(game, look)
        want = {'payload': 'ps5:', 'ps5files': 'ps5:', 'ps4files': 'ps4:'}.get(kind)
        if not key:
            bad.append(f'`games`: Ghost VR doesn’t know “{line(game, 60)}”. Use the title id (PPSA12345, CUSA12345) or the number in its Steam page’s address')
        elif want and not key.startswith(want):
            bad.append(f'`games`: “{line(game, 60)}” isn’t a {want[:3].upper()} game, and that’s what a {kind} mod is for')
        elif key.startswith('steam:') and look.listed and key not in look.listed:
            bad.append(f'`games`: “{line(game, 60)}” isn’t in Ghost VR’s list yet. Ask in #workshop and it can be added')
        elif key.startswith('ps5:') and key not in look.listed:
            regions += [key] if key not in regions else []
        elif key not in keys:
            keys.append(key)
    keys += regions[:1]
    if len(keys) > 12:
        bad.append('`games` takes 12 at most')
    new_game = regions[0] if regions else None
    if new_game and not raw.get('gameName'):
        bad.append(f'`gameName` is missing: {new_game[4:]} is new to Ghost VR, so say what the game is called')
    if kind == 'payload' and len(raw.get('gameVersions') or []) > 1:
        bad.append('`gameVersions`: a payload mod names one version of the game, or none')
    for fw in raw.get('firmware') or []:
        if not re.fullmatch(r'\d{1,2}\.\d{2}', fw):
            bad.append(f'`firmware`: “{line(fw, 20)}” has to look like 13.60')
    links = {name: url for name, url in (raw.get('links') or {}).items() if url}
    for name, url in links.items():
        if not PAGE.fullmatch(url) or len(url) > 300:
            bad.append(f'`links.{name}` has to be an https address')
        elif name == 'discord' and not INVITE.fullmatch(url):
            bad.append('`links.discord` has to be a Discord invite')
    for credit in raw.get('credits') or []:
        if not credit.get('name'):
            bad.append('`credits`: each one needs a name')
    pictures = {'banner': raw.get('banner', ''), 'card': raw.get('card', ''), 'shots': (raw.get('shots') or [])[:6]}
    for path in (pictures['banner'], pictures['card'], *pictures['shots']):
        if path and (not PICTURE.fullmatch(path) or not relative(path)):
            bad.append(f'“{line(path, 80)}” has to be a .jpg, .png or .webp in your repository')
    if bad:
        return None, bad

    files = []
    def want_file(asset, where, **more):
        if not asset or '/' in asset:
            bad.append(f'`{where}` has to be the name of a file in your release; * stands for the part that changes')
        files.append({'repo': repo, 'asset': asset or '', 'tag': '', 'where': where, **more})
    name, by = line(raw['name'], 60), line(raw['author'], 48)
    game = (look.listed.get(keys[0]) or [line(raw.get('gameName'), 100)])[0]
    base = {'game': game, 'mod': name, 'by': by, 'page': links.get('source') or f'https://github.com/{repo}'}
    if kind == 'payload':
        titles = [key[4:] for key in keys if key.startswith('ps5:')]
        asked = [re.sub(r'^ps5:', '', str(one).strip(), flags=re.I).upper() for one in raw['games']]
        recipe = {**base, 'ids': sorted({*asked, *titles}), 'titles': [one for one in dict.fromkeys(asked) if PPSA.fullmatch(one)], 'repo': repo, **install}
        if raw.get('gameVersions'):
            recipe['version'] = raw['gameVersions'][0]
        if raw.get('firmware'):
            recipe['firmware'] = raw['firmware']
        for step in ('once', 'resident'):
            if step in install:
                want_file(install[step].get('asset'), f'install.{step}.asset', step=step, together=True)
        if 'resident' not in install:
            bad.append('`install.resident` is missing: the payload that runs beside the game')
        ours = {m.group(1) if m else None for m in (OWN.fullmatch(path) for path in
                [(install.get(step) or {}).get(f) for step in ('once', 'resident') for f in ('log', 'undo', 'stop', 'lock')] if path)}
        if None in ours or len(ours) > 1 or ours & set(TAKEN_FOLDERS):
            bad.append('the logs and marker files all have to sit in one folder of your own, like /data/mymod/')
        if 'once' in install and not all(install['once'].get(f) for f in ('log', 'undo', 'done', 'ok')):
            bad.append('`install.once` needs `log`, `undo`, `done` and `ok`, so Ghost VR can tell it worked and take it back')
    elif kind in ('pcfiles', 'uevr'):
        recipe = dict(base) if kind == 'pcfiles' else {}
        if kind == 'pcfiles':
            if not install.get('exe'):
                bad.append('`install.exe` is missing: the game’s program, like Game.exe')
            if install.get('vr') not in ('openxr', 'openvr'):
                bad.append('`install.vr` has to be openxr or openvr: what your mod talks to')
            for dll in install.get('overrides') or []:
                if not re.fullmatch(r'[\w-]{1,40}', dll, re.A):
                    bad.append(f'`install.overrides`: “{line(dll, 40)}” has to be a DLL’s name without .dll, like dxgi')
            recipe.update({field: install[field] for field in ('exe', 'args', 'vr', 'log') if install.get(field)})
            if install.get('log') and not (LOG_FILE.fullmatch(install['log']) and relative(install['log'])):
                bad.append('`install.log` has to be a log file the mod writes in the game’s folder, like MyMod/log.txt')
            if install.get('overrides'):
                recipe['overrides'] = f'{",".join(install["overrides"])}=n,b'
            if not install.get('downloads'):
                bad.append('`install.downloads` is missing: the release files that go beside the game')
        else:
            want_file(install.get('profile'), 'install.profile', at='profile')
            if install.get('says'):
                recipe['says'] = line(install['says'], 200)
            if install.get('uevr'):
                own = {'repo': repo, 'tag': '', **{f: v for f, v in install['uevr'].items() if v and f != 'sha256'}}
                if not own.get('asset') or (own['repo'] != repo and not own['tag']):
                    bad.append('`install.uevr` needs `asset`, and `repo` with `tag` when the UEVR build isn’t in your own release')
                files.append({'asset': '', **own, 'where': 'install.uevr', 'at': 'backend'})
        recipe['parts'] = []
        for i, part in enumerate(install.get('downloads') or []):
            made = {new: part[old] for old, new in (('from', 'from'), ('only', 'files'), ('keep', 'keep')) if part.get(old)}
            if any(not relative(path) for path in (made.get('from', ''), *made.get('files', []), *made.get('keep', []))):
                bad.append(f'`install.downloads[{i}]`: paths stay inside the download, with / between folders')
            if kind == 'uevr' and part.get('keep'):
                bad.append(f'`install.downloads[{i}].keep` is for files beside the game. What a player sets in UEVR’s own menu isn’t in the profile')
            if part.get('repo') and part['repo'] != repo and not part.get('tag'):
                bad.append(f'`install.downloads[{i}].tag` is missing: a file from someone else’s repository needs the release you tested')
            recipe['parts'].append(made)
            want_file(part.get('asset'), f'install.downloads[{i}].asset', part=i)
            files[-1].update({f: part[f] for f in ('repo', 'tag') if part.get(f)})
        if not recipe['parts']:
            del recipe['parts']
    elif kind == 'ps5files':   # what it's for and what it takes comes from the pack itself (check_files)
        recipe = {}
        want_file(install.get('asset'), 'install.asset', at='url', pack=True)
        for version in raw.get('gameVersions') or []:
            if not GAME_VERSION.fullmatch(version):
                bad.append(f'`gameVersions`: “{line(version, 20)}” has to look like 01.000.000, as gvmod.py says it')
    else:
        asked = [str(one).strip().upper() for one in raw['games'] if CUSA.fullmatch(str(one).strip().upper())]
        titles = asked or [title for title, key in look.titles.items() if key in keys and CUSA.fullmatch(title)]
        recipe = {'label': line(install.get('label') or raw['name'], 40), 'titles': titles}
        want_file(install.get('asset'), 'install.asset', at='url')
    for one in files:
        if not REPO.fullmatch(one['repo']):
            bad.append(f'`{one["where"]}`: the repository has to be owner/name')
    if bad:
        return None, bad
    entry = {'name': name, 'by': by, 'kind': kind, 'games': keys, 'summary': line(raw['summary'], 140), 'install': recipe,
             'links': {'source': f'https://github.com/{repo}', **links}, 'license': line(raw.get('license'), 40),
             'credits': [{'name': line(one['name'], 48), 'for': line(one.get('for'), 80), **({'url': one['url']} if PAGE.fullmatch(one.get('url') or '') else {})}
                         for one in (raw.get('credits') or [])[:20]],
             'firmware': raw.get('firmware') or [], 'versions': [line(one, 16) for one in raw.get('gameVersions') or []][:12]}
    mod = {'id': ident, 'repo': repo, 'entry': entry, 'files': files, 'pictures': pictures, 'discord': line(raw.get('discord'), 40).lstrip('@'),
           'asked': [re.sub(r'^ps[45]:', '', str(one).strip(), flags=re.I).upper() for one in raw['games']]}
    if new_game:
        mod['game'] = {'k': new_game, 'n': line(raw['gameName'], 100), 'ids': [key[4:] for key in regions]}
    return mod, []


# --- the release ----------------------------------------------------------------------------------------------------------

def match(assets, pattern):
    """A release's file by its name, * for the part that changes."""
    return next((one for one in assets if fnmatch.fnmatchcase(one['name'].lower(), pattern.replace('[', '[[]').lower())), None)


def pick_files(mod, releases_of):
    """Finds each file the mod needs and the release it's in: (tag, problems). `releases_of` gives a repository's releases as GitHub lists
    them. The files of the maker's own repository come from one release, the newest that has them all."""
    bad = []
    mine = [one for one in mod['files'] if one['repo'] == mod['repo'] and not one['tag']]
    tag = ''
    if mine:
        releases = sorted((one for one in releases_of(mod['repo']) if not one.get('draft')), key=lambda one: one.get('published_at') or '', reverse=True)
        if not releases:
            return '', ['your repository has no release yet. Publish one on GitHub with the mod’s files attached']
        for release in releases:
            found = [match(release.get('assets') or [], one['asset']) for one in mine]
            if all(found):
                tag = release['tag_name']
                for one, asset in zip(mine, found):
                    one.update(tag=tag, found=asset)
                mod['published'] = (release.get('published_at') or '')[:10]
                mod['notes'] = line((release.get('body') or '').replace('\n', ' '), 300)
                mod['pre'] = bool(release.get('prerelease'))
                break
        else:
            have = ', '.join(one['name'] for one in (releases[0].get('assets') or [])[:8]) or 'no files'
            for one in mine:
                if not match(releases[0].get('assets') or [], one['asset']):
                    bad.append(f'`{one["where"]}`: your newest release ({releases[0]["tag_name"]}) has no file like “{line(one["asset"], 80)}”. It has {have}')
            if not bad:
                bad.append('no single release has every file the mod needs')
    for one in mod['files']:
        if one in mine:
            continue
        release = next((r for r in releases_of(one['repo']) if r.get('tag_name') == one['tag'] and not r.get('draft')), None) if one['tag'] else None
        asset = match((release or {}).get('assets') or [], one['asset'])
        if not asset:
            bad.append(f'`{one["where"]}`: {one["repo"]} has no {line(one["asset"], 80)} in {line(one["tag"], 60) or "a release you name"}')
        one['found'] = asset
    for one in mod['files']:
        asset = one.get('found')
        if asset and asset.get('size', 0) > MAX_FILE:
            bad.append(f'{asset["name"]} is {asset["size"] >> 30} GB. A mod never has the game in it')
        if asset and not TAG.fullmatch(one['tag']):
            bad.append(f'the release tag “{line(one["tag"], 60)}” has to be letters, digits, dots, dashes or +')
    return tag, bad


def sha_of(asset):
    """GitHub's own SHA-256 of a release file, or ''."""
    m = re.fullmatch(r'sha256:([0-9a-f]{64})', asset.get('digest') or '')
    return m.group(1) if m else ''


def finish(mod):
    """The recipe with the exact files it was checked with, and what's still wrong with it."""
    entry = json.loads(json.dumps(mod['entry']))
    recipe, kind = entry['install'], entry['kind']
    exact = lambda one: {'repo': one['repo'], 'asset': f'^{re.escape(one["found"]["name"])}$', 'tag': one['tag'], 'sha256': one['sha256']}
    for one in mod['files']:
        if kind == 'payload':
            recipe[one['step']] = {**recipe[one['step']], 'asset': one['found']['name']}
            recipe['tag'] = one['tag']
            recipe['pins'] = [*recipe.get('pins', []), {'asset': one['found']['name'], 'sha256': one['sha256']}]
            if mod.get('pre'):
                recipe['pre'] = True
        elif 'part' in one:
            recipe['parts'][one['part']] = {**exact(one), **recipe['parts'][one['part']]}
        elif one['at'] == 'url':
            recipe.update(url=one['found']['browser_download_url'], bytes=one['found']['size'], sha256=one['sha256'])
            if mod.get('plan'):
                recipe.update(mod['plan'])
                entry['versions'] = mod['plan']['versions'][:12]
        else:   # a profile or a UEVR build, which the app looks up by name
            recipe[one['at']] = {**exact(one), 'asset': one['found']['name']}
    entry['tag'] = next((one['tag'] for one in mod['files'] if one['repo'] == mod['repo']), '')
    entry['updated'] = mod.get('published', '')
    keys = [mod['id']] if kind in BY_ID else entry['games']
    bad = [] if all(valid_entry(FILE_OF[kind], key, recipe) for key in keys) else \
        (wrong(recipe, SCHEMA[FILE_OF[kind]], 'install') or ['Ghost VR can’t install it the way ghostvr.json says. Ask in #workshop and bring this file'])
    return entry, bad


# --- what's in the files ----------------------------------------------------------------------------------------------------
NEVER = [   # (pattern on the whole path in small letters, what it is)
    (re.compile(r'(^|/)eboot(_dec)?\.(bin|elf|self)$'), 'a console game’s own program'),
    (re.compile(r'\.(pkg|ffpkg|ffpfs|ffpfsc|exfat|iso|nsp|xci|nca|vpk0)$'), 'a whole game or an installer of one'),
    (re.compile(r'\.pup$'), 'a firmware file'),
    (re.compile(r'(^|/)((prod|title|dev)\.keys|keys\.(txt|json|db)|.*\.rap|.*\.rif)$'), 'keys or a licence file'),
    (re.compile(r'(^|/)(libsce[\w.]*|libkernel[\w.]*|libc)\.s?prx$'), 'one of the console’s own libraries'),
]
CONSOLE = re.compile(r'\.(elf|prx|sprx|self)$')
PROGRAM = re.compile(r'\.(exe|dll|asi|sys)$')
SCRIPT = re.compile(r'\.(bat|cmd|ps1|vbs|js|scr|msi|lnk|hta|reg|jar)$')
PACKED = re.compile(r'\.(zip|7z|rar|tar|gz|xz)$')


def look_inside(names, mod, sizes=None):
    """What a download holds: (what can't be in a mod, what a reviewer should know, whether it has code that runs on the console)."""
    never, notes, console = [], [], False
    exe = (mod['entry']['install'].get('exe') or '').lower().rsplit('/', 1)[-1]
    programs, scripts, packed, steam = [], [], [], False
    for name in names:
        low = name.replace('\\', '/').lower()
        base = low.rsplit('/', 1)[-1]
        if low.startswith('/') or '..' in low.split('/') or re.match(r'[a-z]:', low):
            never.append(f'{line(name, 100)}: a path that leaves the mod’s folder')
            continue
        hit = next((what for pattern, what in NEVER if pattern.search(low)), None)
        if hit:
            never.append(f'{line(name, 100)}: {hit}')
        elif exe and base == exe:
            never.append(f'{line(name, 100)}: the game’s own program')
        console = console or bool(CONSOLE.search(base))
        steam = steam or base in ('steam_api.dll', 'steam_api64.dll', 'steam_emu.ini')
        programs += [base] if PROGRAM.search(base) else []
        scripts += [base] if SCRIPT.search(base) else []
        packed += [base] if PACKED.search(base) else []
    if programs:
        notes.append(f'{len(programs)} Windows program file{"" if len(programs) == 1 else "s"}: {line(", ".join(programs[:8]), 200)}{" …" if len(programs) > 8 else ""}')
    if steam:
        notes.append('replaces Steam’s own library: check it isn’t a crack')
    if scripts:
        notes.append(f'scripts: {line(", ".join(scripts[:8]), 200)}')
    if packed:
        notes.append(f'archives inside it, not looked into: {line(", ".join(packed[:8]), 200)}')
    total = sum((sizes or {}).values())
    if total > 1024 ** 3:
        notes.append(f'{total / 1024 ** 3:.1f} GB unpacked: check it has no game data in it')
    return never, notes, console


def inspect_pack(z, infos, name, mod):
    """look_inside for a PS5 game file mod: what its plan says it makes, which is all a console would do with it."""
    try:
        import gvmod
    except ImportError:
        raise OSError('download gvmod.py too and keep it beside gvr_recipes.py: it knows what’s in a PS5 game file mod') from None
    sizes = {one.filename: one.file_size for one in infos}
    if gvmod.PLAN not in sizes or set(sizes) - {gvmod.PLAN, gvmod.DATA}:
        return [f'{name} isn’t a pack gvmod.py made'], [], False
    if sizes[gvmod.PLAN] > MAX_PLAN:
        return [f'{name}: its plan is {sizes[gvmod.PLAN] >> 20} MB'], [], False
    try:
        with z.open(gvmod.PLAN) as f:
            plan = gvmod.read_plan(one.decode('utf-8') for one in f)
    except ValueError as error:   # a name that isn't UTF-8 too
        return [f'{name}: {line(error, 200)}'], [], False
    never, notes, console = gvmod.judge(plan)
    if sizes.get(gvmod.DATA, 0) != plan['data']:
        never.append(f'{name}: its data isn’t whole')
    never += [f'{name} isn’t for {one}. Make it with `--title {one}` if the same files work there' for one in mod['asked'] if one not in plan['titles']]
    never += [f'{name} isn’t for game version {one}. Make it with `--version {one}` if the same files work there' for one in mod['entry']['versions'] if one not in plan['versions']]
    mod['plan'] = {'titles': plan['titles'], 'versions': plan['versions'], 'size': plan['bytes'], 'changes': bool(plan['bases'])}
    return [line(one, 300) for one in never[:20]], notes, console


def inspect(f, name, mod):
    """look_inside for an open file, here or on GitHub (Remote)."""
    low = name.lower()
    head = f.read(4)
    if low.endswith('.zip'):
        try:
            with zipfile.ZipFile(f) as z:
                infos = [one for one in z.infolist() if not one.is_dir()]
                if mod['entry']['kind'] == 'ps5files':
                    return inspect_pack(z, infos, name, mod)
        except (zipfile.BadZipFile, NotImplementedError):
            return [f'{name} isn’t a zip that opens'], [], False
        if len(infos) > 20000:
            return [f'{name} has {len(infos)} files in it'], [], False
        if not infos:
            return [f'{name} is empty'], [], False
        return look_inside([one.filename for one in infos], mod, {one.filename: one.file_size for one in infos})
    never, notes, console = look_inside([name], mod)
    if low.endswith(('.7z', '.rar')):
        notes = [f'{name} isn’t a zip, so nobody looked inside it']
    if low.endswith('.elf') and head != b'\x7fELF':
        never.append(f'{name} isn’t a payload (no ELF in it)')
    return never, notes, console or head == b'\x7fELF'


class Remote(io.RawIOBase):
    """A release file read where it is, a part at a time: a zip's list is at its end, so even a big one costs a few requests."""
    PART = 256 * 1024

    def __init__(self, url, size):
        self.url, self.size, self.at, self.parts = url, size, 0, {}

    def readable(self):
        return True

    def seekable(self):
        return True

    def seek(self, offset, whence=0):
        self.at = max(0, offset + (0, self.at, self.size)[whence])
        return self.at

    def tell(self):
        return self.at

    def part(self, n):
        if n not in self.parts:
            if len(self.parts) > 200:
                raise OSError('its list is too long to read')
            start = n * self.PART
            req = urllib.request.Request(self.url, headers={'User-Agent': 'gvr-recipes', 'Range': f'bytes={start}-{min(start + self.PART, self.size) - 1}'})
            with urllib.request.urlopen(req, timeout=60) as r:
                if r.status != 206 and self.size > self.PART:
                    raise OSError('it can’t be read in parts')
                self.parts[n] = r.read(self.PART)
        return self.parts[n]

    def readinto(self, into):
        if self.at >= self.size:
            return 0
        n, skip = divmod(self.at, self.PART)
        data = self.part(n)[skip:skip + len(into)]
        into[:len(data)] = data
        self.at += len(data)
        return len(data)


def check_files(mod):
    """Looks inside every file the mod needs and gives each its SHA-256: (what can't be in a mod, what a reviewer should know, console code)."""
    never, notes, console = [], [], False
    for one in mod['files']:
        asset = one['found']
        one['sha256'] = sha_of(asset)
        if not one['sha256']:   # uploaded before GitHub kept them: read through once, nothing is stored
            digest = hashlib.sha256()
            with urllib.request.urlopen(urllib.request.Request(asset['browser_download_url'], headers={'User-Agent': 'gvr-recipes'}), timeout=60) as r:
                for block in iter(lambda: r.read(1 << 20), b''):
                    digest.update(block)
            one['sha256'] = digest.hexdigest()
        bad, told, runs = inspect(io.BufferedReader(Remote(asset['browser_download_url'], asset['size'])), asset['name'], mod)
        never += bad
        notes += [f'{asset["name"]}: {note}' if len(mod['files']) > 1 else note for note in told]
        console = console or runs
    return never, notes, console


def starter(repo, releases):
    """A ghostvr.json to begin with, from what the repository's newest release holds."""
    newest = next((one for one in releases if not one.get('draft')), {})
    names = [one['name'] for one in newest.get('assets') or []]
    star = lambda name: re.sub(r'v?\d+([._-]\d+)+', '*', name) if name else 'MyMod-*.zip'
    owner, name = repo.split('/')
    elf, archive = next((n for n in names if n.lower().endswith('.elf')), ''), next((n for n in names if n.lower().endswith('.zip')), '')
    out = {'schema': 1, 'name': name.replace('-', ' ').replace('_', ' '), 'author': owner, 'discord': 'your Discord username',
           'summary': 'One line on what it does for the player', 'games': [], 'gameVersions': [], 'firmware': []}
    if re.search(r'PPSA\d{5}|gvmod', archive):
        out.update(games=[(re.search(r'PPSA\d{5}', archive) or ['PPSA00000'])[0]], gameName='', kind='ps5files', install={'asset': star(archive)})
    elif elf:
        out.update(games=['PPSA00000'], kind='payload', install={'resident': {'asset': star(elf)}})
    elif 'uevr' in f'{name} {archive}'.lower():
        out.update(games=['1234560'], kind='uevr', install={'profile': star(archive)})
    else:
        dll = next((n for n in names if n.lower().endswith('.dll')), '')
        out.update(games=['1234560'], kind='pcfiles', install={'exe': 'Game.exe', 'vr': 'openxr', 'overrides': [dll[:-4]] if dll else [], 'downloads': [{'asset': star(dll or archive)}]})
    return {**out, 'banner': 'media/banner.jpg', 'shots': [], 'links': {'source': f'https://github.com/{repo}', 'discord': '', 'donate': ''}, 'credits': [], 'license': ''}


def glob(asset):
    """The app's pattern for a release file as a maker writes it: ^MyMod_v.*\\.zip$ is MyMod_v*.zip."""
    out = re.sub(r'\\d[+*]?|\\(.)|\.[*+]\??|\[[^\]]*\][*+]?', lambda m: m.group(1) or '*', re.sub(r'^\^|\$$', '', asset))
    return re.sub(r'\*(?:\.?\*)+', '*', out)


def manifest_of(own, repo):
    """A ghostvr.json that says what the app already does for this mod, for its maker to take over; None when it can't say all of it."""
    recipe, kind = own['install'], own['kind']
    if recipe.get('own') or recipe.get('kit') or kind not in INSTALL or kind in BY_ID:
        return None
    parts = []
    for part in recipe.get('parts') or []:
        mine = part['repo'].lower() == repo.lower()
        parts.append({**({} if mine else {'repo': part['repo'], 'tag': part.get('tag', '')}), 'asset': glob(part['asset']),
                      **{new: part[old] for old, new in (('from', 'from'), ('files', 'only'), ('keep', 'keep')) if part.get(old)}})
    games = [re.sub(r'^(steam|ps5):', '', key) for key in own['games']]
    if kind == 'payload':
        games, install = recipe['titles'], {step: recipe[step] for step in ('resident', 'once', 'play', 'fix') if recipe.get(step)}
    elif kind == 'pcfiles':
        dlls = re.fullmatch(r'([\w,-]+)=n,b', recipe.get('overrides', ''))
        install = {'exe': recipe['exe'], 'vr': recipe['vr'], **{field: recipe[field] for field in ('args', 'log') if recipe.get(field)}, **({'overrides': dlls.group(1).split(',')} if dlls else {}), 'downloads': parts}
    else:
        backend = {k: v for k, v in (recipe.get('backend') or {}).items() if k != 'repo' or v.lower() != repo.lower()}
        install = {'profile': recipe['profile']['asset'], **({'uevr': backend} if backend else {}), **({'says': recipe['says']} if recipe.get('says') else {}), **({'downloads': parts} if parts else {})}
    links = {name: url for name, url in own.get('links', {}).items() if url}
    return {'schema': 1, 'id': own['id'], 'name': own['name'], 'author': own['by'], 'discord': '', 'summary': own.get('summary', ''), 'games': games,
            'gameVersions': own.get('versions', []), 'firmware': own.get('firmware', []), 'kind': kind, 'install': install, 'banner': '', 'shots': [],
            'links': {'source': f'https://github.com/{repo}', 'discord': '', 'donate': '', **links}, 'credits': own.get('credits', []), 'license': own.get('license', '')}


def pretty(manifest):
    """A ghostvr.json as a person would write it: short lists on one line."""
    text = json.dumps(manifest, indent=2, ensure_ascii=False)
    short = lambda m: one if len(one := '[' + ', '.join(part.strip() for part in m.group(1).split('\n') if part.strip()).replace(',,', ',') + ']') <= 90 else m.group(0)
    return re.sub(r'\[\n([^\[\]{}]*?)\n\s*\]', short, text)


# --- on a maker's own PC ------------------------------------------------------------------------------------------------------

def fetch(url, most=8 * 1024 * 1024):
    req = urllib.request.Request(url, headers={'User-Agent': 'gvr-recipes', 'Accept': 'application/vnd.github+json' if 'api.' in url else '*/*'})
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read(most)


def main():
    args = sys.argv[1:]
    start = args[:1] == ['--start']
    args = args[1:] if start else args
    if not args or not REPO.fullmatch(args[0]):
        raise SystemExit(__doc__)
    repo, cache = args[0], {}

    def releases_of(name):
        if name not in cache:
            cache[name] = json.loads(fetch(f'{GITHUB}/repos/{name}/releases?per_page=100'))
        return cache[name]
    try:
        if start:
            print(pretty(starter(repo, releases_of(repo))))
            return
        raw = json.loads(Path(args[1]).read_text(encoding='utf-8') if len(args) > 1 else fetch(f'{RAW}/{repo}/HEAD/ghostvr.json'))
        try:   # the games Ghost VR lists, so a wrong id shows here too
            listed = {row[0]: row[1:] for row in json.loads(fetch('https://theghostonline.dev/gvr/v1/games.json', 32 * 1024 * 1024))['games']}
        except (OSError, ValueError, KeyError):
            listed = {}
        titles = {key.split(':')[1]: key for key in listed if key[:4] in ('ps4:', 'ps5:')}
        mod, bad = read_manifest(raw, repo, Look(listed, titles))
        if mod:
            tag, bad = pick_files(mod, releases_of)
    except urllib.error.HTTPError as error:
        raise SystemExit(f'{error.code} for {error.url}' + ('\nThere’s no ghostvr.json in the repository yet. --start prints one to begin with' if error.code == 404 else ''))
    except (OSError, ValueError) as error:
        raise SystemExit(f'ghostvr.json can’t be read: {error}')
    if not bad:
        bad, notes, _ = check_files(mod)
        for note in notes:
            print(f'  {note}')
        bad = bad or finish(mod)[1]
    if bad:
        print(*(f'- {one.replace("`", "")}' for one in bad), sep='\n')
        raise SystemExit(1)
    print(f'{mod["entry"]["name"]} {tag}: fine. Add it at https://theghostonline.dev/gvr/mods/submit or with the button in #make-mods')


if __name__ == '__main__':
    main()
