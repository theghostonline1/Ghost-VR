#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""The community VR mods on theghostonline.dev: what the app's Mods tab reads and the /gvr/mods pages show.
Loaded by compat_server.py, which serves it.

  GET  /gvr/v1/mods.json            {schema, version, mods, stats, makers, games, pulled}: what modfeed.js in the app
                                    reads. `mods` are the ones their makers sent in and a reviewer checked; `stats`
                                    has the newest release, its day and the downloads of every repository a mod
                                    comes from, the app's own recipes' too
  GET  /gvr/mods                    every mod as a page, the app's own recipes and the community's
  GET  /gvr/mods/<id>               one mod: what it is, whose, its links and how to get it
  GET  /gvr/mods/by/<maker>         everything by one person
  GET  /gvr/mods/submit             where a maker sends their repository in (gvr_desk.py checks it)

A mod stays its maker's: the files are on their releases and the links go to their own pages. This server keeps the
text and small pictures.

Downloads are GitHub's own count of each release's files. GitHub answers 60 requests an hour without an account, so the
repositories take turns: each is asked again after six hours, at most 40 in an hour, and the last answers are kept.
"""
import hashlib
import html
import json
import re
import threading
import time
import unicodedata
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

SITE = 'https://theghostonline.dev'
REPO = 'https://github.com/theghostonline1/Ghost-VR'
MANUAL = 'https://theghostonline1.github.io/Ghost-VR/'
GITHUB = 'https://api.github.com'
STATS_AGE = 6 * 3600
STATS_PER_HOUR = 40
# The app's own files with a recipe in them, and the kind of mod each installs (app/ghost-vr/src/data/modfeed.js)
KIND_OF = {'payloadmods': 'payload', 'titlemods': 'ps4files', 'modrecipes': 'pcfiles', 'uevrpacks': 'uevr'}
FILE_OF = {kind: name for name, kind in KIND_OF.items()}
KINDS = {'payload': ('PS5 mod', 'Runs beside the PS5 game as a payload, through Payload Manager.'),
         'app': ('PS5 app', 'It goes on your Home screen as an app of its own.'),
         'ps5files': ('PS5 mod', 'Its files lie over the game’s own. The game itself isn’t changed.'),
         'ps4files': ('PS4 mod', 'TGOVR gives the game these files while it runs. The game itself isn’t changed.'),
         'pcfiles': ('PC VR mod', 'Goes beside the PC game when Ghost VR sets it up.'),
         'uevr': ('UEVR profile', 'Comes with the game when Ghost VR sets it up with UEVR.'),
         'settings': ('Fix', 'Settings only. It adds no files.')}
COLOUR = {'payload': '#ffffff', 'app': '#ffffff', 'ps5files': '#ffffff', 'ps4files': '#3d7dff', 'pcfiles': '#c6e03a', 'uevr': '#ff8a1f', 'settings': '#8466ff'}
WEIGHT = {'payload': 6, 'app': 4, 'ps5files': 5, 'ps4files': 4, 'pcfiles': 3, 'settings': 1, 'uevr': 0}
REPO_NAME = re.compile(r'[\w.-]+/[\w.-]+', re.A)
NEW_DAYS = 45   # how long a mod that joined is news, as in the app (community.js)


def slug(text):
    """A name as it stands in an address; the same as the app's slugOf (community.js), since the two share ids."""
    plain = unicodedata.normalize('NFKD', str(text or '')).lower()
    return re.sub(r'^-|-$', '', re.sub(r'[^a-z0-9]+', '-', plain))[:48] or 'mod'


def home_of(kind, recipe):
    """The repository a recipe's mod itself is in: a PC mod's last part, after the loaders it needs (which many mods share)."""
    if kind == 'uevr':
        return (recipe.get('profile') or {}).get('repo') or ''
    if kind == 'pcfiles':
        return ([part['repo'] for part in recipe.get('parts') or [] if part.get('repo')] or [''])[-1]
    return recipe.get('repo') or ''


def load(path, empty):
    try:
        return json.loads(path.read_text())
    except (OSError, ValueError):
        return empty


def save(path, data):
    tmp = path.with_suffix('.tmp')
    tmp.write_text(json.dumps(data, separators=(',', ':'), ensure_ascii=False))
    tmp.replace(path)


