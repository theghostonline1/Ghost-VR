#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""tools/contributors.py: a release names everyone whose commits are in it, and nothing but what they chose is shown."""
import json, re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.append(str(ROOT / 'tools'))
import contributors as c

failed = 0
def expect(name, ok, more=''):
    global failed
    failed += not ok
    print(f'{"ok  " if ok else "FAIL"} {name}{"" if ok else f": {more}"}')


data = {'people': [{'name': 'Ann', 'email': 'ann@noreply.example', 'for': 'rumble', 'commits': ['ann-pc']},
                   {'name': 'Bo', 'for': 'a camera fix', 'commits': ['bo', 'bo2']}, {'name': 'Cy', 'for': 'files'}], 'firmware': {}}
with tempfile.TemporaryDirectory() as tmp:
    def commit(who, said='x'):
        subprocess.run(['git', '-C', tmp, '-c', f'user.name={who}', '-c', f'user.email={who.split()[0].lower()}@private.example',
                        'commit', '-q', '--allow-empty', '-m', said], check=True)
        return c.git('rev-parse', 'HEAD', root=tmp).strip()
    subprocess.run(['git', 'init', '-q', tmp], check=True)
    first = commit('The Owner')
    commit('ann-pc'); commit('theghostonline')
    second = commit('bo2')
    third = commit('The Owner')
    stranger = commit('somebody')
    find = lambda *span: [p['name'] for p in c.people_in(*span, root=tmp, data=data)]
    expect('everyone with a commit in the release', find(first, second) == ['Ann', 'Bo'], find(first, second))
    expect('nobody from before it', find(second, third) == [], find(second, third))
    try:
        find(first, stranger); expect('an author nobody asked stops it', False)
    except SystemExit as e:
        expect('an author nobody asked stops it', 'somebody' in str(e))
    people = c.people_in(first, second, root=tmp, data=data)
    lines = c.trailers(people)
    expect('the lines', lines == 'With work by Bo: a camera fix.\n\nCo-authored-by: Ann <ann@noreply.example>', lines)
    expect('no address they commit with', 'private.example' not in lines)
    parsed = subprocess.run(['git', 'interpret-trailers', '--parse'], input=f'Ghost VR 9\n\n{lines}\n', capture_output=True, text=True, check=True).stdout
    expect('git reads them as trailers', parsed.strip() == 'Co-authored-by: Ann <ann@noreply.example>', parsed)
    expect('a release that names them passes', c.unnamed(people, f'Ghost VR 9\n\n{lines}', 'Thanks to Ann and Bo.') == [])
    expect('one that forgets says who', len(c.unnamed(people, 'Ghost VR 9', 'Thanks to Anna.')) == 4, c.unnamed(people, 'Ghost VR 9', 'Thanks to Anna.'))

real = json.loads(c.DATA.read_text())
expect('CONTRIBUTORS.md is up to date (contributors.py md)', (ROOT / 'CONTRIBUTORS.md').read_text() == c.page(real))
expect('only theghostonline.dev addresses nobody can write to', all(re.fullmatch(r'[\w.-]+@noreply\.theghostonline\.dev', p['email']) for p in real['people'] if p.get('email')))
expect('no address on the page', '@' not in (ROOT / 'CONTRIBUTORS.md').read_text())
guide = (ROOT / 'CONTRIBUTING.md').read_text()
expect('CONTRIBUTING.md names folders that exist', all((ROOT / path).exists() for path in re.findall(r'`((?:app|ps4|pc|quest|remote|tools|tests)/[\w./-]*)`', guide)))
print('all ok' if not failed else f'{failed} failed')
sys.exit(1 if failed else 0)
