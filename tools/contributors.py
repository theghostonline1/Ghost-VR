#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Credit for everyone whose work is in Ghost VR. The public repo gets one commit per release, so without this their
names would be lost there.

usage: contributors.py md                        writes CONTRIBUTORS.md from tools/contributors.json
       contributors.py trailers <from> [<to>]    the lines the public release commit ends with: who wrote the commits
                                                 between two commits of this repo (to: HEAD)
       contributors.py check <from> <to> <message file> <notes file>
                                                 the release commit and the release notes name all of them

An author who isn't in contributors.json stops all three: ask them what they want to be called first."""
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / 'tools/contributors.json'


def git(*args, root=ROOT):
    return subprocess.run(['git', '-C', str(root), *args], capture_output=True, text=True, check=True).stdout


def people_in(since, until='HEAD', root=ROOT, data=None):
    """The entries of everyone but the owner (who wrote the first commit, or commits as theghostonline) with a commit in since..until."""
    data = data or json.loads(DATA.read_text())
    owner = {git('log', '--max-parents=0', '--format=%an', 'HEAD', root=root).split('\n')[0], 'theghostonline'}
    authors = set(git('log', '--format=%an', f'{since}..{until}', root=root).strip('\n').split('\n')) - owner - {''}
    known = {author: person for person in data['people'] for author in person.get('commits', [])}
    missing = sorted(authors - known.keys())
    if missing:
        raise SystemExit(f'not in tools/contributors.json: {", ".join(missing)}. Ask what they want to be called, then add them')
    return [person for person in data['people'] if any(author in authors for author in person.get('commits', []))]


def trailers(people):
    """What the release commit's message ends with, after an empty line."""
    plain = [f'With work by {p["name"]}: {p["for"]}.' for p in people if not p.get('email')]
    signed = [f'Co-authored-by: {p["name"]} <{p["email"]}>' for p in people if p.get('email')]
    return '\n\n'.join('\n'.join(block) for block in (plain, signed) if block)


def unnamed(people, message, notes):
    """What the commit message and the release notes leave out."""
    out = [f'the commit message has no line for {p["name"]}' for p in people
           if (f'Co-authored-by: {p["name"]} <{p["email"]}>' if p.get('email') else f'With work by {p["name"]}:') not in message]
    return out + [f"the release notes don't name {p['name']}" for p in people if not re.search(rf'(?<![\w-]){re.escape(p["name"])}(?![\w-])', notes)]


def page(data):
    name = lambda p: '[%s](%s)' % (p['name'], p['url']) if p.get('url') else p['name']
    people = '\n'.join(f'- **{name(p)}**: {p["for"]}' for p in data['people'])
    code = '\n'.join(f'- **{c["name"]}** ({c["licence"]}): {c["for"]}' for c in data.get('code', []))
    files = '\n'.join(f'| {fw} | {", ".join(names)} |' for fw, names in sorted(data['firmware'].items(), key=lambda kv: [int(n) for n in kv[0].split('.')], reverse=True))
    return f"""# Contributors

Everyone whose code or files are in Ghost VR. Makers of the mods in the Mods tab are credited on their own mod's page,
and the projects Ghost VR is built on are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Code

{people}

Open code inside the features every game has:

{code}

## Firmware

A firmware only works because someone sent its files from their own console.

| Firmware | Files from |
|---|---|
{files}

Want a different name here, a link, or to be taken off? Say so on [Discord](https://discord.gg/PU9Er858Qp) or open an
issue. How to get on this list is in [CONTRIBUTING.md](CONTRIBUTING.md).
"""


def main():
    args = sys.argv[1:]
    if args == ['md']:
        (ROOT / 'CONTRIBUTORS.md').write_text(page(json.loads(DATA.read_text())))
    elif len(args) in (2, 3) and args[0] == 'trailers':
        print(trailers(people_in(*args[1:])))
    elif len(args) == 5 and args[0] == 'check':
        wrong = unnamed(people_in(args[1], args[2]), Path(args[3]).read_text(), Path(args[4]).read_text())
        if wrong:
            raise SystemExit('\n'.join(wrong) + f'\ncontributors.py trailers {args[1]} {args[2]} has the lines for the commit')
    else:
        raise SystemExit(__doc__)


if __name__ == '__main__':
    main()
