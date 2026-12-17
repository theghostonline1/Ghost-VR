#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Makes a PS5 game file mod that Ghost VR can install, without any of the game's own files in it.

    python3 gvmod.py make <the game's folder> <the modded folder> [MyMod.zip]
    python3 gvmod.py show MyMod.zip                                what a pack holds
    python3 gvmod.py try MyMod.zip <the game's folder> <a new folder>   rebuilds the mod's files, as the console does

The modded folder can be a whole copy of the game or only the files you changed and added, at the same paths. `make`
compares it with the game, and looks through the whole game for pieces of it in your files. The pack gets your own new
data and a list of which pieces to take from the player's copy. Put the zip on your GitHub release.

make also takes:
    --title PPSA12345    another region the same files work in (more than once for more)
    --version 01.002.000 another version of the game the same files work in
    --jobs 4             how many files to look through at once

Only Python 3.8 or newer is needed, on Windows, Mac or Linux. docs/manual/make-mods.md explains the rest.
"""
import concurrent.futures
import hashlib
import json
import os
import re
import sys
import time
import zipfile
from array import array

FORMAT = 1
PLAN, DATA = 'gvmod.txt', 'gvmod.bin'
EDGE = 1 << 20                  # a game file is recognised by its size and its first and last MiB
MOST = 2 * 1024 ** 3 - 1        # GitHub takes no bigger release file
TITLE, VERSION = re.compile(r'PPSA\d{5}', re.A), re.compile(r'\d{2}\.\d{3}\.\d{3}', re.A)
SHA256 = re.compile(r'[0-9a-f]{64}')
JUNK = re.compile(r'(^|/)(\.DS_Store|Thumbs\.db|desktop\.ini|__MACOSX|\.ghostvr[^/]*|\._[^/]*)(/|$)', re.I)

# What no mod may hold, by its path in the game's folder in small letters
NEVER = [
    (re.compile(r'\.(pkg|ffpkg|ffpfs|ffpfsc|exfat|iso)$'), 'a whole game or an installer of one'),
    (re.compile(r'\.pup$'), 'a firmware file'),
    (re.compile(r'(^|/)(keystone|(prod|title|dev)\.keys|keys\.(txt|json|db)|.*\.rap|.*\.rif)$'), 'keys or a licence file'),
    (re.compile(r'(^|/)(libsce[\w.]*|libkernel[\w.]*|libc)\.s?prx$'), 'one of the console’s own libraries'),
    (re.compile(r'^fakelib2?/'), 'a folder for the console’s own libraries'),
]
PROGRAM = re.compile(r'(^|/)eboot\.bin$|\.(elf|prx|sprx|self)$')


# --- the plan -----------------------------------------------------------------------------------------------------------
# gvmod.txt, a line each, in this order; a path is the rest of its line:
#   gvmod 1
#   title PPSA12345              the titles it's for, one or more
#   version 01.000.000           the game versions it's for, one or more
#   base <n> <size> <edges> <path>    a game file pieces are taken from, numbered from 0; edges: SHA-256 of its first and last MiB
#   file <size> <sha256> <path>  a file of the mod, then its pieces in order:
#     copy <base> <offset> <length>      from the player's own copy
#     data <offset> <length>             from gvmod.bin
#   end <files> <bytes>          so a plan cut short is never used

def safe_path(path):
    """Whether a path stays in the game's folder and can be one on the console."""
    parts = path.split('/')
    return bool(path) and len(path.encode('utf-8', 'surrogateescape')) <= 500 and '\\' not in path and not re.search('[\x00-\x1f\x7f]', path) \
        and all(part and part not in ('.', '..') and len(part.encode('utf-8', 'surrogateescape')) <= 250 for part in parts)


def refused(path):
    """What a path can't be in a mod as, or None."""
    low = path.lower()
    return next((what for pattern, what in NEVER if pattern.search(low)), None)


