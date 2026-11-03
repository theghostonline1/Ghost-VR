#!/usr/bin/env python3
"""Fetch the Wine runtime of a Playden runtime kit (lib/ and share/) without the rest of the kit.

  fetch_kit_runtime.py URL OUT_DIR

Playden (github.com/leolobato/playden-ps5) releases its prospero-win runtime
builds as a kit zip that also holds a Windows template, Mono and its own
title shell. Only the runtime is needed here, so the zip is read with HTTP
range requests: its directory, the kit manifest and the runtime's files, each
checked against the SHA-256 the manifest gives. OUT_DIR/lib and OUT_DIR/share
then match the kit's runtime/wine-wow64/<revision>/ folder.
"""
import hashlib, io, json, os, sys, urllib.request, zipfile


class RangeFile(io.RawIOBase):
    def __init__(self, url):
        with urllib.request.urlopen(urllib.request.Request(url, method='HEAD')) as r:
            self.url, self.size = r.geturl(), int(r.headers['Content-Length'])
        self.pos = 0

    def seekable(self):
        return True

    def readable(self):
        return True

    def tell(self):
        return self.pos

    def seek(self, off, whence=0):
        self.pos = off if whence == 0 else self.pos + off if whence == 1 else self.size + off
        return self.pos

    def readinto(self, b):
        n = min(len(b), self.size - self.pos)
        if n <= 0:
            return 0
        req = urllib.request.Request(self.url, headers={'Range': 'bytes=%d-%d' % (self.pos, self.pos + n - 1)})
        with urllib.request.urlopen(req) as r:
            data = r.read()
        b[:len(data)] = data
        self.pos += len(data)
        return len(data)


def main():
    url, out = sys.argv[1], sys.argv[2]
    z = zipfile.ZipFile(io.BufferedReader(RangeFile(url), buffer_size=1 << 20))
    manifest_name = next(n for n in z.namelist() if n.endswith('/manifest.json') and n.count('/') == 2)
    root = manifest_name[:-len('manifest.json')]
    manifest = json.loads(z.read(manifest_name))
    runtime = manifest['runtime']['path'].rstrip('/') + '/'
    files = {f['path'][len(runtime):]: f for f in manifest['files'] if f['path'].startswith(runtime)
             and f['path'][len(runtime):].split('/')[0] in ('lib', 'share')}
    print('%s: %s, %d files' % (manifest['kit_id'], manifest['runtime']['artifact_revision'], len(files)))
    for i, (rel, f) in enumerate(sorted(files.items())):
        dst = os.path.join(out, rel)
        if os.path.exists(dst) and os.path.getsize(dst) == f['size']:
            if hashlib.sha256(open(dst, 'rb').read()).hexdigest() == f['sha256']:
                continue
        data = z.read(root + runtime + rel)
        if hashlib.sha256(data).hexdigest() != f['sha256']:
            sys.exit('%s: checksum mismatch' % rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        open(dst, 'wb').write(data)
        os.chmod(dst, int(f.get('mode', '0644'), 8))
        if i % 200 == 0:
            print('  %d/%d %s' % (i, len(files), rel))
    open(os.path.join(out, 'REVISION'), 'w').write('%s %s\n' % (manifest['kit_id'],
                                                               manifest['runtime']['artifact_revision']))
    print('runtime in', out)


main()
