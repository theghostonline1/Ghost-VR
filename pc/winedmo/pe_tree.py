#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Lays pc/winedmo's DLLs into runtime-fix.zip's tree: <tree>/<name>/<the kit's size>/<name> and same.txt beside it, with
"<our size> <the kit's>" for every build of ours that may be on a console (released.txt). A new build's size goes into
released.txt.
  pe_tree.py <folder with the built DLLs> <tree, .../pe/x86_64-windows> [released.txt]"""
import os
import shutil
import sys

built, tree = sys.argv[1:3]
listed = sys.argv[3] if len(sys.argv) > 3 else os.path.join(os.path.dirname(os.path.abspath(__file__)), 'released.txt')
lines = open(listed).read().split('\n')
for i, line in enumerate(lines):
    if not line or line.startswith('#'):
        continue
    name, kit, *ours = line.split()
    size = str(os.path.getsize(os.path.join(built, name)))
    if size == kit:
        sys.exit(f'pe_tree.py: {name} is as large as the kit\'s own ({kit}): the app could not tell them apart')
    if size not in ours:
        ours.append(size)
        lines[i] = ' '.join([name, kit, *ours])
        print(f'pe_tree.py: {name}: {size} is new in {os.path.basename(listed)}, commit it')
    shutil.rmtree(os.path.join(tree, name), ignore_errors=True)
    os.makedirs(os.path.join(tree, name, kit))
    shutil.copy(os.path.join(built, name), os.path.join(tree, name, kit, name))
    with open(os.path.join(tree, name, 'same.txt'), 'w') as f:
        f.writelines(f'{one} {kit}\n' for one in ours)
text = '\n'.join(lines)
if text != open(listed).read():
    with open(listed, 'w') as f:
        f.write(text)