def read_plan(lines):
    """{titles, versions, bases: [(size, edges, path)], files: [{path, size, sha256, ops, new}], bytes} from a plan's lines, or ValueError. An
    op is (base, offset, length), with None as the base for the mod's own data; `new` is how much of the file that is."""
    plan = {'titles': [], 'versions': [], 'bases': [], 'files': [], 'bytes': 0}
    seen, ended, at_data = set(), False, 0

    def whole(text):
        if not re.fullmatch(r'\d{1,15}', text, re.A):
            raise ValueError(f'“{text[:40]}” isn’t a number')
        return int(text)

    def closed():
        if plan['files'] and plan['files'][-1]['left']:
            raise ValueError(f'{plan["files"][-1]["path"]} has pieces missing')
    for number, line in enumerate(lines, 1):
        line = line.rstrip('\n')
        word, _, rest = line.partition(' ')
        try:
            if ended:
                raise ValueError('something after its end')
            if number == 1:
                if word != 'gvmod' or rest != str(FORMAT):
                    raise ValueError(f'it isn’t a pack of format {FORMAT}. Update Ghost VR or gvmod.py' if word == 'gvmod' else 'it isn’t a Ghost VR mod pack')
            elif word == 'title' and TITLE.fullmatch(rest) and not plan['files']:
                plan['titles'].append(rest)
            elif word == 'version' and VERSION.fullmatch(rest) and not plan['files']:
                plan['versions'].append(rest)
            elif word == 'base' and not plan['files']:
                n, size, edges, path = rest.split(' ', 3)
                if whole(n) != len(plan['bases']) or not SHA256.fullmatch(edges) or not safe_path(path):
                    raise ValueError('a game file that isn’t right')
                plan['bases'].append((whole(size), edges, path))
            elif word == 'file':
                closed()
                size, digest, path = rest.split(' ', 2)
                if not SHA256.fullmatch(digest) or not safe_path(path) or path.lower() in seen:
                    raise ValueError('a file that isn’t right')
                seen.add(path.lower())
                plan['files'].append({'path': path, 'size': whole(size), 'sha256': digest, 'ops': [], 'new': 0, 'left': whole(size)})
                plan['bytes'] += whole(size)
            elif word in ('copy', 'data') and plan['files']:
                one, numbers = plan['files'][-1], [whole(text) for text in rest.split(' ')]
                if word == 'copy':
                    base, offset, length = numbers
                    if base >= len(plan['bases']) or offset + length > plan['bases'][base][0]:
                        raise ValueError('a piece from outside the game’s file')
                else:
                    base, (offset, length) = None, numbers
                    if offset != at_data:
                        raise ValueError('its data out of order')
                    at_data += length
                    one['new'] += length
                if not length or length > one['left']:
                    raise ValueError('a piece of the wrong length')
                one['left'] -= length
                one['ops'].append((base, offset, length))
            elif word == 'end':
                closed()
                if rest != f'{len(plan["files"])} {plan["bytes"]}':
                    raise ValueError('an end that doesn’t fit')
                ended = True
            else:
                raise ValueError(f'“{line[:60]}”')
        except ValueError as error:
            raise ValueError(f'{PLAN}, line {number}: {error}') from None
    if not ended or not plan['files'] or not plan['titles'] or not plan['versions']:
        raise ValueError(f'{PLAN} isn’t whole')
    plan['data'] = at_data
    return plan


def judge(plan):
    """(what can't be in a mod, what a reviewer should know, whether it has code that runs on the console) for a plan."""
    never, notes, programs = [], [], []
    bases = {path.lower() for _, _, path in plan['bases']}
    for one in plan['files']:
        low = one['path'].lower()
        what = refused(one['path'])
        if what:
            never.append(f'{one["path"]}: {what}')
        elif PROGRAM.search(low):
            # a changed program is the player's own with a few pieces new; one that's mostly new is somebody's copy of it
            if (low in bases or low.endswith('eboot.bin')) and one['new'] * 2 > one['size']:
                never.append(f'{one["path"]}: {mega(one["new"])} of its {mega(one["size"])} isn’t in the game’s own program. A mod holds the changes, not the program')
            programs.append(f'{one["path"]} ({"changed, " + mega(one["new"]) + " new" if low in bases else "new"})')
    if programs:
        notes.append(f'programs for the console: {", ".join(programs[:8])}{" …" if len(programs) > 8 else ""}')
    big = sorted((one for one in plan['files'] if one['new'] >= 1 << 20), key=lambda one: -one['new'])[:5]
    notes.append(f'{len(plan["files"])} files, {mega(plan["data"])} of new data, {mega(plan["bytes"] - plan["data"])} from the player’s own game'
                 + (f'. Most new data: {", ".join(one["path"] + " " + mega(one["new"]) for one in big)}' if big else ''))
    return never, notes, bool(programs)


