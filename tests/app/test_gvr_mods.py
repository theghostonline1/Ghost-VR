#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""tools/gvr_mods.py with the app's real recipes, a fake Forgejo and a fake GitHub: every mod the app installs is in the
list once under the id the app gives it, GitHub is asked in turns and its last answer kept, the feed carries the counts,
and each page shows its maker."""
import importlib.util, json, re, subprocess, sys, tempfile, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DATA = ROOT / 'app/ghost-vr/src/data'
sys.path.append(str(ROOT / 'tools'))
import gvr_mods as gm

failed = 0
def expect(name, ok):
    global failed
    failed += not ok
    print(f'{"ok  " if ok else "FAIL"} {name}')


class GitHub(BaseHTTPRequestHandler):
    asked, limited, releases = [], False, {}

    def log_message(self, *args):
        pass

    def do_GET(self):
        repo = re.fullmatch(r'/repos/([\w.-]+/[\w.-]+)/releases\?per_page=100', self.path).group(1)
        GitHub.asked.append(repo)
        code, data = (403, b'{}') if GitHub.limited else (200, json.dumps(GitHub.releases.get(repo, [])).encode())
        if code == 200 and self.headers.get('If-None-Match') == f'"{len(data)}"':
            code, data = 304, b''
        self.send_response(code)
        self.send_header('ETag', f'"{len(data)}"'); self.send_header('Content-Length', str(len(data))); self.end_headers(); self.wfile.write(data)


class Fixes:
    data = {name: json.loads((DATA / f'{name}.json').read_text()) for name in ('payloadmods', 'titlemods', 'diskmods', 'modrecipes', 'uevrpacks')}
    about = {name: json.loads((DATA / f'{name}.json').read_text()) for name in ('modabout', 'uevrcredits')}
    get, extra = (lambda self: self.data), (lambda self: self.about)


class Art:
    """Every game of the app's catalog, with no pictures but one."""
    sized = staticmethod(lambda url, width: f'{url}?w={width}')
    def __init__(self):
        games = json.loads((ROOT / 'app/ghost-vr/src/catalog/catalog.json').read_text())['games']
        self.rows = {one['k']: [one['n'], one['t'], one.get('s', ''), one.get('p') or 0, ''] for game in games for one in [game, *game.get('v', [])]}
    def entries(self):
        return self.rows
    def of(self, key, name=''):
        return {'wide_raw': 'https://pics.example/snow.jpg', 'cover_raw': None} if key == 'steam:1465360' else None


folder = tempfile.mkdtemp(prefix='gvr-mods-')
server = ThreadingHTTPServer(('127.0.0.1', 0), GitHub)
threading.Thread(target=server.serve_forever, daemon=True).start()
release = lambda tag, day, counts, draft=False: {'tag_name': tag, 'published_at': f'{day}T10:00:00Z', 'draft': draft, 'assets': [{'download_count': n} for n in counts]}
GitHub.releases = {'Timguin-87/Snowrunner-VR': [release('v0.5', '2026-10-01', [1000, 30]), release('v0.6', '2026-12-15', [200]), release('v9', '2026-12-16', [9], True)],
                   'thenayr/vivr': [release('vr-v0.2.4', '2026-12-08', [1600])]}
stats = gm.Stats(folder, f'http://127.0.0.1:{server.server_port}')
mods = gm.Mods(folder, Fixes(), Art(), lambda: {'steam:1465360': 3}, stats)

# --- the list is the app's list ---------------------------------------------------------------------
ids = {mod['id']: mod for mod in mods.all()}
js = subprocess.run(['node', '--no-warnings', '--input-type=module', '-e', f"""
const slugOf = {re.search(r'export const slugOf = (.*);', (DATA / 'community.js').read_text()).group(1)};
const read = async name => (await import('{(DATA / "x.json").as_uri()[:-6]}' + name + '.json', {{with: {{type: 'json'}}}})).default;
console.log(JSON.stringify([...Object.values(await read('payloadmods')).map(r => slugOf(r.mod)), ...Object.values(await read('modrecipes')).map(r => slugOf(r.mod)),
  ...Object.keys(await read('titlemods')), ...Object.keys(await read('diskmods')), ...Object.keys(await read('uevrpacks')).map(k => 'uevr-' + slugOf(k)), slugOf('Pokémon: VR — Édition!'), slugOf('***')]));
"""], capture_output=True, text=True)
theirs = json.loads(js.stdout or '[]')
expect('the app and the site give every mod the same id', len(theirs) > 490 and set(ids) == set(theirs[:-2]) and theirs[-2:] == [gm.slug('Pokémon: VR — Édition!'), gm.slug('***')])
expect('every mod names its maker and its game', all(mod['by'] and mod['maker'] and mod['game'] for mod in ids.values()))
expect('a whole-game mod is first before anything is counted', mods.all()[0]['id'] == 'snowrunner-vr' and mods.all()[1]['id'] == 'vivr')