class Stats:
    """Each repository's newest release, its day and its downloads, asked of GitHub in turns."""
    def __init__(self, folder, api=GITHUB, age=STATS_AGE, per_hour=STATS_PER_HOUR):
        self.path = Path(folder) / 'mod-stats.json'
        self.api, self.age, self.per_hour = api.rstrip('/'), age, per_hour
        self.lock = threading.Lock()
        self.data = load(self.path, {})   # 'owner/repo' -> {tag, updated, pop, etag, asked}
        self.asked = []                   # when this hour's requests went out
        self.until = 0                    # GitHub said to wait until then
        self.changed = 0                  # counts the answers that said something new

    def get(self, repo):
        with self.lock:
            row = self.data.get(repo.lower())
        return row if row and row.get('tag') else None

    def ask(self, repo, now=None):
        """One repository's releases. Its last answer stays when GitHub doesn't answer."""
        now = now or time.time()
        with self.lock:
            row = dict(self.data.get(repo.lower()) or {})
        headers = {'Accept': 'application/vnd.github+json', 'User-Agent': 'gvr-mods'}
        if row.get('etag'):
            headers['If-None-Match'] = row['etag']
        req = urllib.request.Request(f'{self.api}/repos/{repo}/releases?per_page=100', headers=headers)
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                releases = [one for one in json.loads(r.read(8 * 1024 * 1024)) if not one.get('draft')]
                row['etag'] = r.headers.get('ETag', '')
            newest = max(releases, key=lambda one: one.get('published_at') or '', default={})
            row.update(tag=newest.get('tag_name', '')[:60], updated=(newest.get('published_at') or '')[:10],
                       pop=sum(int(asset.get('download_count') or 0) for one in releases for asset in one.get('assets') or []))
        except urllib.error.HTTPError as error:
            if error.code in (403, 429):   # the hour's requests are gone (others on this address ask too)
                self.until = max(now + 900, float(error.headers.get('X-RateLimit-Reset') or 0))
                return False
            if error.code not in (304, 404):
                return False
            if error.code == 404:   # gone or private: nothing to count, asked again in its turn
                row = {}
        except (OSError, ValueError, TypeError):
            return False
        row['asked'] = int(now)
        with self.lock:
            before = self.data.get(repo.lower()) or {}
            self.changed += any(before.get(field) != row.get(field) for field in ('tag', 'updated', 'pop'))
            self.data[repo.lower()] = row
            save(self.path, self.data)
        return True

    def round(self, repos, now=None):
        """Asks for the repositories whose turn it is, the longest waiting first, within the hour's share."""
        now = now or time.time()
        if now < self.until:
            return 0
        self.asked = [t for t in self.asked if t > now - 3600]
        with self.lock:
            due = sorted((self.data.get(repo.lower(), {}).get('asked', 0), repo) for repo in {r.lower(): r for r in repos if REPO_NAME.fullmatch(r)}.values())
        done = 0
        for asked, repo in due:
            if asked > now - self.age or len(self.asked) >= self.per_hour or now < self.until:
                break
            self.asked.append(now)
            done += self.ask(repo, now)
        return done