def mega(size):
    """A size as people read it."""
    for unit, step in (('GB', 1 << 30), ('MB', 1 << 20), ('KB', 1 << 10)):
        if size >= step:
            return f'{size / step:.1f} {unit}'
    return f'{size} bytes'


def open_pack(path):
    """(the zip, its plan) of a pack; ValueError when it isn't one."""
    try:
        pack = zipfile.ZipFile(path)
        names = sorted(pack.namelist())
        with pack.open(PLAN) as f:
            plan = read_plan(line.decode('utf-8') for line in f)
    except (KeyError, zipfile.BadZipFile):
        raise ValueError(f'{path} isn’t a pack gvmod.py made') from None
    if names not in ([DATA, PLAN], [PLAN]) or (plan['data'] and pack.getinfo(DATA).file_size != plan['data']):
        raise ValueError(f'{path} has to hold {PLAN} and {DATA}, nothing else')
    return pack, plan


# --- finding the game's pieces ----------------------------------------------------------------------------------------------
# Both sides are cut where their own bytes say so (a run of bytes from a set of 32), not at fixed places, so a piece is
# found wherever it moved to. A found piece then grows in both directions for as long as the two files agree.
MARKED = bytes(1 if b % 8 == 5 else 0 for b in range(256))   # spread over text and binary; not 0x00, 0xff or a space
FINE, COARSE = (2048, 65536, b'\x01' * 4), (8192, 262144, b'\x01' * 5)   # (shortest, longest, the run): about 6 KiB and 45 KiB a piece
SPAN, LAP, BLOCK = 256 << 20, 1 << 20, 16 << 20


def pieces(f, start, stop, cut):
    """(offset, SHA-256 cut to 16 bytes, length) of every piece from start to stop."""
    short, most, mark = cut
    f.seek(start)
    data, at, left = b'', start, stop - start
    while True:
        more = f.read(min(BLOCK, left))
        left -= len(more)
        last = not more or not left
        data += more
        marks, begin, size = data.translate(MARKED), 0, len(data)
        while size - begin > most or (last and begin < size):
            hit = marks.find(mark, begin + short, begin + most)
            end = min(hit + len(mark) if hit >= 0 else begin + most, size)
            yield at + begin, hashlib.sha256(data[begin:end]).digest()[:16], end - begin
            begin = end
        data, at = data[begin:], at + begin
        if last:
            return


wanted = frozenset()


def _take(digests):
    global wanted
    wanted = digests


def look(path, start, stop, cut):
    """Which wanted pieces a part of a game file has: {digest: offset}."""
    found = {}
    with open(path, 'rb') as f:
        for offset, digest, _ in pieces(f, start, stop, cut):
            if digest in wanted and digest not in found:
                found[digest] = offset
    return found, stop - start


def same(a, b):
    """How many bytes two blocks have the same from their start."""
    most = min(len(a), len(b))
    if a[:most] == b[:most]:
        return most
    low, high = 0, most
    while high - low > 1:
        middle = (low + high) // 2
        low, high = (middle, high) if a[low:middle] == b[low:middle] else (low, middle)
    return low


class Files:
    """The game's files, opened as they're needed."""
    def __init__(self, root):
        self.root, self.open = root, {}

    def read(self, path, offset, size):
        if path not in self.open:
            if len(self.open) >= 64:
                self.open.pop(next(iter(self.open))).close()
            self.open[path] = open(os.path.join(self.root, path), 'rb')
        self.open[path].seek(offset)
        return self.open[path].read(size)


