#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Where VR mods come in: their makers send a repository, this checks it, a reviewer ticks it on Discord, and it's in the
app. Loaded by compat_server.py beside gvr_mods.py, which serves what's live.

  POST /gvr/v1/mods/submit   {repo}     a maker's repository (also sent again after a release, to have it checked at once)
  GET  /gvr/v1/mods/submit?repo=        where it stands
  POST /gvr/v1/discord                  Discord's buttons, forms and /link, signed by Discord
  POST /gvr/v1/mods/fix                 a player's fix: settings only (the app's Share my fix)
  POST, GET, DELETE /gvr/v1/link        a console and the Discord account its player linked, for credit

A mod is the maker's ghostvr.json and their release (gvr_recipes.py). Its way through:

  checked by this server -> problems: the maker is told, and it's checked again when they change something
                         -> review:   a card in #mod-review, with Approve, Ask and Decline
  approved -> live: in the app's feed, a post in #vr-mods, the VR Creator role for its maker
  an update -> live by itself when only the files and the words changed and none of it runs on the console, or its maker
               is trusted; anything else is a new card, and what was live stays live until it's ticked

Anyone with the Reviewer or Mod role may tick a mod, but not their own, and only the owner one with code that runs on the
console itself. Every step is saved before the next, and Discord is brought in line with what's saved, so a restart or a
call that failed is made up for on the next pass.
"""
import copy
import hashlib
import json
import re
import secrets
import shutil
import subprocess
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from datetime import datetime, timezone
from pathlib import Path

import gvr_recipes as recipes

SITE = 'https://theghostonline.dev'
MANUAL = 'https://theghostonline1.github.io/Ghost-VR/make-mods.html'
REPO = re.compile(r'(?:https?://)?(?:www\.)?(?:github\.com/)?([A-Za-z0-9][A-Za-z0-9-]{0,38})/([\w.-]{1,100}?)(?:\.git)?(?:/.*)?', re.A)
ART_BUDGET = 150 * 1024 * 1024
PICTURE_MAX = 8 * 1024 * 1024
SIZES = {'banner': (1280, 720), 'card': (640, 360), 'shot': (1280, 720)}
LOOK_EVERY = 600            # a live mod's repository is asked for new commits and tags this often (no API call)
AGAIN = (600, 1800, 5400)   # a new tag's release is often built after it: looked at again after these
REMIND = 24 * 3600
CODE_LIFE = 600
ALPHABET = 'ABCDEFGHJKMNPQRSTUVWXYZ23456789'
CONFIRMS = 3                # other consoles that say a shared fix works before it earns the role
STAFF_SAYS = {'review': 'Waiting for a check', 'asked': 'Waiting for its maker', 'live': 'In the app', 'declined': 'Declined', 'pulled': 'Taken off the list',
              'problems': 'Its maker has something to put right'}


# --- Discord's signature (RFC 8032, ed25519), since the server has no library for it ------------------------------------
P = 2 ** 255 - 19
L = 2 ** 252 + 27742317777372353535851937790883648493
D = -121665 * pow(121666, P - 2, P) % P
I = pow(2, (P - 1) // 4, P)


def _add(a, b):
    e, f = (a[1] - a[0]) * (b[1] - b[0]) % P, (a[1] + a[0]) * (b[1] + b[0]) % P
    c, d = 2 * a[3] * b[3] * D % P, 2 * a[2] * b[2] % P
    g, h, i, j = f - e, d - c, d + c, f + e
    return g * h % P, i * j % P, h * i % P, g * j % P


def _mul(s, point):
    out = (0, 1, 1, 0)
    while s:
        if s & 1:
            out = _add(out, point)
        point = _add(point, point)
        s >>= 1
    return out


def _point(data):
    y = int.from_bytes(data, 'little')
    sign, y = y >> 255, y & (1 << 255) - 1
    if y >= P:
        return None
    xx = (y * y - 1) * pow(D * y * y + 1, P - 2, P) % P
    x = pow(xx, (P + 3) // 8, P)
    if (x * x - xx) % P:
        x = x * I % P
    if (x * x - xx) % P or (x == 0 and sign):
        return None
    x = P - x if x & 1 != sign else x
    return x, y, 1, x * y % P


BASE = _point((4 * pow(5, P - 2, P) % P).to_bytes(32, 'little'))


def verify(key, signature, message):
    """Whether `signature` (hex) of `message` was made with the private half of `key` (hex)."""
    try:
        key, signature = bytes.fromhex(key), bytes.fromhex(signature)
    except (TypeError, ValueError):
        return False
    if len(key) != 32 or len(signature) != 64:
        return False
    a, r, s = _point(key), _point(signature[:32]), int.from_bytes(signature[32:], 'little')
    if a is None or r is None or s >= L:
        return False
    h = int.from_bytes(hashlib.sha512(signature[:32] + key + message).digest(), 'little') % L
    left, right = _mul(s, BASE), _add(r, _mul(h, a))
    return (left[0] * right[2] - right[0] * left[2]) % P == 0 and (left[1] * right[2] - right[1] * left[2]) % P == 0


# --- a player's fix: settings only -----------------------------------------------------------------------------------------
# The values are the app's own (picture.js, handangle.js, titlesettings.js); sharefix.js checks the same on the console.
SCALES = (1, 0.85, 0.72, 0.5882, 0.5)
WIDTHS = (0.96, 0.94, 0.92, 0.9, 0.88, 0.86, 0.84, 0.82, 0.8, 0.75)
HANDS = (-16, -12, -8, -4, 4, 8, 12)
TITLE_FILES = {'sharpen.txt': ('0.25', '0.5', '0.75', '1'), 'fxaa.txt': ('0.5', '1', '2'), 'handangle.txt': ('4', '8', '12', '16', '20', '-4', '-8', '-12'),
               'extras.txt': ('on',), 'resolution.txt': ('2000', '1728', 'off'), 'triggerpad.txt': ('0',), 'triggers.txt': ('0',), 'headbuzz.txt': ('off',),
               'aniso.txt': ('4', '8', '16'), 'lod.txt': ('1.5', '2'), 'shadows.txt': ('3072', '4096')}
ASTRO = 'CUSA12392'   # ASTRO BOT Rescue Mission, the one game with its own extras
ASTRO_FILES = [name for name in TITLE_FILES if name not in ('sharpen.txt', 'fxaa.txt', 'handangle.txt')]
ARGS = re.compile(r'[\x20-\x7e]{1,500}')
EXE = re.compile(r'[\w .()+&\'-]+(?:/[\w .()+&\'-]+)*\.exe', re.I | re.A)
BRANCH = re.compile(r'[\w.-]{1,64}', re.A)
UEVR_KEY, UEVR_VALUE = re.compile(r'(?:VR|UI|UObjectHook)_\w{1,70}', re.A), re.compile(r'-?[\w.]{1,40}', re.A)


def fix_fields(key, fix, astro=''):
    """Whether `fix` is a set of settings the app may put on this game, and nothing else. `astro` is Astro Bot's key in the list."""
    if not isinstance(fix, dict) or not fix or set(fix) - {'args', 'exe', 'branch', 'scale', 'width', 'hands', 'title', 'uevr'}:
        return False
    number = lambda value: isinstance(value, (int, float)) and not isinstance(value, bool)
    text = lambda value, shape: isinstance(value, str) and bool(shape.fullmatch(value))
    if 'title' in fix:
        files = fix['title']
        return key.startswith('ps4:') and set(fix) == {'title'} and isinstance(files, dict) and bool(files) and all(
            name in TITLE_FILES and value in TITLE_FILES[name] and (name not in ASTRO_FILES or key == astro) for name, value in files.items())
    pairs = fix.get('uevr')
    return (not key.startswith(('ps4:', 'ps5:')) and ('args' not in fix or (text(fix['args'], ARGS) and fix['args'] == ' '.join(fix['args'].split())))
            and ('exe' not in fix or (text(fix['exe'], EXE) and '..' not in fix['exe'].split('/') and len(fix['exe']) <= 240))
            and ('branch' not in fix or text(fix['branch'], BRANCH)) and ('scale' not in fix or (number(fix['scale']) and fix['scale'] in SCALES))
            and ('width' not in fix or (number(fix['width']) and fix['width'] in WIDTHS))
            and ('hands' not in fix or (number(fix['hands']) and fix['hands'] in HANDS))
            and ('uevr' not in fix or (isinstance(pairs, dict) and 0 < len(pairs) <= 60 and all(text(k, UEVR_KEY) and text(v, UEVR_VALUE) for k, v in pairs.items()))))