class Mods:
    """Every mod, in the shape the app uses (app/ghost-vr/src/data/community.js): the recipes the app carries, read from
    the same public files, and the ones their makers sent in."""
    def __init__(self, folder, fixes, art, works=dict, stats=None, results=dict):
        self.folder = Path(folder)
        self.fixes, self.art, self.works, self.results = fixes, art, works, results
        self.desk = None   # what makers send in (gvr_desk.py), once the server has one
        self.stats = stats or Stats(folder)
        self.changed = 0   # counts the changes to what makers sent in
        self.listed = {}   # the app's games, as of the last build
        self.built = {}    # what all() and feed() last made, and what from

    # --- what the makers sent in --------------------------------------------------------------------

    def live(self):
        """id -> the entry the feed has for it."""
        return self.desk.live() if self.desk else {}

    def pulled(self):
        """id -> the entry, with `why`, of a mod taken off the list."""
        return self.desk.pulled() if self.desk else {}

    def games(self):
        """Games only the feed knows, for the app's catalog."""
        return self.desk.games() if self.desk else []

    # --- the list -----------------------------------------------------------------------------------

    def own(self, taken=()):
        """The mods the app installs by itself. `taken` are (kind, game) pairs whose maker has sent in their own entry."""
        data, extra = self.fixes.get(), self.fixes.extra()
        about, credits = extra.get('modabout') or {}, extra.get('uevrcredits') or {}
        out = []

        def add(kind, key, mod):
            if (kind, key) in taken:
                return
            told = about.get(mod['id']) or {}
            out.append({'summary': '', 'credits': [], 'license': '', 'updated': '', 'repo': '', **mod, **told,
                        'links': {**mod.get('links', {}), **told.get('links', {}), **told.get('makerLinks', {})}, 'kind': kind, 'games': [key], 'own': True})
        named = lambda name: ((key, recipe) for key, recipe in (data.get(name) or {}).items() if recipe.get('mod') and recipe.get('by'))
        for key, recipe in named('payloadmods'):
            add('payload', key, {'id': slug(recipe['mod']), 'name': recipe['mod'], 'by': recipe['by'], 'repo': recipe.get('repo', ''),
                                 'links': {'source': recipe.get('page', '')}, 'firmware': recipe.get('firmware', []),
                                 'versions': [recipe['version']] if recipe.get('version') else [], 'game': recipe.get('game', ''),
                                 'install': recipe})
        for key, recipe in (extra.get('apps') or {}).items():
            add('app', key, {'id': slug(recipe['mod']), 'name': recipe['mod'], 'by': recipe['by'], 'repo': recipe['repo'],
                             'links': {'source': recipe['page']}, 'game': recipe['game'], 'install': recipe})
        for name, recipe in named('diskmods'):
            add('ps5files', recipe['key'], {'id': name, 'name': recipe['mod'], 'by': recipe['by'], 'links': {'page': recipe['page']}, 'versions': recipe['versions'],
                                            'tag': recipe.get('tag', ''), 'updated': recipe.get('updated', ''), 'game': recipe['game'], 'install': recipe})
        for name, recipe in (data.get('titlemods') or {}).items():
            key = next((key for key in (f'ps4:{title}' for title in recipe.get('titles', [])) if key in self.listed), None)
            if key and name in about:   # a set says no more than its files
                add('ps4files', key, {'id': name, 'name': recipe.get('label', name), 'by': '', 'install': recipe})
        for key, recipe in named('modrecipes'):
            add('pcfiles', key, {'id': slug(recipe['mod']), 'name': recipe['mod'], 'by': recipe['by'], 'repo': home_of('pcfiles', recipe),
                                 'links': {'source': recipe.get('page', '')}, 'game': recipe.get('game', ''), 'install': recipe})
        for key, recipe in (data.get('uevrpacks') or {}).items():
            repo = (recipe.get('profile') or {}).get('repo', '')
            author, day = (credits.get(key) or ['', ''])[:2]
            by = author or repo.split('/')[0]
            if not by:
                continue
            own = recipe.get('own')
            add('uevr', key, {'id': f'uevr-{slug(key)}', 'name': 'VR profile', 'by': by, 'repo': repo, 'updated': day, 'install': recipe,
                              'summary': recipe.get('says', ''),
                              'links': {'source': f'https://github.com/{repo}'} if repo else {'page': 'https://uevr-profiles.com'},
                              'credits': [{'name': own['by'], 'for': f'{own["name"]}, {own["gives"]}', 'url': own.get('page', '')}] if own else []})
        return out

    def claims(self, entry, key):
        """The same project as the app's own recipe for this game: its maker has taken the entry over."""
        data = self.fixes.get()
        if entry['kind'] == 'ps4files':
            return False
        mine = (data.get(FILE_OF.get(entry['kind'], '')) or {}).get(key)
        home = entry.get('repo') or home_of(entry['kind'], entry['install'])
        return bool(mine and home) and home.lower() == home_of(entry['kind'], mine).lower()

    def kept(self, name, build):
        """What `build` makes, made again when the recipes, the counts or what makers sent in change, and every minute
        (the Works presses)."""
        now = (id(self.fixes.get()), self.stats.changed, self.changed, int(time.time()) // 60)
        if self.built.get(name, (None,))[0] != now:
            self.built[name] = (now, build())
        return self.built[name][1]

    def all(self):
        """Every mod, the most wanted first."""
        return self.kept('all', self.build_all)

    def feed(self):
        """The file the app reads. Its version is of what's in it, so a copy that says nothing new is the same file."""
        return self.kept('feed', self.build_feed)

    @staticmethod
    def said_works(mod, works, results):
        """How many players say it works: a fix by its own count, a mod by its games'."""
        if mod['kind'] == 'settings':
            return sum(row['works'] for row in results.get(mod['id'], []))
        return max((works.get(key, 0) for key in mod['games']), default=0)

    def build_all(self):
        self.listed = self.art.entries()
        live = self.live()
        taken = {(mod['kind'], key) for mod in live.values() for key in mod['games'] if self.claims(mod, key)}
        taken |= {('ps4files', key) for mod in live.values() if mod['kind'] == 'ps4files' for key in mod['games']}
        gone = self.pulled()
        listed, works, results = self.listed, self.works(), self.results()
        new = {game['k']: game['n'] for game in self.games()}
        out = []
        for mod in [*({**mod, 'id': mid, 'own': False, 'repo': mod.get('repo') or home_of(mod['kind'], mod['install'])} for mid, mod in live.items()), *self.own(taken)]:
            if mod['id'] in gone:
                continue
            key = mod['games'][0]
            mod['game'] = (listed.get(key) or [''])[0] or new.get(key) or mod.get('game', '') or mod['name']
            mod['results'] = results.get(mod['id'], [])
            mod['maker'] = mod.get('maker') or slug(mod['by'])
            stats = self.stats.get(mod['repo']) if mod['repo'] else None
            mod['pop'] = stats['pop'] if stats else 0
            mod['tag'] = mod.get('tag') or (stats['tag'] if stats else '')
            mod['updated'] = max(stats['updated'] if stats else '', mod.get('updated', ''))
            mod['works'] = self.said_works(mod, works, results)
            out.append(mod)
        played = {key: row[3] or 0 for key, row in listed.items()}
        out.sort(key=lambda mod: (-(mod['pop'] + 10 * mod['works']), -WEIGHT[mod['kind']], -played.get(mod['games'][0], 0), mod['name'].lower()))
        return out

    def newcomer(self):
        """The mod that joined last, while that's news, or None: the page opens on it, as the app's Mods tab does."""
        since = time.strftime('%Y-%m-%d', time.gmtime(time.time() - NEW_DAYS * 86400))
        late = [mod for mod in self.all() if mod['kind'] != 'settings' and (mod.get('added') or '') >= since]
        return max(late, key=lambda mod: mod['added'], default=None)

    def repos(self):
        return [mod['repo'] for mod in self.all() if mod['repo']]

    def build_feed(self):
        works, results = self.works(), self.results()
        mods = {mid: {**mod, 'works': self.said_works({**mod, 'id': mid}, works, results)} for mid, mod in self.live().items()}
        stats, makers = {}, {}
        for mod in self.all():
            found = self.stats.get(mod['repo']) if mod['repo'] else None
            if found:
                stats[mod['repo']] = {field: found[field] for field in ('tag', 'updated', 'pop')}
            owner = mod['repo'].split('/')[0]
            if owner and slug(owner) == mod['maker'] and mod['maker'] not in makers:
                makers[mod['maker']] = {'name': mod['by'], 'avatar': f'https://avatars.githubusercontent.com/{owner}?s=200'}
        body = {'mods': mods, 'stats': stats, 'makers': makers, 'games': self.games(), 'pulled': self.pulled(), 'results': results}
        stamp = hashlib.sha256(json.dumps(body, sort_keys=True).encode()).hexdigest()[:12]
        return {'schema': 1, 'version': stamp, **body}

    def run(self, every=300):
        while True:
            repos = []
            try:
                repos = self.repos()
                self.stats.round(repos)
            except Exception as error:   # the list goes on with the last counts
                print(f'mods: {error}', flush=True)
            time.sleep(every if repos else 5)   # nothing yet: the recipes are still on their way after a first start

    # --- the pages ---------------------------------------------------------------------------------

    def route(self, handler, path, query):
        """Answers a request under /gvr/mods or for the feed; False when it isn't one."""
        if path == '/gvr/v1/mods.json':
            handler.send(200, self.feed(), cache='public, max-age=300')
            return True
        path = path.rstrip('/')
        if path == '/gvr/mods/submit':
            handler.send(200, self.submit_page(query.get('repo', '')), 'text/html')
            return True
        if path == '/gvr/mods':
            handler.send(200, self.page(), 'text/html')
            return True
        m = re.fullmatch(r'/gvr/mods/(?:(by)/)?([a-z0-9][a-z0-9-]{0,60})', path)
        if not m:
            return False
        body = self.maker_page(m.group(2)) if m.group(1) else self.mod_page(m.group(2))
        if body:
            handler.send(200, body, 'text/html')
        else:
            handler.send(404, shell('Not here', '<div class="wrap page"><h1>Not here</h1><p class="lead">This mod or maker isn’t on the list. '
                                    '<a href="/gvr/mods">See every mod</a></p></div>'), 'text/html')
        return True

    def picture(self, mod, width):
        """A mod's landscape picture: the maker's own, else its game's."""
        if mod.get('banner'):
            return mod['banner'], mod['banner']
        pics = self.art.of(mod['games'][0], mod['game']) or {}
        raw = pics.get('wide_raw') or pics.get('cover_raw')
        return (self.art.sized(raw, width), raw) if raw else ('', '')

    def card(self, mod, new=False):
        url, raw = self.picture(mod, 480)
        title = mod['game'] if mod['kind'] == 'uevr' and mod['name'] == 'VR profile' else mod['name']
        under = '' if title == mod['game'] else f'<span>{esc(mod["game"])}</span>'
        img = f'<img src="{esc(url)}" data-raw="{esc(raw)}" alt="" loading="lazy" decoding="async">' if url else ''
        pill = '<i class="new">New</i>' if new else ''   # outside the f-string: the server's tests run on Python 3.9 too
        return (f'<a class="mod" href="/gvr/mods/{esc(mod["id"])}" data-kind="{mod["kind"]}" data-name="{esc((title + " " + mod["game"] + " " + mod["by"]).lower())}" '
                f'style="--c:{COLOUR[mod["kind"]]}"><span class="pic">{img}{pill}</span><span class="say"><b>{esc(title)}</b>'
                f'<em>{esc(KINDS[mod["kind"]][0])} by {esc(mod["by"])}</em>{under}</span></a>')

    def page(self):
        mods = self.all()
        late = self.newcomer()
        whole = [*([late] if late and late['kind'] != 'uevr' else []), *(mod for mod in mods if mod['kind'] != 'uevr' and mod is not late)]
        profiles = [mod for mod in mods if mod['kind'] == 'uevr']
        makers = len({mod['maker'] for mod in mods})
        top = whole[0] if whole else None
        wide = self.picture(top, 1600)[0] if top else ''
        text = (f'<header class="hero"{bg(wide)}><div class="wrap"><h1>Community VR mods</h1>'
                f'<p class="lead">{len(mods):,} VR mods by {makers:,} people, each with its maker’s name on it. Ghost VR installs them on your PS5 from the maker’s own releases.</p>'
                f'<div class="actions"><a class="btn gvr" href="{REPO}">Get Ghost VR</a>'
                '<a class="btn" href="/gvr/mods/submit">Add your mod</a></div></div></header><main class="wrap">'
                '<div class="bar"><input id="q" type="search" placeholder="Search a game, a mod or a maker" aria-label="Search the mods"></div>'
                f'<section><h2>Mods <small>{len(whole)}</small></h2><div class="grid">{"".join(self.card(mod, mod is late) for mod in whole)}</div></section>'
                f'<section><h2>UEVR profiles <small>{len(profiles)}</small></h2><div class="grid small">{"".join(map(self.card, profiles))}</div></section></main>'
                + SEARCH)
        return shell('Community VR mods for Ghost VR', text, f'{len(mods):,} VR mods by {makers:,} people, installed by Ghost VR on a PS5 with PS VR2.', wide)

    def mod_page(self, mid):
        mod = next((mod for mod in self.all() if mod['id'] == mid), None)
        if not mod:
            return None
        wide = self.picture(mod, 1600)[0]
        label, how = KINDS[mod['kind']]
        title = f'{mod["game"]} VR profile' if mod['kind'] == 'uevr' and mod['name'] == 'VR profile' else mod['name']
        facts = [('Game', mod['game']), ('Version', mod['tag']), ('Updated', mod['updated']), ('Downloads', f'{mod["pop"]:,}' if mod['pop'] else ''),
                 ('Game version', ', '.join(mod.get('versions') or [])), ('Firmware', ', '.join(mod.get('firmware') or [])),
                 ('Works for', f'{mod["works"]} player{"" if mod["works"] == 1 else "s"}' if mod['works'] else ''), ('Licence', mod['license'])]
        names = {'source': 'Source', 'discord': 'Their Discord', 'telegram': 'Telegram', 'vk': 'VK', 'youtube': 'YouTube', 'donate': 'Support them', 'page': 'Web page'}
        links = ''.join(f'<a class="btn" rel="noopener" href="{esc(url)}">{names[name]}</a>' for name, url in mod['links'].items() if url and name in names)
        named = lambda one: f'<a href="{esc(one["url"])}" rel="noopener">{esc(one["name"])}</a>' if str(one.get('url', '')).startswith('https://') else esc(one['name'])
        credits = ''.join(f'<li><b>{named(one)}</b> {esc(one.get("for", ""))}</li>' for one in mod['credits'])
        shots = ''.join(f'<img src="{esc(url)}" alt="" loading="lazy">' for url in mod.get('shots') or [])
        said = ''.join(f'<tr><td>{esc(row["fw"])}</td><td>{row["works"] or ""}</td><td>{row["fails"] or ""}</td></tr>' for row in mod['results'])
        text = (f'<header class="hero"{bg(wide)}><div class="wrap"><span class="kind" style="--c:{COLOUR[mod["kind"]]}">{esc(label)}</span><h1>{esc(title)}</h1>'
                f'<p class="by">by <a href="/gvr/mods/by/{esc(mod["maker"])}">{esc(mod["by"])}</a></p><p class="lead">{esc(mod["summary"])}</p>'
                f'<div class="actions">{links}</div></div></header><main class="wrap two"><section><h2>Get it</h2>'
                f'<p>Open Ghost VR on your PS5, go to Mods and pick {esc(title)}. {esc(how)}</p>'
                f'{f"<h2>Players say</h2><table><tr><th>Firmware</th><th>Works</th><th>Has a problem</th></tr>{said}</table>" if said else ""}'
                f'{f"<h2>Thanks to</h2><ul>{credits}</ul>" if credits else ""}{f"<div class=shots>{shots}</div>" if shots else ""}</section><dl>'
                + ''.join(f'<dt>{name}</dt><dd>{esc(value)}</dd>' for name, value in facts if value) + '</dl></main>')
        return shell(f'{title} by {mod["by"]}', text, mod['summary'] or f'{label} for {mod["game"]} by {mod["by"]}.', wide)

    def submit_page(self, repo=''):
        wide = self.picture(self.all()[0], 1600)[0] if self.all() else ''
        text = (f'<header class="hero"{bg(wide)}><div class="wrap"><h1>Add your VR mod</h1><p class="lead">It stays yours: your repository, your releases, your name and your links. '
                'Ghost VR gives it a page in the app, installs it with one press and tells players when you release.</p>'
                '<form id="f" class="actions"><input id="repo" required placeholder="https://github.com/you/your-mod" aria-label="Your GitHub repository" autocapitalize="off" spellcheck="false" '
                f'value="{esc(repo)}"><button class="btn gvr">Check it</button></form></div></header><main class="wrap"><section id="out" aria-live="polite"></section>'
                '<section><h2>How it goes</h2><ol class="steps"><li><b>A small file in your repository</b> called <code>ghostvr.json</code>: the game, the files in your release and where they go. '
                'No file yet? Send the repository in and this page writes one to begin with. <a href="' + MANUAL + 'make-mods.html">What each line does</a></li>'
                '<li><b>It’s checked here</b>: your newest release has the files, they’re safe to put on a console, and no game files are in them.</li>'
                '<li><b>A reviewer looks at it</b>, then it’s in the app for everyone. After that, publish a release as usual and it goes out to your players.</li></ol></section></main>' + SUBMIT)
        return shell('Add your VR mod to Ghost VR', text, 'Put your VR mod in Ghost VR. It stays yours, with your name on it.', wide)

    def maker_page(self, who):
        mods = [mod for mod in self.all() if mod['maker'] == who]
        if not mods:
            return None
        name, wide = mods[0]['by'], self.picture(mods[0], 1600)[0]
        text = (f'<header class="hero"{bg(wide)}><div class="wrap"><h1>{esc(name)}</h1><p class="lead">{len(mods)} VR mod{"" if len(mods) == 1 else "s"} in Ghost VR.</p></div></header>'
                f'<main class="wrap"><div class="grid">{"".join(map(self.card, mods))}</div></main>')
        return shell(f'VR mods by {name}', text, f'VR mods by {name} that Ghost VR installs on a PS5.', wide)


def esc(text):
    return html.escape(str(text or ''))


def bg(url):
    """A style with the banner's picture; nothing of the address can end the CSS string."""
    return f' style="--pic:url(&quot;{esc(urllib.parse.quote(url, safe=":/?&=%,.~-_+"))}&quot;)"' if url else ''


SEARCH = """<script>
const q=document.getElementById('q');q.addEventListener('input',()=>{const t=q.value.trim().toLowerCase();
document.querySelectorAll('.mod').forEach(m=>{m.hidden=t&&!m.dataset.name.includes(t)});
document.querySelectorAll('main section').forEach(s=>{s.hidden=![...s.querySelectorAll('.mod')].some(m=>!m.hidden)})});
</script>"""

# Sends the repository in and asks how it stands until the check is done. Everything that comes back goes in as text.
SUBMIT = """<script>
const f=document.getElementById('f'),out=document.getElementById('out'),box=document.getElementById('repo');
const el=(tag,text,cls)=>{const e=document.createElement(tag);if(text)text.split('`').forEach((t,i)=>e.append(i%2?Object.assign(document.createElement('code'),{textContent:t}):t));if(cls)e.className=cls;return e};
const show=(...all)=>{out.replaceChildren(...all)};
const said={review:['It passed every check','A reviewer looks at it next. Put your Discord username in the file as `discord` and you get your own thread there.'],
live:['It’s in Ghost VR',''],asked:['A reviewer has a question','Answer in your thread on Discord.'],declined:['It wasn’t taken',''],pulled:['It’s off the list','']};
let turn=0;
async function look(repo,mine,n=0){
 if(mine!==turn)return;let s;
 try{s=await(await fetch('/gvr/v1/mods/submit?repo='+encodeURIComponent(repo))).json()}catch{s={state:'checking'}}
 if(mine!==turn)return;
 if(s.state==='checking'){show(el('h2',s.busy?'GitHub is busy':'Checking '+repo+'…'),el('p',s.busy?'Your mod is in line. Leave this open, or come back later and send it in again.':'Reading the file and looking inside your newest release.'));
  if(n<120)setTimeout(()=>look(repo,mine,n+1),n<15?1500:10000);return}
 if(s.starter){const t=el('textarea');t.value=s.starter;t.rows=Math.min(28,s.starter.split('\\n').length+1);t.spellcheck=false;
  const copy=el('button','Copy it','btn');copy.onclick=()=>{navigator.clipboard.writeText(t.value);copy.textContent='Copied'};
  const make=el('a','Make the file on GitHub','btn gvr');make.target='_blank';make.rel='noopener';
  const go=()=>{make.href=s.create.split('?')[0]+'?'+new URLSearchParams({filename:'ghostvr.json',value:t.value})};t.oninput=go;go();
  const row=el('div','','actions');row.append(make,copy);
  return show(el('h2','One file to go'),el('p','There’s no `ghostvr.json` in '+repo+' yet. Fill in what’s missing here, put it in your repository, then check it again.'),t,row)}
 if(s.problems&&s.problems.length){const ul=el('ul');s.problems.forEach(p=>ul.append(el('li',p)));return show(el('h2',s.page?'The new version isn’t in the app yet':'Not yet'),el('p','To put right:'),ul)}
 const [title,more]=said[s.state]||['Nothing here yet',''];const all=[el('h2',(s.name?s.name+': ':'')+title)];if(s.said)all.push(el('p','“'+s.said+'”'));if(more)all.push(el('p',more));
 if(s.page){const a=el('a','See its page','btn gvr');a.href=s.page;const row=el('div','','actions');row.append(a);all.push(row)}show(...all)}
f.addEventListener('submit',async e=>{e.preventDefault();const mine=++turn;show(el('h2','Sending…'));
 try{const r=await fetch('/gvr/v1/mods/submit',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({repo:box.value})});const s=await r.json();
 if(!s.ok)return show(el('h2','That didn’t work'),el('p',s.error));look(s.repo,mine)}catch{show(el('h2','That didn’t work'),el('p','The site didn’t answer. Try again in a minute.'))}});
if(box.value)look(box.value.trim().replace(/^https?:\\/\\/(www\\.)?github\\.com\\//,''),++turn);
</script>"""

STYLE = """
@font-face{font-family:"Archivo";src:url("/assets/fonts/archivo-latin-standard-normal.woff2") format("woff2");font-weight:100 900;font-stretch:62% 125%;font-display:swap}
:root{--bg:#0b0a12;--panel:#13121c;--ink:#ecebf3;--soft:#cfcde0;--muted:#a3a1b4;--line:#ffffff14;--fade:#0b0a12;color-scheme:dark;
--gvr:linear-gradient(110deg,#27c3c8,#5aafd8 30%,#a97bb1 55%,#e2557d 78%,#e5922c)}
@media (prefers-color-scheme:light){:root{--bg:#f6f5fb;--panel:#fff;--ink:#15131f;--soft:#3b3850;--muted:#5e5a77;--line:#15131f1f;--fade:#f6f5fb;color-scheme:light}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--ink);font:16px/1.55 "Archivo",system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;-webkit-font-smoothing:antialiased}
a{color:inherit}[hidden]{display:none!important}
.wrap{max-width:1240px;margin:0 auto;padding:0 20px}
nav{position:sticky;top:0;z-index:5;display:flex;gap:4px;align-items:center;height:52px;padding:0 14px;background:color-mix(in srgb,var(--bg) 82%,transparent);
-webkit-backdrop-filter:blur(16px);backdrop-filter:blur(16px);box-shadow:0 1px 0 var(--line)}
nav a{height:36px;display:inline-flex;align-items:center;padding:0 12px;border-radius:9px;font-weight:600;font-size:14px;text-decoration:none}nav a:hover{background:var(--line)}
nav img{width:28px;height:28px;border-radius:8px}
.hero{position:relative;min-height:420px;display:flex;align-items:flex-end;background:
linear-gradient(180deg,transparent 45%,var(--fade)),linear-gradient(90deg,var(--fade) 12%,color-mix(in srgb,var(--fade) 72%,transparent) 48%,transparent),var(--pic,none) right center/cover no-repeat}
.hero .wrap{width:100%;padding-top:96px;padding-bottom:34px}
h1{margin:0 0 12px;font-weight:800;font-stretch:118%;font-size:clamp(2.2rem,5.4vw,3.9rem);line-height:1;letter-spacing:-.022em;text-wrap:balance;max-width:16ch}
h2{margin:34px 0 14px;font-size:1.3rem;font-weight:750}h2 small{color:var(--muted);font-weight:600;font-size:.9rem;margin-left:6px}
.lead{margin:0;font-size:1.12rem;color:var(--soft);max-width:56ch}.by{margin:0 0 12px;color:var(--soft);font-weight:600}
.kind{display:inline-block;margin-bottom:14px;padding:4px 11px;border-radius:8px;font-weight:750;font-size:.82rem;color:#0b0a12;background:var(--c);box-shadow:0 0 0 1px #0000001f inset}
.actions{display:flex;flex-wrap:wrap;gap:10px;margin-top:20px}
.btn{display:inline-flex;align-items:center;min-height:44px;padding:0 18px;border-radius:12px;font-weight:650;text-decoration:none;background:color-mix(in srgb,var(--ink) 9%,var(--bg));
box-shadow:0 0 0 1px color-mix(in srgb,var(--ink) 16%,transparent) inset}.btn:hover{background:color-mix(in srgb,var(--ink) 16%,var(--bg))}
.btn.gvr{color:#fff;background:var(--gvr);text-shadow:0 1px 2px #0000004d}
.bar{margin-top:26px}input{width:min(100%,460px);height:46px;padding:0 16px;border-radius:12px;border:1px solid var(--line);background:var(--panel);color:var(--ink);font:inherit}
a:focus-visible,input:focus-visible,button:focus-visible,textarea:focus-visible{outline:2px solid #8466ff;outline-offset:2px}
.grid{display:grid;gap:16px;grid-template-columns:repeat(auto-fill,minmax(min(100%,272px),1fr))}.grid.small{grid-template-columns:repeat(auto-fill,minmax(min(100%,210px),1fr))}
.mod{display:block;text-decoration:none;border-radius:14px;overflow:hidden;background:var(--panel);box-shadow:0 0 0 1px var(--line);transition:box-shadow .15s}
.mod:hover,.mod:focus-visible{box-shadow:0 0 0 2px var(--c)}
.pic{display:block;position:relative;aspect-ratio:16/9;background:color-mix(in srgb,var(--c) 16%,var(--panel))}.pic img{width:100%;height:100%;object-fit:cover;display:block}
.new{position:absolute;left:10px;top:10px;padding:3px 10px;border-radius:99px;background:#0b8f9a;color:#fff;font:800 12px/1.5 inherit;font-style:normal;letter-spacing:.08em;text-transform:uppercase}
.say{display:grid;gap:1px;padding:11px 14px 13px}.say b{font-weight:700;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.say em,.say span{font-style:normal;font-size:.87rem;color:var(--muted);overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.two{display:grid;gap:10px 48px;grid-template-columns:minmax(0,1fr) minmax(220px,300px)}@media (max-width:760px){.two{grid-template-columns:1fr}}
dl{margin:34px 0 0;display:grid;grid-template-columns:auto 1fr;gap:8px 16px;align-content:start}dt{color:var(--muted)}dd{margin:0;font-weight:600;overflow-wrap:anywhere}
.actions input{margin:0}button.btn{border:0;font:inherit;font-weight:650;cursor:pointer;color:inherit}button.btn.gvr{color:#fff}
textarea{width:100%;padding:16px;border-radius:12px;border:1px solid var(--line);background:var(--panel);color:var(--ink);font:14px/1.5 ui-monospace,SFMono-Regular,Menlo,monospace;resize:vertical}
code{font:.92em ui-monospace,SFMono-Regular,Menlo,monospace;padding:1px 6px;border-radius:6px;background:color-mix(in srgb,var(--ink) 10%,transparent)}
.steps{display:grid;gap:14px;padding-left:20px;margin:0;max-width:74ch}table{border-collapse:collapse}th,td{padding:7px 22px 7px 0;text-align:left;border-bottom:1px solid var(--line)}th{color:var(--muted);font-weight:600}
main ul{padding-left:18px;margin:0;display:grid;gap:6px}.shots{display:grid;gap:12px;margin-top:26px;grid-template-columns:repeat(auto-fill,minmax(min(100%,300px),1fr))}.shots img{width:100%;border-radius:12px;display:block}
footer.wrap{margin-top:60px;padding:26px 20px 40px;color:var(--muted);font-size:.92rem}.page{padding-top:80px}
@media (max-width:760px){.hero{background:linear-gradient(180deg,color-mix(in srgb,var(--fade) 45%,transparent),color-mix(in srgb,var(--fade) 88%,transparent) 45%,var(--fade)),var(--pic,none) center/cover no-repeat}}
"""


def shell(title, body, about='', image=''):
    """A page in the site's look, with what Discord and search engines show of it."""
    return (f'<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">'
            f'<title>{esc(title)}</title><meta name="description" content="{esc(about)}"><meta property="og:site_name" content="Ghost VR">'
            f'<meta property="og:title" content="{esc(title)}"><meta property="og:description" content="{esc(about)}">'
            + (f'<meta property="og:image" content="{esc(image)}"><meta name="twitter:card" content="summary_large_image">' if image else '')
            + f'<meta name="theme-color" content="#8466ff"><link rel="icon" href="/assets/img/favicon.svg" type="image/svg+xml"><style>{STYLE}</style>'
            "<script>document.addEventListener('error',e=>{const i=e.target;if(i.tagName!=='IMG')return;"
            "if(i.dataset.raw&&i.getAttribute('src')!==i.dataset.raw)i.src=i.dataset.raw;else i.remove()},true)</script></head><body>"
            '<nav><a href="/" aria-label="theghostonline"><img src="/assets/img/favicon.svg" alt=""></a><a href="/gvr/mods">Mods</a><a href="/gvr/">Compatibility</a>'
            f'<a href="{REPO}">Ghost VR</a></nav>'
            f'{body}<footer class="wrap">Every mod belongs to its maker. Ghost VR installs it from their own releases.</footer></body></html>')