def follow(new, at, size, game, path, offset, base_size):
    """How far a new file goes on as a game file does, from `at` and `offset`."""
    start, step = at, 1 << 16
    while at < size and offset < base_size:
        mine, theirs = new(at, step), game.read(path, offset, step)
        good = same(mine, theirs)
        at, offset = at + good, offset + good
        if not good or good < min(len(mine), len(theirs)):
            break
        step = min(step * 2, 4 << 20)
    return at - start


def back(new, at, floor, game, path, offset):
    """How far before `at` the two already agree, not past `floor`."""
    most = min(at - floor, offset, 1 << 20)
    if most <= 0:
        return 0
    return same(new(at - most, most)[::-1], game.read(path, offset - most, most)[::-1])


def plan_file(new, size, mine, starts, digests, found, game, sizes):
    """A new file's pieces: [(game file or None, offset there or here, length)], in order."""
    out, at, last = [], 0, (mine, 0) if mine in sizes else None
    for i in range(len(starts)):
        start = starts[i]
        if start < at:
            continue
        # the file it was following first, at the same distance: an edited file stays one piece either side of the edit
        options = [(last[0], start + last[1])] if last and 0 <= start + last[1] < sizes[last[0]] else []
        hit = found.get(digests[i * 16:i * 16 + 16])
        best = None
        for path, offset in options + ([hit] if hit else []):
            length = follow(new, start, size, game, path, offset, sizes[path])
            if length >= (64 if path == mine else 1024) or length == size:
                best = (path, offset, length)
                break
        if not best:
            continue
        path, offset, length = best
        early = back(new, start, at, game, path, offset)
        start, offset, length = start - early, offset - early, length + early
        if start > at:
            out.append((None, at, start - at))
        out.append((path, offset, length))
        at, last = start + length, (path, offset - start)
    end = back(new, size, at, game, mine, sizes[mine]) if mine in sizes else 0   # an edit near the end of a small file
    end = end if end >= 64 else 0
    if at < size - end:
        out.append((None, at, size - end - at))
    if end:
        out.append((mine, sizes[mine] - end, end))
    return out


# --- make -----------------------------------------------------------------------------------------------------------------

def tree(root):
    """{path with /: size} of a folder's files."""
    out = {}
    for folder, _, names in os.walk(root):
        for name in names:
            full = os.path.join(folder, name)
            path = os.path.relpath(full, root).replace(os.sep, '/')
            if not JUNK.search(path) and os.path.isfile(full):
                out[path] = os.path.getsize(full)
    return out


def equal(a, b):
    if os.path.samefile(a, b):
        return True
    with open(a, 'rb') as one, open(b, 'rb') as other:
        while True:
            mine, theirs = one.read(4 << 20), other.read(4 << 20)
            if mine != theirs:
                return False
            if not mine:
                return True


def edges_of(path, size):
    digest = hashlib.sha256()
    with open(path, 'rb') as f:
        digest.update(f.read(EDGE))
        if size > EDGE:
            f.seek(max(EDGE, size - EDGE))
            digest.update(f.read(EDGE))
    return digest.hexdigest()