def fix_words(fix):
    """A fix as lines a reviewer reads."""
    out = [f'{label}: `{fix[field]}`' for field, label in (('args', 'Launch arguments'), ('exe', 'Program'), ('branch', 'Steam version')) if field in fix]
    out += [f'Picture size: {round(fix["scale"] * 100)}%'] if 'scale' in fix else []
    out += [f'Picture width: {round(fix["width"] * 100)}%'] if 'width' in fix else []
    out += [f'Hand angle: {abs(fix["hands"])}° {"up" if fix["hands"] > 0 else "down"}'] if 'hands' in fix else []
    out += [f'{name}: {value}' for name, value in (fix.get('title') or {}).items()]
    return out + [f'UEVR {name} = {value}' for name, value in (fix.get('uevr') or {}).items()]


# --- small things ------------------------------------------------------------------------------------------------------------

def plain(text, most=1000):
    """Words from outside as Discord shows them: no mentions, no markup, no links behind other words."""
    text = re.sub(r'([\\`*_~|<>\[\]@])', r'\\\1', str(text or ''))
    return (text[:most - 1] + '…') if len(text) > most else text


def today(now=None):
    return datetime.fromtimestamp(now or time.time(), timezone.utc).strftime('%Y-%m-%d')


def digest(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, ensure_ascii=False).encode()).hexdigest()[:16]


def said(text, *, hidden=True, **more):
    return {'type': 4, 'data': {'content': text[:2000], 'allowed_mentions': {'parse': []}, **({'flags': 64} if hidden else {}), **more}}


def button(label, custom, style=2):
    return {'type': 2, 'style': style, 'label': label, 'custom_id': custom}


def link(label, url):
    return {'type': 2, 'style': 5, 'label': label, 'url': url}


def form(custom, title, name, label, about, holder='', many=False, most=200):
    return {'type': 9, 'data': {'custom_id': custom, 'title': title[:45], 'components': [
        {'type': 18, 'label': label[:45], 'description': about[:100], 'component': {'type': 4, 'custom_id': name, 'style': 2 if many else 1, 'placeholder': holder[:100], 'required': True, 'max_length': most}}]}}


def typed(components, name):
    """What was typed in a form's field, however deep Discord puts it."""
    for one in components or []:
        if one.get('custom_id') == name and 'value' in one:
            return str(one['value']).strip()
        found = typed([*(one.get('components') or []), *([one['component']] if one.get('component') else [])], name)
        if found:
            return found
    return ''


class Busy(Exception):
    """GitHub said to wait."""


