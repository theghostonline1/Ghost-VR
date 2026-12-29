#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""The PS5 React the app is built with: half144's at the commit in engine/ps5-react/BASE, with our changes on it
(engine/ps5-react/ghost-vr.patch: 14.xx consoles, music, themes and sizes, faster lists).

  engine/ps5_react.py get <folder>   makes one: the public commit with the patch on it
  engine/ps5_react.py patch          writes the patch from the folder the app is built with, after a change there

PS5_REACT names the folder; without it, the first of FOLDERS that is there.
"""
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent / 'ps5-react'
REPO = 'https://github.com/half144/ps5-react.git'
FOLDERS = (str(HERE.parent / 'out/ps5-react'), '~/Developer/gc/ps5-react-ghostvr2', '~/ps5-react')
# What the app needs that the public one hasn't, by a file that comes with it.
NEEDS = {'native/ps5/fcntl_compat.c': 'connections on 14.x', 'native/ps5/lstat_compat.c': 'downloads on 14.x',
         'native/shared/shared_files.hpp': 'files the games can open on 14.x', 'native/shared/music_decks.hpp': 'the menu music'}


def folder():
    named = os.environ.get('PS5_REACT')
    every = [Path(name).expanduser() for name in ([named] if named else FOLDERS)]
    return next((path for path in every if path.is_dir()), every[0]).resolve()


def base():
    return (HERE / 'BASE').read_text().strip()


def check(react):
    """Stops when a PS5 React isn't the one the app needs."""
    lacks = [f'{name} ({why})' for name, why in NEEDS.items() if not (react / name).exists()]
    if lacks:
        raise SystemExit(f"{react} has no {', '.join(lacks)}: make one with engine/ps5_react.py get <folder>, or name it with PS5_REACT")


def changes(react):
    """Everything a folder has on top of the public commit, saved in it or not."""
    out = subprocess.run(['git', '-C', str(react), 'diff', '--binary', '--no-color', '--no-ext-diff', '--full-index', base()], capture_output=True, check=True)
    return out.stdout


def check_patch(react):
    """The source of what ships is published: the patch has to be what the folder has."""
    if changes(react) != (HERE / 'ghost-vr.patch').read_bytes():
        raise SystemExit(f'{react} has changes that aren\'t in engine/ps5-react/ghost-vr.patch: run engine/ps5_react.py patch and commit it')


def main():
    if sys.argv[1:] == ['patch']:
        text = changes(folder())
        (HERE / 'ghost-vr.patch').write_bytes(text)
        print(f'{len(text)} bytes from {folder()}')
    elif len(sys.argv) == 3 and sys.argv[1] == 'get':
        to = Path(sys.argv[2]).expanduser().resolve()
        local = HERE / 'base.bundle'
        subprocess.run(['git', 'clone', '--quiet', '--no-checkout', str(local) if local.is_file() else REPO, str(to)], check=True)
        if local.is_file():
            subprocess.run(['git', '-C', str(to), 'remote', 'set-url', 'origin', REPO], check=True)
        subprocess.run(['git', '-C', str(to), 'checkout', '--quiet', base()], check=True)
        subprocess.run(['git', '-C', str(to), 'apply', '--index', str(HERE / 'ghost-vr.patch')], check=True)
        check(to)
        print(f'{to}: set it up as its README says, then PS5_REACT={to} engine/build_app.py')
    else:
        raise SystemExit(__doc__)


if __name__ == '__main__':
    main()