def param(root):
    try:
        with open(os.path.join(root, 'sce_sys', 'param.json'), encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


class Progress:
    def __init__(self, show):
        self.show, self.last = show and sys.stderr.isatty(), 0

    def __call__(self, what, done, total):
        now = time.monotonic()
        if self.show and (now - self.last > 0.2 or done >= total):
            self.last = now
            print(f'\r{what} {100 * done // max(total, 1)}%   ', end='\n' if done >= total else '', file=sys.stderr, flush=True)


class Refused(Exception):
    """What stops a pack being made, a line each."""


def make(original, modded, out, titles=(), versions=(), jobs=0, show=False):
    """Writes the pack and returns its plan (read_plan's) and what to tell the maker."""
    progress = Progress(show)
    for folder in (original, modded):
        if not os.path.isdir(folder):
            raise Refused(f'{folder} isn’t a folder. An image or a package has to be unpacked first')
    about = param(original)
    titles = list(dict.fromkeys([*([about['titleId']] if about.get('titleId') else []), *titles]))
    versions = list(dict.fromkeys([*([about['contentVersion']] if about.get('contentVersion') else []), *versions]))
    bad = []
    if not titles or not all(TITLE.fullmatch(one) for one in titles):
        bad.append(f'{original} has no sce_sys/param.json with a PS5 title id. Point it at the game’s own folder, or add --title PPSA12345')
    if not versions or not all(VERSION.fullmatch(one) for one in versions):
        bad.append('the game’s version isn’t in sce_sys/param.json. Add --version 01.000.000')
    theirs, mine = tree(original), tree(modded)
    cases = {path.lower(): path for path in theirs}
    if not mine:
        bad.append(f'{modded} is empty')
    if not any(path in theirs for path in mine) and len(mine) and any(path.split('/', 1)[-1] in theirs for path in mine if '/' in path):
        bad.append(f'the paths in {modded} start one folder too high: point it at the folder that stands for the game’s own')
    for path in mine:
        if not safe_path(path):
            bad.append(f'{path!r}: the console can’t have a file called that')
        elif path not in theirs and path.lower() in cases:
            bad.append(f'{path}: the game has it as {cases[path.lower()]}, and the console tells small letters from capitals')
    if bad:
        raise Refused('\n'.join(bad))

    # 1. what's new or changed
    changed, done, total = [], 0, sum(size for path, size in mine.items() if theirs.get(path) == size)
    for path, size in sorted(mine.items()):
        if theirs.get(path) == size:
            if not equal(os.path.join(original, path), os.path.join(modded, path)):
                changed.append(path)
            done += size
            progress('Comparing', done, total)
        else:
            changed.append(path)
    if not changed:
        raise Refused('the modded folder has nothing the game doesn’t have')
    for path in changed:
        what = refused(path)
        if what:
            bad.append(f'{path}: {what}. A mod can’t have it')
    if 'sce_sys/param.json' in changed and about.get('titleId') and param(modded).get('titleId') != about['titleId']:
        bad.append(f'sce_sys/param.json: it has to stay {about["titleId"]}, or the game’s saves and updates go to another title')
    if bad:
        raise Refused('\n'.join(bad))

    # 2. the new files, in pieces
    size = sum(mine[path] for path in changed)
    cut = FINE if size <= 4 << 30 else COARSE
    parts, digests, done = {}, set(), 0
    for path in changed:
        starts, sums = array('Q'), bytearray()
        with open(os.path.join(modded, path), 'rb') as f:
            for offset, digest, length in pieces(f, 0, mine[path], cut):
                starts.append(offset)
                sums += digest
                digests.add(digest)
                done += length
                progress('Reading your files', done, size)
        parts[path] = starts, bytes(sums)

    # 3. the whole game, for any of them: the files of the same name first
    order = [path for path in changed if path in theirs] + [path for path in sorted(theirs) if path not in parts]
    spans = [(path, start, min(start + SPAN + LAP, theirs[path])) for path in order for start in range(0, theirs[path], SPAN)]
    total, done, found = sum(stop - start for _, start, stop in spans), 0, {}
    digests = frozenset(digests)
    jobs = jobs or min(8, os.cpu_count() or 1)
    rank = {path: i for i, path in enumerate(order)}

    def keep(path, result):
        nonlocal done
        hits, count = result
        for digest, offset in hits.items():
            if digest not in found or rank[path] < rank[found[digest][0]]:
                found[digest] = path, offset
        done += count
        progress('Looking through the game', done, total)
    if jobs == 1 or total < 256 << 20:
        _take(digests)
        for path, start, stop in spans:
            keep(path, look(os.path.join(original, path), start, stop, cut))
    else:
        with concurrent.futures.ProcessPoolExecutor(jobs, initializer=_take, initargs=(digests,)) as pool:
            waiting = {}
            for span in spans:
                waiting[pool.submit(look, os.path.join(original, span[0]), *span[1:], cut)] = span[0]
                while len(waiting) >= jobs * 4:
                    for one in concurrent.futures.wait(waiting, return_when=concurrent.futures.FIRST_COMPLETED).done:
                        keep(waiting.pop(one), one.result())
            for one in concurrent.futures.as_completed(list(waiting)):
                keep(waiting[one], one.result())

    # 4. the plan, and the data that's the mod's own
    part = f'{out}.part'
    try:
        plan = write(part, original, modded, changed, mine, theirs, parts, found, titles, versions, progress)
        never, notes, programs = judge(plan)
        if never:
            raise Refused('\n'.join(never))
        if os.path.getsize(part) > MOST:
            raise Refused(f'the pack is {mega(os.path.getsize(part))}, and GitHub takes files up to 2 GB')
        os.replace(part, out)
    finally:
        if os.path.exists(part):
            os.remove(part)
    told = list(notes)
    missing = len(set(theirs) - set(mine)) if len(mine) > len(theirs) // 2 else 0
    if missing:
        told.append(f'{missing} of the game’s files aren’t in your folder. They stay as the game has them: a mod can’t take a file away')
    if programs:
        told.append('it changes or adds a program for the console, so theghostonline looks at it as well before it goes in Ghost VR')
    return plan, told


def write(part, original, modded, changed, mine, theirs, parts, found, titles, versions, progress):
    """Writes the pack and returns its plan. Each file is read back as the console will put it together, so a pack that
    wouldn't come out right is never made."""
    game, bases, lines, at_data, done, total = Files(original), {}, [], 0, 0, sum(mine[path] for path in changed)

    def member(name):
        info = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))   # the same files make the same pack
        info.compress_type = zipfile.ZIP_DEFLATED
        return info
    with zipfile.ZipFile(part, 'w', zipfile.ZIP_DEFLATED, allowZip64=True) as pack:
        with pack.open(member(DATA), 'w', force_zip64=True) as data:
            for path in changed:
                with open(os.path.join(modded, path), 'rb') as f:
                    def new(offset, count):
                        f.seek(offset)
                        return f.read(count)
                    body, rebuilt, whole, place = [], hashlib.sha256(), hashlib.sha256(), 0
                    for source, offset, length in plan_file(new, mine[path], path, *parts[path], found, game, theirs):
                        if source is None:
                            body.append(f'data {at_data} {length}')
                            at_data += length
                        else:
                            body.append(f'copy {bases.setdefault(source, len(bases))} {offset} {length}')
                        for step in range(0, length, 4 << 20):
                            take = min(length - step, 4 << 20)
                            own = new(place + step, take)
                            block = own if source is None else game.read(source, offset + step, take)
                            if source is None:
                                data.write(block)
                            rebuilt.update(block)
                            whole.update(own)
                            done += take
                            progress('Writing the pack', done, total)
                        place += length
                    if place != mine[path] or whole.digest() != rebuilt.digest():
                        raise Refused(f'{path} changed while the pack was being made')
                lines += [f'file {mine[path]} {whole.hexdigest()} {path}', *body]
        head = [f'gvmod {FORMAT}', *(f'title {one}' for one in titles), *(f'version {one}' for one in versions),
                *(f'base {n} {theirs[path]} {edges_of(os.path.join(original, path), theirs[path])} {path}' for path, n in bases.items())]
        text = [*head, *lines, f'end {len(changed)} {total}']
        pack.writestr(member(PLAN), '\n'.join([*text, '']).encode('utf-8'))
    return read_plan(text)


