#!/usr/bin/env python3
"""Fetch the Wine runtime of a Playden runtime kit without the rest of the kit.

  fetch_kit_runtime.py URL OUT_DIR

Playden (github.com/leolobato/playden-ps5) releases its prospero-win runtime
builds as a kit zip that also holds a Windows template, Mono and its own
title shell. Only these parts are needed here, so the zip is read with HTTP
range requests: its directory, the kit manifest and the wanted files, each
checked against the SHA-256 the manifest gives.

  OUT_DIR/lib, share     the kit's runtime/wine-wow64/<revision>/ (Wine and its PS5 modules)
  OUT_DIR/title/win      the title shell's win/ beside Wine: Mesa WGL/Zink, OpenAL Soft, their manifest
  OUT_DIR/title/sce_module/libc.prx
  OUT_DIR/dxvk/x64, x32  the template bottle's DXVK (system32, syswow64), as the manifest lists it
  OUT_DIR/licenses       the kit's LICENSES/ and SOURCES.md (outside the manifest), shipped with the runtime
  OUT_DIR/REVISION       "<kit id> <runtime revision>", written last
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
    variant = next(v for v in manifest.get('variants', []) if v.get('any_title', True))['path'].rstrip('/') + '/'
    for f in manifest['files']:
        rel = f['path'][len(variant):]
        if f['path'].startswith(variant) and (rel.startswith('win/') or rel == 'sce_module/libc.prx'):
            files['title/' + rel] = f
    by_sha = {f['sha256']: f for f in manifest['files'] if f['path'].startswith('template/bottle/drive_c/windows/')}
    for arch, dlls in manifest.get('dxvk', {}).get('files', {}).items():
        for name, sha in dlls.items():
            files['dxvk/%s/%s' % (arch, name)] = by_sha[sha]
    print('%s: %s, %d files' % (manifest['kit_id'], manifest['runtime']['artifact_revision'], len(files)))
    rev = os.path.join(out, 'REVISION')
    if os.path.exists(rev):
        os.unlink(rev)
    for i, (rel, f) in enumerate(sorted(files.items())):
        dst = os.path.join(out, rel)
        if os.path.exists(dst) and os.path.getsize(dst) == f['size']:
            if hashlib.sha256(open(dst, 'rb').read()).hexdigest() == f['sha256']:
                continue
        data = z.read(root + f['path'])
        if hashlib.sha256(data).hexdigest() != f['sha256']:
            sys.exit('%s: checksum mismatch' % rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        open(dst, 'wb').write(data)
        os.chmod(dst, int(f.get('mode', '0644'), 8))
        if i % 200 == 0:
            print('  %d/%d %s' % (i, len(files), rel))
    top = root.split('/')[0] + '/'
    for name in z.namelist():
        rel = name[len(top):]
        if name.startswith(top) and not name.endswith('/') and (rel.startswith('LICENSES/') or rel == 'SOURCES.md'):
            dst = os.path.join(out, 'licenses', rel)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            open(dst, 'wb').write(z.read(name))
    open(os.path.join(out, 'REVISION'), 'w').write('%s %s\n' % (manifest['kit_id'],
                                                               manifest['runtime']['artifact_revision']))
    print('runtime in', out)


main()
