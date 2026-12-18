#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""The games Ghost VR puts Nexus Mods' mods in (app/ghost-vr/src/data/nexusgames.json), checked against the app and
against Nexus.

  nexus_games.py              every entry: its game is in the app's catalog, its rule is one the app reads, and Nexus
                              still has that domain under that id (one list of Nexus's games, in pages of 1,000)
  nexus_games.py --offline    the same without asking Nexus
  nexus_games.py --candidates the app's VR games Nexus has mods for that the list doesn't have yet, most mods first:
                              a start for adding more, each one looked at by hand (what its mods are, where they go)

The list holds only our own facts: which game is which domain, and how its mods go in. Names, pictures and the mods
themselves the app asks Nexus for as it shows them; Nexus's rules don't allow copying them (help.nexusmods.com,
articles 18 and 114). Exit 1 when something is wrong.
"""
import json
import re
import sys
import unicodedata
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GAMES = ROOT / 'app/ghost-vr/src/data/nexusgames.json'
CATALOG = ROOT / 'app/ghost-vr/src/catalog/catalog.json'
API = 'https://api.nexusmods.com/v2/graphql'
# Asked from a developer's machine, not the app: a plain name for the tool. The app itself says it's Ghost VR.
AGENT = 'mod-compat-lookup/0.1'

KINDS = {'bethesda', 'nms', 'payday', 're', 'folders'}
ROOTS = ('{data}', '{locallow}', '{local}', '{documents}')
FIELDS = {'domain', 'gid', 'vr', 'kind', 'mark', 'to', 'bases', 'umm', 'loose', 'tags'}
# PC games made for VR: Nexus's mods are PC files, so a PS4, PS5 or Quest version can't take them.
NATIVE = {'openvr', 'openxr', 'vive'}


def place_ok(path):
    """A folder in the game, or under one of the app's roots, never out of it."""
    return isinstance(path, str) and path and not path.startswith('/') and '..' not in path.split('/') and \
        (not path.startswith('{') or path.split('/')[0] in ROOTS)


def rule_problems(key, rule, catalog):
    problems = []
    if key not in catalog:
        problems.append('not a game in the catalog')
    for name in set(rule) - FIELDS:
        problems.append(f'unknown field {name}')
    if not re.fullmatch(r'[A-Za-z0-9]{2,60}', str(rule.get('domain', ''))):
        problems.append(f'domain {rule.get("domain")!r}')
    if not isinstance(rule.get('gid'), int) or rule['gid'] <= 0:
        problems.append(f'gid {rule.get("gid")!r}')
    if 'kind' in rule and rule['kind'] not in KINDS:
        problems.append(f'kind {rule["kind"]!r}')
    if 'mark' in rule:
        try:
            re.compile(rule['mark'])
        except (re.error, TypeError):
            problems.append(f'mark {rule["mark"]!r}')
        if 'to' not in rule:
            problems.append('mark without to')
    if 'to' in rule and not place_ok(rule['to']):
        problems.append(f'to {rule["to"]!r}')
    for base in rule.get('bases', []):
        if not place_ok(base):
            problems.append(f'base {base!r}')
    if 'tags' in rule and not (isinstance(rule['tags'], list) and all(isinstance(t, str) and t for t in rule['tags'])):
        problems.append('tags')
    for flag in ('vr', 'loose'):
        if flag in rule and not isinstance(rule[flag], bool):
            problems.append(flag)
    if 'umm' in rule and not (isinstance(rule['umm'], str) and rule['umm']):
        problems.append('umm')
    return problems


def catalog_games():
    """Every game the app knows, key -> (name, type), with its versions."""
    found = {}
    for head in json.loads(CATALOG.read_text())['games']:
        for game in [head, *head.get('v', [])]:
            found[game['k']] = (game['n'], game.get('t', ''))
    return found


def nexus_games():
    """Nexus's games, domain (as Nexus spells it) -> {id, name, modCount}."""
    found, offset, total = {}, 0, None
    while total is None or offset < total:
        body = json.dumps({'query': 'query($n:Int,$at:Int){games(count:$n,offset:$at){totalCount nodes{id domainName name modCount}}}',
                           'variables': {'n': 1000, 'at': offset}}).encode()
        request = urllib.request.Request(API, body, {'Content-Type': 'application/json', 'User-Agent': AGENT})
        with urllib.request.urlopen(request, timeout=60) as answer:
            page = json.load(answer)['data']['games']
        total = page['totalCount']
        if not page['nodes']:
            break
        for node in page['nodes']:
            found[node['domainName']] = node
        offset += len(page['nodes'])
    return found


def plain(name, loose=True):
    text = unicodedata.normalize('NFKD', name).encode('ascii', 'ignore').decode().lower().replace('&', ' and ')
    words = re.findall(r'[a-z0-9]+', text)
    drop = {'vr', 'the', 'edition', 'standalone'} if loose else {'the'}
    return ''.join(word for word in words if word not in drop)


def main():
    rules = json.loads(GAMES.read_text())
    catalog = catalog_games()
    bad = 0
    for key, rule in rules.items():
        for problem in rule_problems(key, rule, catalog):
            print(f'{key}: {problem}')
            bad += 1
    seen = {}
    for key, rule in rules.items():
        if rule.get('domain') in seen:
            print(f'{key}: domain {rule["domain"]} is also {seen[rule["domain"]]}')
            bad += 1
        seen[rule.get('domain')] = key
    # The recipes (nexusrecipes.json) are checked by tools/gvr_recipes.py and tests/app/test_nexuslayout.mjs.
    if '--offline' in sys.argv:
        print(f'{len(rules)} games, {bad} problems (offline)')
        return 1 if bad else 0

    there = nexus_games()
    by_lower = {domain.lower(): node for domain, node in there.items()}
    for key, rule in rules.items():
        node = by_lower.get(str(rule.get('domain', '')).lower())
        if not node:
            print(f'{key}: Nexus has no domain {rule.get("domain")}')
            bad += 1
        elif node['domainName'] != rule['domain'] or node['id'] != rule['gid']:
            print(f'{key}: Nexus has {node["domainName"]} as {node["id"]}, the list {rule["domain"]} as {rule["gid"]}')
            bad += 1
        elif not node['modCount']:
            print(f'{key}: {rule["domain"]} has no mods on Nexus')
    if '--candidates' in sys.argv:
        named = {}
        for node in there.values():
            if node.get('modCount'):
                named.setdefault(plain(node['name']), []).append(node)
        have = {rule['domain'] for rule in rules.values()}
        rows = []
        for key, (name, kind) in catalog.items():
            if key in rules or kind not in NATIVE or not key.startswith('steam:'):
                continue
            hits = [node for node in named.get(plain(name), []) if node['domainName'] not in have]
            exact = [node for node in hits if plain(node['name'], False) == plain(name, False)]
            if hits:
                node = max(exact or hits, key=lambda one: one['modCount'])
                rows.append((node['modCount'], key, name, node['domainName'], node['id']))
        for count, key, name, domain, gid in sorted(rows, reverse=True):
            print(f'{count:6}  {key:16} {name}  ->  {domain} ({gid})')
        print(f'{len(rows)} candidates')
    print(f'{len(rules)} games, {bad} problems')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