# --- try ---------------------------------------------------------------------------------------------------------------------

def rebuild(pack_path, original, out):
    """Rebuilds a pack's files from the game's folder, as gv_tool.c does on the console: each proven by its SHA-256."""
    pack, plan = open_pack(pack_path)
    with pack:
        for size, edges, path in plan['bases']:
            full = os.path.join(original, path)
            if not os.path.isfile(full) or os.path.getsize(full) != size or edges_of(full, size) != edges:
                raise ValueError(f'{path} isn’t the one this mod was made from')
        game = Files(original)
        with pack.open(DATA) if plan['data'] else open(os.devnull, 'rb') as data:
            for one in plan['files']:
                full, digest = os.path.join(out, *one['path'].split('/')), hashlib.sha256()
                os.makedirs(os.path.dirname(full), exist_ok=True)
                with open(full, 'wb') as f:
                    for base, offset, length in one['ops']:
                        while length:
                            take = min(length, 4 << 20)
                            block = data.read(take) if base is None else game.read(plan['bases'][base][2], offset, take)
                            if not block:
                                raise ValueError(f'{one["path"]}: the pack or the game ends too early')
                            f.write(block)
                            digest.update(block)
                            offset, length = offset + len(block), length - len(block)
                if digest.hexdigest() != one['sha256']:
                    raise ValueError(f'{one["path"]} didn’t come out right, so this isn’t the copy the mod was made from')
    return plan