# --- counts ------------------------------------------------------------------------------------------
now = 1_800_000_000
repos = mods.repos()
asked = stats.round(repos, now)
expect('an hour asks for no more than its share', asked == len(GitHub.asked) == min(gm.STATS_PER_HOUR, len({r.lower() for r in repos})) > 10)
expect('and nothing is asked twice within six hours', stats.round(repos, now + 3700) == max(0, len({r.lower() for r in repos}) - gm.STATS_PER_HOUR))
snow = stats.get('timguin-87/snowrunner-vr')
expect('downloads are every release’s, drafts left out, the newest by its day', snow['pop'] == 1230 and snow['tag'] == 'v0.6' and snow['updated'] == '2026-12-15')
expect('a repository with no release counts as nothing', stats.get('praydog/severed-steel-vr') is None)
stats.round(repos, now + 8 * 3600)
expect('an unchanged answer (304) keeps the counts', stats.get('Timguin-87/Snowrunner-VR')['pop'] == 1230)
GitHub.limited = True
before = len(GitHub.asked)
stats.round(repos, now + 16 * 3600)
stats.round(repos, now + 16 * 3600 + 60)
expect('when GitHub says wait, it’s left alone', len(GitHub.asked) == before + 1 and stats.get('thenayr/vivr')['pop'] == 1600)
expect('the counts are kept over a restart', gm.Stats(folder).get('thenayr/vivr')['tag'] == 'vr-v0.2.4')

# --- the feed ----------------------------------------------------------------------------------------
feed = mods.feed()
expect('the feed has the counts and the makers', feed['schema'] == 1 and feed['stats']['Timguin-87/Snowrunner-VR'] == {'tag': 'v0.6', 'updated': '2026-12-15', 'pop': 1230}
       and feed['makers']['thenayr'] == {'name': 'thenayr', 'avatar': 'https://avatars.githubusercontent.com/thenayr?s=200'})
expect('its version stays while nothing changes', mods.feed()['version'] == feed['version'])
(Path(folder) / 'feed.json').write_text(json.dumps(feed))
expect('most downloaded first', [mod['id'] for mod in mods.all()][:2] == ['vivr', 'snowrunner-vr'])

# --- the pages ---------------------------------------------------------------------------------------
class Handler:
    def send(self, code, body, kind='application/json', **more):
        self.code, self.body = code, body
def get(path):
    handler = Handler()
    return (handler.code, handler.body) if mods.route(handler, path, {}) else (None, None)
code, page = get('/gvr/mods/')
expect('the page lists every mod once', code == 200 and page.count('class="mod"') == len(ids) and 'data-kind="uevr"' in page)
code, page = get('/gvr/mods/vivr')
expect('a mod’s page has its maker, links, credits and licence', code == 200 and 'by <a href="/gvr/mods/by/thenayr">thenayr</a>' in page and 'https://discord.gg/VaUjGK9N9A' in page
       and 'GPL-3.0' in page and '1,600' in page)
code, page = get('/gvr/mods/re7-vr-mode')
expect('a mod from its maker’s own disk has their pages and the game version it’s for', code == 200 and all(url in page for url in ('https://t.me/sazanoff_rus', 'https://vk.com/sazanoff_rus', 'https://www.youtube.com/@sazanoff94', 'https://boosty.to/sazanoff', 'https://vk.ru/wall-222607676_157'))
       and '01.000.004' in page and 'v1.1' in page and 'Team Raccoon' in page)
code, page = get('/gvr/mods/by/thenayr')
expect('a maker’s page has their mods', code == 200 and page.count('class="mod"') == 1)
expect('a mod that isn’t there says so', get('/gvr/mods/nope')[0] == 404 and get('/gvr/mods/../etc')[0] is None)
nav = get('/gvr/mods')[1]
expect('Get Ghost VR goes to its page', nav.count('href="https://github.com/theghostonline1/Ghost-VR"') == 2 and 're.compile' not in nav)
evil = dict(ids['snowrunner-vr'], name='<script>x</script>', banner='https://theghostonline.dev/a.jpg");}</style><b>')
mods.all = lambda: [evil]
page = get('/gvr/mods/snowrunner-vr')[1]
expect('what a maker wrote can’t add to the page', '<script>x' not in page and '</style><b>' not in page and 'a.jpg&quot;' not in page.split('--pic:')[1][:120].replace('&quot;)', '', 1)[6:])

server.shutdown()
print('gvr mods:', f'{failed} failed' if failed else 'all passed')
sys.exit(1 if failed else 0)