class Desk:
    def __init__(self, folder, mods, fixes, art, discord=None, conf=None, github=recipes.GITHUB, raw=recipes.RAW, git='https://github.com',
                 ffmpeg='', floor=0, store=None):
        self.folder = Path(folder) / 'mods'
        self.pictures = self.folder / 'art'
        self.pictures.mkdir(parents=True, exist_ok=True)
        self.path = self.folder / 'desk.json'
        self.mods, self.fixes, self.art, self.store = mods, fixes, art, store
        self.discord, self.conf = discord, conf or {}
        self.github, self.raw, self.git, self.ffmpeg, self.floor = github.rstrip('/'), raw.rstrip('/'), git.rstrip('/'), ffmpeg, floor
        self.lock = threading.RLock()
        self.wake = threading.Event()
        self.codes, self.tries, self.tags, self.guild = {}, {}, None, None
        self.until = 0   # GitHub said to wait until then
        self.rules = None   # the buttons under #rules (gvr_rules.py), once the server has them
        try:
            self.data = json.loads(self.path.read_text())
        except (OSError, ValueError):
            self.data = {}
        for part in ('rows', 'links', 'posts'):
            self.data.setdefault(part, {})

    def save(self):
        tmp = self.path.with_suffix('.tmp')
        tmp.write_text(json.dumps(self.data, separators=(',', ':'), ensure_ascii=False))
        tmp.replace(self.path)

    @property
    def rows(self):
        return self.data['rows']

    def by_id(self, mid):
        return next((row for row in self.rows.values() if row.get('id') == mid), None)

    # --- what the app and the pages see (gvr_mods.py) --------------------------------------------------------------------

    def live(self):
        with self.lock:
            return {row['id']: {**copy.deepcopy(row['live']), **({'logs': True} if row.get('thread') else {})} for row in self.rows.values() if row.get('live') and not row.get('off')}

    def pulled(self):
        with self.lock:
            return {row['id']: {**copy.deepcopy(row['live']), 'why': row['off']} for row in self.rows.values() if row.get('live') and row.get('off')}

    def games(self):
        """The games only the mods know. A game the app has gained since then is the app's."""
        listed = self.art.entries()
        with self.lock:
            found = {row['game']['k']: row['game'] for row in self.rows.values() if row.get('live') and row.get('game') and not row.get('off')}
        return [game for key, game in found.items() if key not in listed]

    # --- sending one in --------------------------------------------------------------------------------------------------

    def submit(self, text, who='', answer=None, now=None):
        """Puts a repository in line to be checked: (its row, '') or (None, why not). `who` is the Discord account that sent it."""
        m = REPO.fullmatch(str(text or '').strip())
        if not m or m.group(2) in ('.', '..'):
            return None, 'That isn’t a GitHub repository. It looks like https://github.com/you/your-mod'
        repo = f'{m.group(1)}/{m.group(2)}'
        with self.lock:
            if sum(bool(one.get('queued')) for one in self.rows.values()) >= 200:
                return None, 'A lot of mods are waiting to be checked. Try again in an hour'
            row = self.rows.setdefault(repo.lower(), {'repo': repo, 'state': 'new', 'rev': 0, 'added': int(now or time.time())})
            row['queued'] = now or time.time()
            if who:
                row['sender'] = who
            if answer:
                row['answer'] = answer
            self.save()
        self.wake.set()
        return row, ''

    def status(self, text):
        """Where a repository stands, for the page that sent it."""
        m = REPO.fullmatch(str(text or '').strip())
        with self.lock:
            row = self.rows.get(f'{m.group(1)}/{m.group(2)}'.lower()) if m else None
            if not row:
                return {'ok': True, 'state': 'unknown'}
            out = {'ok': True, 'state': 'checking' if row.get('queued') else row['state'], 'repo': row['repo'], 'problems': row.get('problems') or [],
                   'name': (row.get('entry') or row.get('live') or {}).get('name', ''), 'said': row.get('said', '') if row['state'] in ('asked', 'declined', 'pulled') else '',
                   'busy': bool(row.get('queued')) and time.time() < self.until}
            if row.get('starter'):
                out.update(starter=row['starter'], create=row.get('create', ''))
            if row.get('live') and not row.get('off'):
                out['page'] = f'{SITE}/gvr/mods/{row["id"]}'
        return out

    # --- checking --------------------------------------------------------------------------------------------------------

    def refs(self, repo):
        """(newest commit, main branch, a mark that changes with its commits and tags), or None when there's no such public
        repository. Git's own way of asking, which doesn't count against GitHub's API."""
        req = urllib.request.Request(f'{self.git}/{repo}.git/info/refs?service=git-upload-pack', headers={'User-Agent': 'gvr-mods'})
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                text = r.read(4 * 1024 * 1024).decode('utf-8', 'replace')
        except urllib.error.HTTPError as error:
            if error.code in (401, 403, 404):
                return None
            raise
        m = re.search(r'([0-9a-f]{40}) HEAD\0([^\n]*)', text)
        if not m:
            return None
        branch = re.search(r'symref=HEAD:refs/heads/(\S+)', m.group(2))
        tags = re.findall(r'([0-9a-f]{40}) (refs/tags/[^\n^]+)\n', text)
        return m.group(1), branch.group(1) if branch else 'main', digest([m.group(1), tags])

    def api(self, path):
        if time.time() < self.until:
            raise Busy()
        req = urllib.request.Request(f'{self.github}{path}', headers={'Accept': 'application/vnd.github+json', 'User-Agent': 'gvr-mods'})
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                return json.loads(r.read(16 * 1024 * 1024))
        except urllib.error.HTTPError as error:
            if error.code in (403, 429):
                self.until = max(time.time() + 600, float(error.headers.get('X-RateLimit-Reset') or 0))
                raise Busy() from None
            if error.code == 404:
                return None
            raise

    def check(self, row, now=None):
        """Reads the repository and its newest release, and moves the row along. Raises when GitHub doesn't answer: tried again."""
        now = now or time.time()
        repo, found = row['repo'], self.refs(row['repo'])
        if not found:
            return self.missing(row, now, 'Its repository isn’t there any more.') or self.wrong(row, ['There’s no public repository there. If it’s private, make it public first'], now)
        commit, branch, mark = found
        row.update(commit=commit, mark=mark, looked=now)
        releases = {}

        def releases_of(name):
            if name not in releases:
                releases[name] = self.api(f'/repos/{name}/releases?per_page=100') or []
            return releases[name]
        req = urllib.request.Request(f'{self.raw}/{repo}/{commit}/ghostvr.json', headers={'User-Agent': 'gvr-mods'})
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                text = r.read(64 * 1024 + 1)
        except urllib.error.HTTPError as error:
            if error.code != 404:
                raise
            text = None
        if text is None:
            if self.missing(row, now, 'Its maker took it off the list.'):   # a maker may take the file out again
                return 'missing'
            start = self.claim(repo) or recipes.starter(repo, releases_of(repo))
            row['starter'] = recipes.pretty(start)
            row['create'] = f'https://github.com/{repo}/new/{urllib.parse.quote(branch)}?' + urllib.parse.urlencode({'filename': 'ghostvr.json', 'value': row['starter']})
            return self.wrong(row, ['There’s no `ghostvr.json` in the repository yet. Here’s one to begin with'], now)
        row.pop('starter', None), row.pop('create', None), row.pop('gone', None)
        try:
            raw = json.loads(text) if len(text) <= 64 * 1024 else None
        except ValueError as error:
            return self.wrong(row, [f'`ghostvr.json` isn’t right JSON: {error}'], now)
        if raw is None:
            return self.wrong(row, ['`ghostvr.json` is over 64 KB'], now)
        mod, bad = recipes.read_manifest(raw, repo, recipes.Look(self.art.entries(), self.art.titles))
        if mod:
            bad = self.taken(mod, repo)
        if not bad:
            _, bad = recipes.pick_files(mod, releases_of)
        if bad:
            return self.wrong(row, bad, now)
        never, notes, console = recipes.check_files(mod)
        if never:
            return self.wrong(row, never, now)
        entry, bad = recipes.finish(mod)
        if bad:
            return self.wrong(row, bad, now)
        pictures, notes = self.paint(mod, repo, commit, notes)
        entry.update(pictures, repo=repo, maker=recipes.slug(repo.split('/')[0]))
        if not row.get('about'):   # asked once
            about = self.api(f'/repos/{repo}') or {}
            row['about'] = {'fork': (about.get('parent') or {}).get('full_name', ''), 'made': (about.get('created_at') or '')[:10]}
        notes += [f'a fork of {row["about"]["fork"]}: is this its maker?'] if row['about'].get('fork') else []
        notes += [] if entry['license'] else ['names no licence']
        files = [{'name': one['found']['name'], 'repo': one['repo'], 'tag': one['tag'], 'sha256': one['sha256'], 'size': one['found']['size']} for one in mod['files']]
        return self.sort(row, mod, entry, files, notes, console, now)

    def missing(self, row, now, why):
        """A live mod whose repository or ghostvr.json is gone: a day later it goes off the list."""
        if not row.get('live') or row.get('off'):
            return False
        row.setdefault('gone', now)
        if now - row['gone'] > 24 * 3600:
            self.pull(row, why, '', now)
            row.pop('gone')
        return True

    def taken(self, mod, repo):
        """An id belongs to one project: the one that has it here, or the app's own recipe for it."""
        if mod['id'] in ('by', 'art', 'submit') or mod['id'].startswith('fix-'):
            return [f'`id`: “{mod["id"]}” is kept for the site itself. Pick another']
        with self.lock:
            other = self.by_id(mod['id'])
        if other and other.get('repo', '').lower() != repo.lower():
            return [f'`id`: “{mod["id"]}” belongs to another mod. Pick another']
        own = next((one for one in self.mods.own() if one['id'] == mod['id']), None)
        if own and own['repo'].lower() != repo.lower():
            return [f'`id`: “{mod["id"]}” is the app’s own name for {own["name"]} by {own["by"]}. Pick another']
        return []

    def claim(self, repo):
        """A ghostvr.json for a mod the app already installs from this repository, so its maker can take the entry over as it is."""
        own = next((one for one in self.mods.own() if one['repo'].lower() == repo.lower()), None)
        return recipes.manifest_of(own, repo) if own else None

    def sort(self, row, mod, entry, files, notes, console, now):
        """A mod that passed: the same as before, live by itself, or a new card."""
        with self.lock:
            sig = digest([{k: v for k, v in entry.items() if k not in ('updated', 'added')}, files])
            named = mod['discord'].lower()
            row.update(id=mod['id'], named=named, problems=[], tag=entry['tag'])
            if sig == row.get('live_sig') and not row.get('off'):
                row.update(state='live', next=None, sig=sig, entry=row['live'], files=files)
                return 'same'
            if sig in row.get('no', []):
                row['state'] = 'pulled' if row.get('off') else 'live' if row.get('live') else 'declined'
                return 'declined'
            if sig == row.get('sig') and row['state'] in ('review', 'asked'):
                return row['state']
            row.update(sig=sig, next=entry, entry=entry, files=files, notes=notes, console=console, rev=row['rev'] + 1, flags=[], words=mod.get('notes', ''))
            if mod.get('game'):
                row['game'] = mod['game']
            old, before = row.get('live'), {(one['repo'], one['tag'], one['name']): one['sha256'] for one in row.get('live_files') or []}
            if not old or row.get('off'):
                self.tell(row, f'**{plain(entry["name"])}** passed every check, and a reviewer looks at it next. This thread is yours: questions and answers about it come here.')
                self.turn(row, 'review', now)
                return 'review'
            swapped = [one['name'] for one in files if before.get((one['repo'], one['tag'], one['name']), one['sha256']) != one['sha256']]
            if swapped:
                row['flags'].append(f'{", ".join(swapped)} changed under the same release tag')
            if shape(entry) != shape(old):
                row['flags'].append('it installs in another way than before')
            if console and not row.get('trusted'):
                row['flags'].append('an update with code that runs on the console')
            if not row['flags']:
                self.publish(row, '', now)
                return 'live'
            self.turn(row, 'review', now)
            return 'review'

    def wrong(self, row, problems, now):
        """What the maker has to put right. A mod that's live stays as it was."""
        with self.lock:
            new = problems != row.get('problems')
            row['problems'] = problems
            if row.get('off'):
                row['state'] = 'pulled'
            elif row.get('live'):
                row['state'] = 'live'
                if new:
                    self.tell(row, 'Your newest version isn’t in the app yet. What’s there still works. To put right:\n' + lines(problems))
            else:
                row['state'] = 'problems'
        return 'problems'

    def turn(self, row, state, now):
        row.update(state=state, since=now, reminded=now)

    def publish(self, row, who, now):
        """The version that was checked goes to every player."""
        first = not row.get('live')
        entry = row['next']
        entry['added'] = (row.get('live') or {}).get('added') or today(now)
        row.update(live=entry, live_sig=row['sig'], live_files=row['files'], next=None, who=who or row.get('who', ''), said='', off='')
        self.turn(row, 'live', now)
        page = f'{SITE}/gvr/mods/{row["id"]}'
        if first:
            self.tell(row, f'**{plain(entry["name"])}** is in Ghost VR. Players find it under Mods, with your name on it: {page}\n'
                           'Publish a release as usual and it goes out to them. A new tag is noticed within about 10 minutes.')
        elif who:
            self.tell(row, f'**{plain(entry["name"])} {plain(entry["tag"])}** is out to every player.')
        self.mods.changed += 1

    def pull(self, row, why, who, now=None):
        with self.lock:
            row.update(said=why, off=why, who=who)
            self.turn(row, 'pulled', now or time.time())
            self.tell(row, f'**{plain(row["live"]["name"])}** is off the list: {plain(why)}')
            self.mods.changed += 1

    def tell(self, row, text):
        if row['repo']:   # a shared fix has no thread
            row.setdefault('tell', []).append(text)

    # --- pictures --------------------------------------------------------------------------------------------------------

    def paint(self, mod, repo, commit, notes):
        """The maker's pictures, made small and kept here: ({banner, card, shots}, notes). One that can't be used is left out and said."""
        out, notes = {'banner': '', 'card': '', 'shots': []}, list(notes)
        want = [('banner', mod['pictures']['banner']), ('card', mod['pictures']['card']), *(('shot', path) for path in mod['pictures']['shots'])]
        for kind, path in want:
            if not path:
                continue
            url, why = self.picture(kind, f'{self.raw}/{repo}/{commit}/{urllib.parse.quote(path)}')
            if why:
                notes.append(f'{path}: {why}')
            elif kind == 'shot':
                out['shots'].append(url)
            else:
                out[kind] = url
        return out, notes

    def picture(self, kind, url):
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'gvr-mods'}), timeout=60) as r:
                data = r.read(PICTURE_MAX + 1)
        except urllib.error.HTTPError as error:
            if error.code == 404:
                return '', 'it isn’t in the repository'
            raise
        if len(data) > PICTURE_MAX:
            return '', 'it’s over 8 MB'
        pipe = 'png_pipe' if data[:8] == b'\x89PNG\r\n\x1a\n' else 'jpeg_pipe' if data[:3] == b'\xff\xd8\xff' else 'webp_pipe' if data[:4] == b'RIFF' and data[8:12] == b'WEBP' else ''
        if not pipe:
            return '', 'it isn’t a JPEG, PNG or WebP'
        if not self.ffmpeg:
            return '', 'the server can’t make pictures small right now'
        name = f'{hashlib.sha256(kind.encode() + data).hexdigest()[:24]}.jpg'
        target = self.pictures / name
        if not target.exists():
            used = sum(one.stat().st_size for one in self.pictures.iterdir())
            if used > ART_BUDGET or shutil.disk_usage(self.pictures).free < self.floor:
                return '', 'the server has no room for pictures right now'
            w, h = SIZES[kind]
            with tempfile.TemporaryDirectory(dir=self.folder) as tmp:
                (Path(tmp) / 'in').write_bytes(data)
                try:
                    made = subprocess.run([self.ffmpeg, '-nostdin', '-v', 'error', '-max_pixels', '50000000', '-f', pipe, '-i', f'{tmp}/in', '-frames:v', '1',
                                           '-vf', f'scale={w}:{h}:force_original_aspect_ratio=increase,crop={w}:{h}', '-q:v', '4', '-map_metadata', '-1', f'{tmp}/out.jpg'], capture_output=True, timeout=60)
                except subprocess.TimeoutExpired:
                    return '', 'it can’t be read'
                if made.returncode or not (Path(tmp) / 'out.jpg').exists():
                    return '', 'it can’t be read'
                (Path(tmp) / 'out.jpg').replace(target)
        return f'{SITE}/gvr/mods/art/{name}', ''

    def tidy(self):
        """Pictures no mod uses any more go, a day after they were made."""
        with self.lock:   # repositories someone typed that never became a mod
            for key, row in list(self.rows.items()):
                if row['state'] in ('new', 'problems') and not row.get('live') and not row.get('thread') and not row.get('queued') and row.get('looked', row['added']) < time.time() - 30 * 86400:
                    self.rows.pop(key)
            self.save()
            text = json.dumps([[row.get('live'), row.get('next')] for row in self.rows.values()])
        for one in self.pictures.iterdir():
            if one.name not in text and one.stat().st_mtime < time.time() - 86400:
                one.unlink()

    # --- a player's fix, and whose console it is ---------------------------------------------------------------------------

    def link_code(self, console):
        """A short code the player types on Discord."""
        now = time.time()
        with self.lock:
            self.codes = {code: one for code, one in self.codes.items() if one[1] > now and one[0] != console}
            if len(self.codes) > 5000:
                return None
            code = ''.join(secrets.choice(ALPHABET) for _ in range(6))
            self.codes[code] = (console, now + CODE_LIFE)
        return code

    def linked(self, console):
        with self.lock:
            return (self.data['links'].get(console) or {}).get('name', '')

    def unlink(self, console):
        with self.lock:
            self.data['links'].pop(console, None)
            self.save()

    def link_up(self, code, user):
        """Someone typed a code on Discord: what they're told."""
        now, who = time.time(), user['id']
        with self.lock:
            tries = [t for t in self.tries.get(who, []) if t > now - 3600]
            self.tries[who] = [*tries, now]
            if len(tries) >= 10:
                return 'That’s a lot of codes. Try again in an hour.'
            console, until = self.codes.get(re.sub(r'[\s-]', '', code).upper(), ('', 0))
            if until < now:
                return 'That code isn’t right, or it ran out. Ghost VR shows a new one under Settings, Link Discord.'
            self.codes = {c: one for c, one in self.codes.items() if one[0] != console}
            self.data['links'][console] = {'id': who, 'name': recipes.line(user.get('global_name') or user.get('username'), 48), 'at': int(now)}
            self.save()
        return 'Your PS5 is linked. Fixes you share from it now have your name on them.'

    def share(self, key, console, fix, words, app='', fw='', now=None):
        """A player's fix for a game: (its id, '') or ('', why not)."""
        now = now or time.time()
        listed = self.art.entries()
        if key not in listed:
            return '', 'unknown game'
        if not fix_fields(key, fix, self.art.titles.get(ASTRO)):
            return '', 'that isn’t a fix Ghost VR can share'
        with self.lock:
            sig = digest([key, fix])
            for row in self.rows.values():
                if row.get('fix_sig') == sig and row['state'] in ('review', 'live'):
                    return '', 'Someone already shared this fix.' if row['state'] == 'live' else 'This fix is already waiting for a check.'
            if sum(row.get('console_hash') == console and row['state'] == 'review' for row in self.rows.values()) >= 5:
                return '', 'You have five fixes waiting already. They come first.'
            n = 1 + sum(row.get('fix_key') == key for row in self.rows.values())
            mid = f'fix-{recipes.slug(key)}-{n}'
            person = self.data['links'].get(console) or {}
            by = person.get('name') or 'A player'
            entry = {'name': f'Fix for {listed[key][0]}'[:60], 'by': by, 'kind': 'settings', 'games': [key], 'summary': recipes.line(words, 140), 'install': fix, 'links': {}, 'license': '',
                     'credits': [], 'firmware': [], 'versions': [], 'tag': '', 'updated': today(now), 'banner': '', 'card': '', 'shots': [], 'maker': recipes.slug(by) if person else 'a-player'}
            row = {'repo': '', 'id': mid, 'fix_key': key, 'fix_sig': sig, 'console_hash': console, 'by': person.get('id', ''), 'rev': 1, 'sig': sig, 'next': entry, 'entry': entry, 'files': [],
                   'notes': [f'from Ghost VR {app or "?"}{f", firmware {fw}" if fw else ""}'], 'console': False, 'flags': [], 'problems': [], 'added': int(now), 'state': 'review'}
            self.turn(row, 'review', now)
            self.rows[f'fix:{mid}'] = row
            self.save()
        self.wake.set()
        return mid, ''

    def unshare(self, mid, console):
        """The player takes their own fix back: one still waiting goes, a live one comes off the list. False when it isn't theirs."""
        with self.lock:
            row = self.rows.get(f'fix:{mid}')
            if not row or row['console_hash'] != console or row['state'] not in ('review', 'live'):
                return False
        why = 'The player who shared it took it back.'
        if row.get('live'):
            self.pull(row, why, '')
        with self.lock:
            if not row.get('live'):
                row.update(said=why, next=None)
                self.turn(row, 'declined', time.time())
            row['theirs'] = True   # theirs to put back, by sharing it again
            self.save()
        self.wake.set()
        return True

    def fix_state(self, mid, console):
        """What became of a fix, for the console that sent it: (state, why not). None when it isn't theirs."""
        with self.lock:
            row = self.rows.get(f'fix:{mid}')
            if not row or row['console_hash'] != console:
                return None
            return row['state'], row.get('said', '') if row['state'] in ('declined', 'pulled') else ''

    def confirmed(self):
        """A shared fix that other players say works earns its maker the role, and the owner is asked to make it the app's own."""
        if not self.store:
            return
        presses = self.store.mod_works()
        for row in list(self.rows.values()):
            if row.get('fix_sig') and row['state'] == 'live' and not row.get('proved'):
                n = len(set(presses.get(row['id'], [])) - {row['console_hash']})
                if n >= CONFIRMS:
                    with self.lock:
                        row['proved'] = n
                        self.save()

    # --- Discord's side: what people press -----------------------------------------------------------------------------------

    def interaction(self, headers, body):
        """Answers Discord: (HTTP code, JSON)."""
        signature, stamp = headers.get('X-Signature-Ed25519') or '', headers.get('X-Signature-Timestamp') or ''
        if not re.fullmatch(r'\d{9,11}', stamp, re.A) or abs(time.time() - int(stamp)) > 600:   # an old one sent again
            return 401, {'error': 'bad signature'}
        if not self.conf.get('key') or not verify(self.conf['key'], signature, stamp.encode() + body):
            return 401, {'error': 'bad signature'}
        try:
            event = json.loads(body)
            if event['type'] == 1:
                return 200, {'type': 1}
            if str(event.get('guild_id')) != str(self.conf.get('guild')):
                return 200, said('This only works in theghostonline’s server.')
            member = event.get('member') or {}
            return 200, self.pressed(event, member['user'], {str(one) for one in member.get('roles') or []}) or said('That isn’t something I know.')
        except (KeyError, TypeError, ValueError) as error:
            print(f'desk: an interaction I can’t read: {error!r}', flush=True)
            return 200, said('Something went wrong here. Try again in a minute.')

    def pressed(self, event, user, roles):
        data, kind = event.get('data') or {}, event['type']
        if kind == 2 and data.get('name') == 'link':
            return said(self.link_up(str((data.get('options') or [{}])[0].get('value', '')), user))
        what, _, rest = str(data.get('custom_id', '')).partition(':')
        if what == 'mod':
            return self.maker_pressed(kind, rest, data, event, user, roles)
        if what == 'mv':
            return self.staff_pressed(kind, rest, data, user, roles)
        if what == 'rules' and self.rules:
            return self.rules.pressed(kind, rest, data, event, user)
        return None

    def maker_pressed(self, kind, rest, data, event, user, roles):
        do, _, mid = rest.partition(':')
        if do == 'add':
            if kind == 3:
                return form('mod:add', 'Add a mod', 'repo', 'Your GitHub repository', 'It needs a ghostvr.json and a release. No file yet? I’ll write you one to begin with.', 'https://github.com/you/your-mod')
            row, why = self.submit(typed(data.get('components'), 'repo'), user['id'], {'token': event['token'], 'app': event['application_id'], 'until': time.time() + 840})
            return said(why) if why else {'type': 5, 'data': {'flags': 64}}
        if do == 'link':
            if kind == 3:
                return form('mod:link', 'Link my PS5', 'code', 'The code on your TV', 'Ghost VR shows it under Settings, Link Discord.', 'ABC234', most=12)
            return said(self.link_up(typed(data.get('components'), 'code'), user))
        row = self.by_id(mid)
        if not row or (user['id'] != row.get('by') and not self.staff(user, roles)):
            return said('Only the mod’s maker can do that.')
        if do == 'check':
            with self.lock:
                if row['state'] == 'asked':   # they answered in the thread: the reviewer gets it back
                    self.turn(row, 'review', time.time())
                    row['rev'] += 1
                    row['notes'] = [*row.get('notes', []), 'its maker answered in their thread']
                row.update(queued=time.time(), answer={'token': event['token'], 'app': event['application_id'], 'until': time.time() + 840})
                self.save()
            self.wake.set()
            return {'type': 5, 'data': {'flags': 64}}
        if do == 'off':
            if kind == 3:
                return form(f'mod:off:{mid}', 'Take it off the list', 'why', 'Why?', 'Players who have it see this. They keep it until they remove it.', 'I’m rewriting it', most=200)
            if not row.get('live') or row.get('off'):
                return said('It isn’t on the list.')
            self.pull(row, typed(data.get('components'), 'why') or 'Its maker took it off the list.', user['id'])
            self.keep()
            return said('It’s off the list. Press Check again when you want it back, and a reviewer looks at it once more.')
        return None

    def keep(self):
        with self.lock:
            self.save()
        self.wake.set()

    def staff(self, user, roles):
        mine = self.conf.get('roles') or {}
        return user['id'] == self.conf.get('owner') or bool(roles & {str(mine.get('Mod')), str(mine.get('Reviewer'))} - {'None'})

    def staff_pressed(self, kind, rest, data, user, roles):
        do, mid, rev = rest.split(':')
        row, owner = self.by_id(mid), user['id'] == self.conf.get('owner')
        if not self.staff(user, roles):
            return said('Only reviewers can do that.')
        if not row or str(row['rev']) != rev:
            return said('This card is of an older version. The newest one is further down.')
        if do in ('ok', 'back') and not owner:
            if row.get('console'):
                return said('Its files run on the console itself, so only theghostonline can approve it. Ask and Decline work.')
            if user['id'] in (row.get('by'), row.get('sender')):
                return said('This is your own mod. Another reviewer has to approve it.')
        if do == 'trust' and not owner:
            return said('Only theghostonline can trust a maker’s payload updates.')
        fits = {'ok': ('review', 'asked'), 'ask': ('review',), 'no': ('review', 'asked'), 'pull': ('live', 'review', 'asked'), 'back': ('pulled',), 'trust': ('live', 'review')}
        if row['state'] not in fits.get(do, ()) or (do == 'pull' and (not row.get('live') or row.get('off'))):
            return said(f'Someone was first: {STAFF_SAYS.get(row["state"], row["state"]).lower()}.')
        if kind == 3 and do in ('ask', 'no', 'pull'):
            title, label, about = {'ask': ('Ask the maker', 'What do you want to know?', 'It goes to their thread. They can answer there.'),
                                   'no': ('Decline', 'Why?', 'The maker reads this. Say what would change your mind.'),
                                   'pull': ('Take it off the list', 'Why?', 'Every player who has it sees this, and so does the maker.')}[do]
            return form(f'mv:{rest}', title, 'why', label, about, many=True, most=600 if do != 'pull' else 200)
        words, now, name = recipes.line(typed(data.get('components'), 'why'), 600), time.time(), recipes.line(user.get('global_name') or user.get('username'), 48)
        if do in ('ask', 'no', 'pull') and not words:
            return said('Say why, so its maker can do something with it.')
        with self.lock:
            if do == 'ok':
                self.publish(row, name, now)
            elif do == 'trust':
                row['trusted'] = not row.get('trusted')
            elif do == 'ask':
                row.update(said=words, who=name)
                self.turn(row, 'asked', now)
                self.tell(row, f'A question about **{plain(row["entry"]["name"])}** from {plain(name)}: {plain(words, 700)}\nAnswer here, then press Check again.')
            elif do == 'no':
                row.setdefault('no', []).append(row['sig'])
                row.update(said=words, who=name, next=None)
                self.turn(row, 'pulled' if row.get('off') else 'live' if row.get('live') else 'declined', now)
                self.tell(row, f'**{plain(row["entry"]["name"])} {plain(row["entry"]["tag"])}** wasn’t taken: {plain(words, 700)}'
                               + ('\nThe version before it stays in the app.' if row.get('live') and not row.get('off') else '\nChange it and press Check again, and it gets another look.'))
            elif do == 'pull':
                self.pull(row, words, name, now)
            elif do == 'back':
                row.update(said='', off='', who=name)
                self.turn(row, 'live', now)
                self.mods.changed += 1
            self.save()
            self.wake.set()
            body = self.card(row)
            row['card'] = {**(row.get('card') or {}), 'look': digest(body)}
        return {'type': 7, 'data': body}

    # --- Discord's side: what's written there ----------------------------------------------------------------------------------

    def card(self, row):
        """A mod's card in #mod-review."""
        entry, state, mid, rev = row['entry'], row['state'], row['id'], row['rev']
        there = bool(row.get('live')) and not row.get('off')
        if state == 'live' and row.get('sig') != row.get('live_sig'):   # the version on this card isn't the one that's live
            state = 'problems' if row.get('problems') else 'declined'
        listed = self.art.entries()
        games = ', '.join((listed.get(key) or [(row.get('game') or {}).get('n', key)])[0] for key in entry['games'])
        facts = [('Game', games), ('Kind', {'payload': 'PS5 payload', 'ps5files': 'PS5 game files', 'ps4files': 'PS4 file set', 'pcfiles': 'PC VR mod', 'uevr': 'UEVR profile', 'settings': 'Settings only'}[entry['kind']]),
                 ('Version', entry['tag']), ('Firmware', ', '.join(entry['firmware'])), ('Licence', entry['license'])]
        body = [plain(entry['summary'], 300)] if entry['summary'] else []
        body += fix_words(entry['install']) if entry['kind'] == 'settings' else []
        body += [f'`{one["name"]}` {size(one["size"])}' + (f' from {plain(one["repo"])}' if one['repo'].lower() != row['repo'].lower() else '') for one in row.get('files') or []]
        if entry['kind'] in ('pcfiles', 'uevr'):
            told = entry['install']
            body += [f'{label}: `{told[field]}`' for field, label in (('exe', 'Program'), ('args', 'Arguments'), ('overrides', 'DLLs')) if told.get(field)]
        body += ['', '**Look at**', *(f'- {plain(one, 300)}' for one in [*row.get('flags', []), *row.get('notes', [])])] if row.get('flags') or row.get('notes') else []
        if row.get('console') and state in ('review', 'asked'):
            body += ['', f'Its files run on the console itself: only <@{self.conf.get("owner")}> can approve it.']
        if row.get('proved'):
            body += ['', f'**{row["proved"]} other players say it works.** It could become the app’s own setting for this game.']
        body += ['', *(f'- {plain(one, 300)}' for one in row['problems'])] if state == 'problems' else []
        if row.get('said') and state in ('asked', 'declined', 'pulled'):
            body += ['', f'> {plain(row["said"], 600)}']
        who = f' by {plain(row["who"])}' if row.get('who') and state not in ('review', 'problems') else ''
        top = f'**{STAFF_SAYS[state]}**{who if state != "asked" else f", asked{who}"}' + (' (a new version; the one before it is live)' if state in ('review', 'asked') and there else ' (the one before it is live)' if state in ('declined', 'problems') and there else '')
        rows = []
        tag = f'{mid}:{rev}'
        if state in ('review', 'asked'):
            rows = [button('Approve', f'mv:ok:{tag}', 3), *([button('Ask', f'mv:ask:{tag}')] if state == 'review' and entry['kind'] != 'settings' else []), button('Decline', f'mv:no:{tag}', 4)]
        elif there:
            rows = [button('Take it off', f'mv:pull:{tag}', 4)]
        elif state == 'pulled' and not row.get('theirs'):
            rows = [button('Put it back', f'mv:back:{tag}')]
        if row.get('console') and state in ('review', 'live'):
            rows.append(button('Stop trusting updates' if row.get('trusted') else 'Trust its updates', f'mv:trust:{tag}'))
        if row['repo']:
            rows.append(link('Repository', f'https://github.com/{row["repo"]}'))
        embed = {'title': plain(f'{entry["name"]} by {entry["by"]}', 250), 'description': '\n'.join(body)[:4000], 'color': {'review': 0xF5B82E, 'asked': 0x3D7DFF, 'live': 0x2BD46B}.get(state, 0x8A879B),
                 'fields': [{'name': name, 'value': plain(value, 1000), 'inline': True} for name, value in facts if value]}
        if entry.get('banner'):
            embed['image'] = {'url': entry['banner']}
        return {'content': top, 'embeds': [embed], 'components': [{'type': 1, 'components': rows[:5]}], 'allowed_mentions': {'parse': []}}

    def post_body(self, mod):
        """A mod's post in #vr-mods, from its entry in the list (gvr_mods.py all())."""
        names = {'source': 'Source', 'discord': 'Their Discord', 'telegram': 'Telegram', 'vk': 'VK', 'youtube': 'YouTube', 'donate': 'Support them', 'page': 'Web page'}
        text = [f'**{plain(mod["name"])}** by **{plain(mod["by"])}**', plain(mod['summary'], 300), '',
                f'For {plain(mod["game"])}' + (f', version {plain(", ".join(mod["versions"]))}' if mod.get('versions') else '') + (f', firmware {plain(", ".join(mod["firmware"]))}' if mod.get('firmware') else ''),
                f'Install it in Ghost VR: Mods, then {plain(mod["name"])}.']
        rows = [link('Its page', f'{SITE}/gvr/mods/{mod["id"]}'), *(link(label, mod['links'][name]) for name, label in names.items() if mod['links'].get(name))]
        picture = self.mods.picture(mod, 1280)[0]
        return {'content': '\n'.join(line for line in text if line is not None)[:2000], 'embeds': [{'image': {'url': picture}, 'color': 0x8466FF}] if picture else [],
                'components': [{'type': 1, 'components': rows[:5]}], 'allowed_mentions': {'parse': []}}

    def call(self, method, path, body=None):
        return self.discord.call(method, path, body)

    def gone(self, method, path, body=None):
        """A call about something that may have been deleted on Discord: False then."""
        try:
            self.call(method, path, body)
            return True
        except Exception as error:
            if getattr(error, 'code', 0) == 404:
                return False
            raise

    def who_is(self, row, now):
        """The maker's Discord account: the one that sent the mod in when ghostvr.json names it, else the one it names."""
        if row.get('by') or not row.get('named') or row.get('sought', 0) > now - 86400:
            return row.get('by', '')
        guild, named = self.conf['guild'], row['named']
        found = None
        if row.get('sender'):
            try:
                user = self.call('GET', f'/guilds/{guild}/members/{row["sender"]}')['user']
                found = user['id'] if user['username'].lower() == named else None
            except Exception as error:
                if getattr(error, 'code', 0) != 404:
                    raise
        if not found:
            people = self.call('GET', f'/guilds/{guild}/members/search?limit=10&query={urllib.parse.quote(named)}') or []
            found = next((one['user']['id'] for one in people if one['user']['username'].lower() == named), '')
        row.update(by=found, sought=now)
        return found

    def write(self, row, now):
        """Brings Discord in line with one mod. Each thing is saved once it's there."""
        channels, roles, state = self.conf['channels'], self.conf.get('roles') or {}, row['state']
        if row.get('entry') and channels.get('mod-review') and (state in ('review', 'asked') or row.get('card')):
            body, old = self.card(row), row.get('card') or {}
            path = f'/channels/{channels["mod-review"]}/messages'
            if not old.get('msg') or (old.get('rev') != row['rev'] and state == 'review'):
                msg = self.call('POST', path, body)['id']
                with self.lock:
                    row['card'] = {'msg': msg, 'rev': row['rev'], 'look': digest(body)}
                    self.save()
                if old.get('msg'):
                    self.gone('PATCH', f'{path}/{old["msg"]}', {'content': 'An older version of this mod. The newest card is further down.', 'components': []})
            elif old.get('look') != digest(body):
                there = self.gone('PATCH', f'{path}/{old["msg"]}', body)
                with self.lock:
                    row['card'] = {**old, 'look': digest(body)} if there else {}
                    self.save()
            if state == 'review' and now - row.get('reminded', now) > REMIND:
                days = int((now - row['since']) // 86400)
                who = f'<@{self.conf["owner"]}>' if row.get('console') else f'<@&{roles["Reviewer"]}>'
                self.call('POST', path, {'content': f'{who} {plain(row["entry"]["name"])} has waited {days} day{"" if days == 1 else "s"} for a check.', 'message_reference': {'message_id': row['card']['msg'], 'fail_if_not_exists': False},
                                         'allowed_mentions': {'users': [self.conf['owner']], 'roles': [roles['Reviewer']] if roles.get('Reviewer') else []}})
                with self.lock:
                    row['reminded'] = now
                    self.save()
        if (row.get('named') or row.get('by')) and (row.get('live') or row.get('tell')):
            self.who_is(row, now)
        if row.get('tell') and row.get('by') and channels.get('make-mods') and row['repo']:
            if not row.get('thread'):
                thread = self.call('POST', f'/channels/{channels["make-mods"]}/threads', {'name': row['entry']['name'][:90], 'type': 12, 'invitable': False, 'auto_archive_duration': 10080})['id']
                with self.lock:
                    row['thread'] = thread
                    self.save()
                self.mods.changed += 1   # its maker can be sent logs from now on
            while row['tell']:
                there = self.gone('POST', f'/channels/{row["thread"]}/messages', {'content': f'<@{row["by"]}> {row["tell"][0]}'[:2000], 'allowed_mentions': {'users': [row['by']]},
                                  'components': [{'type': 1, 'components': [button('Check again', f'mod:check:{row["id"]}'), *([button('Take it off the list', f'mod:off:{row["id"]}')] if row.get('live') and not row.get('off') else [])]}]})
                with self.lock:
                    if there:
                        row['tell'].pop(0)
                    else:   # the thread was deleted: a new one on the next pass
                        row.pop('thread')
                    self.save()
                if not there:
                    break
        if row.get('live') and not row.get('off') and row.get('by'):
            wanted = ['VR Creator', 'Ghost VR'] if row['repo'] else ['VR Fixer'] if row.get('proved') else []
            for name in wanted:
                if roles.get(name) and name not in row.get('roles', []):
                    self.gone('PUT', f'/guilds/{self.conf["guild"]}/members/{row["by"]}/roles/{roles[name]}')
                    with self.lock:
                        row.setdefault('roles', []).append(name)
                        self.save()

    def posts(self, now):
        """#vr-mods: one post for every mod that isn't just a profile or a setting. One new post a pass."""
        forum = self.conf['channels'].get('vr-mods')
        if not forum:
            return
        posts, new = self.data['posts'], 0
        mods = {mod['id']: mod for mod in self.mods.all() if not mod.get('own') or mod['kind'] != 'uevr'}
        for mid, mod in mods.items():
            if mod['kind'] == 'settings':
                continue
            body, old = self.post_body(mod), posts.get(mid) or {}
            if not old.get('thread') or old.get('closed'):
                if new:
                    continue
                if self.tags is None:
                    self.tags = {tag['name']: tag['id'] for tag in self.call('GET', f'/channels/{forum}').get('available_tags') or []}
                kind = {'payload': 'PS5', 'app': 'PS5', 'ps5files': 'PS5', 'ps4files': 'PS4 PS VR', 'pcfiles': 'PC VR', 'uevr': 'UEVR'}[mod['kind']]
                ping = (self.conf.get('roles') or {}).get('VR Releases') if not mod.get('own') else None
                first = {**body, 'content': f'{body["content"]}\n<@&{ping}>', 'allowed_mentions': {'roles': [ping]}} if ping else body
                thread = self.call('POST', f'/channels/{forum}/threads', {'name': f'{mod["name"]} · {mod["game"]}'[:100], 'auto_archive_duration': 10080,
                                                                          'applied_tags': [self.tags[kind]] if kind in self.tags else [], 'message': first})['id']
                posts[mid], new = {'thread': thread, 'look': digest(body), 'tag': mod['tag']}, 1
            else:
                if old['look'] != digest(body):
                    if not self.gone('PATCH', f'/channels/{old["thread"]}/messages/{old["thread"]}', body):   # a post's first message has its id
                        posts.pop(mid)
                        continue
                    old['look'] = digest(body)
                if mod['tag'] and old.get('tag') != mod['tag']:
                    words = (self.by_id(mid) or {}).get('words', '')
                    if old.get('tag'):
                        self.gone('POST', f'/channels/{old["thread"]}/messages', {'content': f'**{plain(mod["tag"])}** is out.{f" {plain(words, 400)}" if words else ""}', 'allowed_mentions': {'parse': []}})
                    old['tag'] = mod['tag']
            with self.lock:
                self.save()
        listed = {mod['id'] for mod in self.mods.all()}
        for mid, old in posts.items():
            if mid not in listed and not old.get('closed') and listed:
                why = (self.by_id(mid) or {}).get('said', '')
                self.gone('POST', f'/channels/{old["thread"]}/messages', {'content': f'This mod is off the list.{f" {plain(why, 300)}" if why else ""}', 'allowed_mentions': {'parse': []}})
                self.gone('PATCH', f'/channels/{old["thread"]}', {'archived': True, 'locked': True})
                with self.lock:
                    old['closed'] = True
                    self.save()

    def answer(self, row, now, busy=False):
        """The private reply to whoever just sent a mod in, in place of "thinking"."""
        with self.lock:
            to = row.pop('answer', None)
            self.save()
        if not to or to['until'] < now or not self.discord:
            return
        name, state = plain((row.get('entry') or {}).get('name') or row['repo']), row['state']
        if busy:
            text = 'GitHub has me waiting for a while. Your mod is in line, and it’s checked as soon as GitHub answers again.'
        elif row.get('problems'):
            text = 'Not yet. To put right:\n' + lines(row['problems'])
            if row.get('starter'):
                text = f'There’s no `ghostvr.json` in {plain(row["repo"])} yet. Put this in the top folder, fill in what’s missing, and send it in again. What each line does: <{MANUAL}>\n```json\n{row["starter"][:1500]}\n```'
        elif state == 'live':
            text = f'**{name}** is in Ghost VR, and it’s up to date: {SITE}/gvr/mods/{row["id"]}'
        elif state == 'declined':
            text = f'This version of **{name}** wasn’t taken: {plain(row.get("said"), 700)}\nChange it and send it in again.'
        else:
            text = f'**{name}** passed every check. A reviewer looks at it next.' + (' You’ll hear in your own thread under this channel.' if row.get('by') else '')
        if not busy and not row.get('problems') and not row.get('by'):
            text += '\nPut your Discord username in `ghostvr.json` as `discord`, so I know the mod is yours: that gets you your own thread here and the VR Creator role.'
        rows = [link('Fill it in and put it on GitHub', f'{SITE}/gvr/mods/submit?repo={row["repo"]}')] if row.get('starter') and not busy else []   # GitHub's own link is too long for a button
        self.gone('PATCH', f'/webhooks/{to["app"]}/{to["token"]}/messages/@original', {'content': text[:2000], 'allowed_mentions': {'parse': []}, 'components': [{'type': 1, 'components': rows}] if rows else []})

    # --- the rounds ------------------------------------------------------------------------------------------------------------

    def round(self, now=None):
        """One pass: what's queued is checked, live mods' repositories are looked at, and Discord is brought in line."""
        now = now or time.time()
        for row in [row for row in list(self.rows.values()) if row.get('repo')]:
            due = row.get('live') and not row.get('off') and now - row.get('looked', 0) > LOOK_EVERY
            if due and not row.get('queued'):
                try:
                    found = self.refs(row['repo'])
                    row['looked'] = now
                    if found and found[2] != row.get('mark'):
                        row.update(queued=now, again=[now + wait for wait in AGAIN])
                    elif row.get('gone') or [at for at in row.get('again', []) if at <= now]:
                        row.update(queued=now, again=[at for at in row.get('again', []) if at > now])
                    elif not found:
                        row['queued'] = now
                except OSError as error:
                    print(f'desk: {row["repo"]}: {error}', flush=True)
        for row in sorted((row for row in list(self.rows.values()) if row.get('queued')), key=lambda row: row['queued']):
            if row['queued'] > now:
                continue
            asked = row['queued']
            try:
                done = self.check(row, now)
                print(f'desk: {row["repo"]} {done or row["state"]}', flush=True)
            except Busy:   # it stays in line
                if self.discord and row.get('answer'):
                    self.quietly(row, self.answer, row, now, True)
                continue
            except (OSError, ValueError, KeyError, TypeError) as error:
                row['failed'] = row.get('failed', 0) + 1
                print(f'desk: {row["repo"]}: {error!r}', flush=True)
                with self.lock:   # GitHub stumbled, or a file we can't read: again later, then it's said
                    row['queued'] = now + 60 * row['failed'] if row['failed'] < 4 else None
                    if row['failed'] >= 4:
                        row['failed'] = 0
                        self.wrong(row, ['It couldn’t be read just now. Try again in a while'], now)
                    self.save()
                if row['queued']:
                    continue
            else:
                with self.lock:
                    row['failed'] = 0
                    row['queued'] = None if row['queued'] == asked else row['queued']   # sent in again meanwhile: once more
                    self.save()
            if self.discord and row.get('answer'):
                if row.get('named'):
                    self.quietly(row, self.who_is, row, now)
                self.quietly(row, self.answer, row, now)
        self.confirmed()
        if self.discord:
            for row in list(self.rows.values()):
                self.quietly(row, self.write, row, now)
            self.quietly({'id': 'posts'}, self.posts, now)

    def quietly(self, row, do, *args):
        try:
            do(*args)
        except Exception as error:   # tried again on the next pass
            print(f'desk: {row.get("id") or row.get("repo")} {do.__name__}: {error!r}', flush=True)

    def run(self, every=30):
        tidied = 0
        while True:
            try:
                self.round()
                if time.time() - tidied > 86400:
                    self.tidy()
                    tidied = time.time()
            except Exception as error:
                print(f'desk: {error!r}', flush=True)
            self.wake.wait(every)
            self.wake.clear()

    # --- what's asked of it over HTTP --------------------------------------------------------------------------------------------

    def route(self, handler, path, query, limits, hashed):
        """Answers a request that's the desk's; False when it isn't one."""
        m = re.fullmatch(r'/gvr/mods/art/([0-9a-f]{24}\.jpg)', path)
        if m:
            target = self.pictures / m.group(1)
            handler.send(200, target.read_bytes(), 'image/jpeg', cache='public, max-age=31536000, immutable') if target.exists() else handler.send(404, {'ok': False, 'error': 'no such picture'})
            return True
        if path not in ('/gvr/v1/discord', '/gvr/v1/mods/submit', '/gvr/v1/mods/fix', '/gvr/v1/link'):
            return False
        body = b''
        if handler.command == 'POST':
            length = int(handler.headers.get('Content-Length') or 0)
            if length > 64 * 1024:
                handler.send(413, {'ok': False, 'error': 'too big'})
                return True
            body = handler.rfile.read(length)
        if path == '/gvr/v1/discord':
            handler.send(*self.interaction(handler.headers, body)) if handler.command == 'POST' else handler.send(405, {'error': 'Discord posts here'})
            return True
        client = handler.client()
        if path == '/gvr/v1/link':
            console = query.get('console', '')
            if not re.fullmatch(r'[0-9a-f]{32}', console):
                handler.send(400, {'ok': False, 'error': 'console required'})
            elif handler.command == 'GET':
                handler.send(200, {'ok': True, 'name': self.linked(hashed(console))}, private=True)
            elif handler.command == 'DELETE':
                self.unlink(hashed(console))
                handler.send(200, {'ok': True})
            elif not limits.allow(client, 'link'):
                handler.send(429, {'ok': False, 'error': 'too many at once, try later'})
            else:
                handler.send(200, {'ok': True, 'code': self.link_code(hashed(console)), 'minutes': CODE_LIFE // 60})
            return True
        if handler.command == 'GET' and path == '/gvr/v1/mods/fix':
            found = self.fix_state(query.get('id', ''), hashed(query.get('console', '')))
            handler.send(200 if found else 404, {'ok': True, 'state': found[0], 'said': found[1]} if found else {'ok': False, 'error': 'no such fix from this console'}, private=True)
            return True
        if handler.command == 'GET' and path == '/gvr/v1/mods/submit':
            handler.send(200, self.status(query.get('repo', '')), cache='no-store')
            return True
        try:
            sent = json.loads(body) if body[:1] == b'{' else dict(urllib.parse.parse_qsl(body.decode('utf-8', 'replace')))
        except ValueError:
            sent = {}
        if handler.command == 'DELETE' and path == '/gvr/v1/mods/fix':
            gone = self.unshare(query.get('id', ''), hashed(query.get('console', '')))
            handler.send(200 if gone else 404, {'ok': True} if gone else {'ok': False, 'error': 'no such fix from this console'})
            return True
        if handler.command != 'POST' or not limits.allow(client, 'submit'):
            handler.send(429 if handler.command == 'POST' else 405, {'ok': False, 'error': 'too many at once, try later'})
        elif path == '/gvr/v1/mods/submit':
            row, why = self.submit(sent.get('repo'))
            handler.send(422 if why else 200, {'ok': False, 'error': why} if why else {'ok': True, 'state': 'checking', 'repo': row['repo']})
        else:
            console = str(sent.get('console', ''))
            if not re.fullmatch(r'[0-9a-f]{32}', console):
                handler.send(400, {'ok': False, 'error': 'console required'})
                return True
            app, fw = str(sent.get('app', '')), str(sent.get('fw', ''))
            mid, why = self.share(str(sent.get('key', '')), hashed(console), sent.get('set'), str(sent.get('words', '')), app if re.fullmatch(r'\d+\.\d+\.\d+', app) else '', fw if re.fullmatch(r'\d{1,2}\.\d{2}', fw) else '')
            handler.send(422 if why else 200, {'ok': False, 'error': why} if why else {'ok': True, 'id': mid})
        return True

    def send_log(self, mids, rid, words, facts, logs):
        """A player's report of a mod, for its maker: that mod's own log and the player's words, when the player said yes. Not kept here."""
        row = next((row for row in map(self.by_id, mids) if row and row.get('thread')), None)   # a shared fix has no thread
        if not row or not self.discord:
            return False
        text = f'A player’s report of **{plain((row.get("live") or row["entry"])["name"])}** ({plain(", ".join(facts))}):\n> {plain(words, 1500)}'
        self.discord.call('POST', f'/channels/{row["thread"]}/messages', {'content': text[:2000], 'allowed_mentions': {'parse': []}}, files=logs)
        print(f'desk: report {rid} sent to the maker of {row["id"]}', flush=True)
        return True


def shape(entry):
    """How a mod goes in, without which version of its files: what a reviewer ticked."""
    def bare(value):
        if isinstance(value, dict):
            return {k: bare(v) for k, v in value.items() if k not in ('tag', 'sha256', 'pins', 'bytes', 'url', 'pre', 'says', 'play', 'fix', 'version', 'firmware')}
        if isinstance(value, list):
            return [bare(one) for one in value]
        return re.sub(r'\d+', '#', value) if isinstance(value, str) else value
    recipe = entry['install']
    others = sorted((part.get('repo', ''), part.get('tag', '')) for part in recipe.get('parts') or [] if part.get('repo', '').lower() != entry.get('repo', '').lower())
    return digest([entry['kind'], sorted(entry['games']), bare(recipe), others])


def size(n):
    return f'{n / (1 << 20):.1f} MB' if n >= 1 << 20 else f'{max(1, n >> 10)} KB'


def lines(problems):
    return '\n'.join(f'- {one}' for one in problems[:12])[:1700]


def register(conf, api='https://discord.com/api/v10', endpoint=f'{SITE}/gvr/v1/discord'):
    """Once, after the server is up: /link, and where Discord sends what people press."""
    def call(method, path, body=None):
        req = urllib.request.Request(api + path, method=method, data=json.dumps(body).encode() if body is not None else None,
                                     headers={'Authorization': f'Bot {conf["token"]}', 'Content-Type': 'application/json', 'User-Agent': 'DiscordBot (https://theghostonline.dev, 1)'})
        with urllib.request.urlopen(req, timeout=30) as r:
            return json.loads(r.read() or b'null')
    app = call('GET', '/applications/@me')
    if app['verify_key'] != conf['key']:
        raise SystemExit('the settings have another application’s key')
    call('PUT', f'/applications/{app["id"]}/guilds/{conf["guild"]}/commands', [{'name': 'link', 'description': 'Link your PS5 to your name, for credit on fixes you share', 'options': [
        {'type': 3, 'name': 'code', 'description': 'The code Ghost VR shows under Settings, Link Discord', 'required': True, 'max_length': 12}]}])
    call('PATCH', '/applications/@me', {'interactions_endpoint_url': endpoint})   # Discord checks it answers, and refuses bad signatures, before it takes it
    print(f'/link is there, and Discord sends to {endpoint}')


if __name__ == '__main__':
    import sys
    if len(sys.argv) != 3 or sys.argv[1] != '--register':
        raise SystemExit('gvr_desk.py --register <discord.json>: tells Discord about /link and this server')
    register(json.loads(Path(sys.argv[2]).read_text()))