def starter(plan, asset):
    """A ghostvr.json for the pack, to fill in."""
    star = re.sub(r'v?\d+([._-]\d+)+', '*', asset)
    return {'schema': 1, 'name': 'Your mod’s name', 'author': 'Your name', 'discord': 'your Discord username', 'summary': 'One line on what it does for the player',
            'games': plan['titles'], 'gameName': 'The game’s name', 'gameVersions': plan['versions'], 'firmware': [], 'kind': 'ps5files', 'install': {'asset': star},
            'banner': 'media/banner.jpg', 'shots': [], 'links': {'source': '', 'discord': '', 'donate': ''}, 'credits': [], 'license': ''}


def options(args):
    """(what's left, {option: [values]}) of a command line."""
    rest, named = [], {}
    args = iter(args)
    for one in args:
        if one in ('--title', '--version', '--jobs'):
            named.setdefault(one[2:], []).append(next(args, ''))
        elif one.startswith('--'):
            raise SystemExit(f'{one} isn’t an option\n\n{__doc__}')
        else:
            rest.append(one)
    return rest, named


def main():
    args, named = options(sys.argv[1:])
    verb = args[0] if args else ''
    try:
        if verb == 'make' and len(args) in (3, 4):
            out = args[3] if len(args) == 4 else f'{os.path.basename(os.path.normpath(args[2]))}.zip'
            if not out.lower().endswith('.zip'):
                raise SystemExit('the pack has to be a .zip')
            jobs = (named.get('jobs') or ['0'])[0]
            plan, told = make(args[1], args[2], out, named.get('title', []), named.get('version', []), int(jobs) if jobs.isdigit() else 0, show=True)
            print(f'{out}: {mega(os.path.getsize(out))}, for {", ".join(plan["titles"])} {", ".join(plan["versions"])}', *(f'  {one}' for one in told), sep='\n')
            mine = os.path.join(os.path.dirname(out) or '.', 'ghostvr.json')
            if not os.path.exists(mine):
                with open(mine, 'w', encoding='utf-8') as f:
                    f.write(json.dumps(starter(plan, os.path.basename(out)), ensure_ascii=False, indent=2) + '\n')
                print(f'{mine} is a start for your repository: fill it in, and put {os.path.basename(out)} on a release there.')
        elif verb == 'show' and len(args) == 2:
            pack, plan = open_pack(args[1])
            never, notes, _ = judge(plan)
            print(f'for {", ".join(plan["titles"])} {", ".join(plan["versions"])}', *notes, sep='\n')
            for one in plan['files']:
                print(f'  {one["path"]}  {mega(one["size"])}, {mega(one["new"])} new')
            for one in never:
                print(f'can’t be in a mod: {one}')
            raise SystemExit(1 if never else 0)
        elif verb == 'try' and len(args) == 4:
            if os.path.exists(args[3]) and os.listdir(args[3]):
                raise SystemExit(f'{args[3]} has files in it. Name a new folder')
            plan = rebuild(*args[1:])
            print(f'{args[3]}: all {len(plan["files"])} files came out as you made them')
        else:
            raise SystemExit(__doc__)
    except (Refused, ValueError, OSError) as error:
        raise SystemExit(f'Stopped, nothing was made:\n{error}' if verb == 'make' else str(error))


if __name__ == '__main__':
    main()
