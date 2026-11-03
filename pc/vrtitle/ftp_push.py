#!/usr/bin/env python3
"""Push a local folder to the console over FTP (ftpsrv :2121): mkdir -p,
skip files already there at the same size, so a push can be resumed.

  ftp_push.py LOCAL_DIR REMOTE_DIR --host <console IP> (or PS5_HOST) [--port 2121]
"""
import ftplib, os, sys, time

def main():
    local, remote = sys.argv[1], sys.argv[2].rstrip('/')
    host = sys.argv[sys.argv.index('--host') + 1] if '--host' in sys.argv else os.environ.get('PS5_HOST') or sys.exit('give --host <console IP> or set PS5_HOST')
    port = int(sys.argv[sys.argv.index('--port') + 1]) if '--port' in sys.argv else 2121
    ftp = None
    def connect():
        nonlocal ftp
        try:
            if ftp: ftp.close()
        except Exception:
            pass
        ftp = ftplib.FTP()
        ftp.connect(host, port, timeout=60)
        ftp.login()
    connect()
    made = set()
    def mkdirs(path):
        parts = path.strip('/').split('/')
        cur = ''
        for p in parts:
            cur += '/' + p
            if cur in made:
                continue
            try:
                ftp.mkd(cur)
            except ftplib.error_perm:
                pass
            made.add(cur)
    def size(path):
        try:
            return ftp.size(path)
        except ftplib.all_errors:
            return None
    sent = skipped = total = 0
    t0 = time.time()
    for root, dirs, files in os.walk(local):
        rel = os.path.relpath(root, local)
        rdir = remote if rel == '.' else remote + '/' + rel.replace(os.sep, '/')
        mkdirs(rdir)
        for name in [n for n in files if n != ".DS_Store"]:
            lp = os.path.join(root, name)
            rp = rdir + '/' + name
            n = os.path.getsize(lp)
            if size(rp) == n:
                skipped += 1
                continue
            for attempt in range(5):
                try:
                    with open(lp, 'rb') as f:
                        ftp.storbinary('STOR ' + rp, f, blocksize=1 << 20)
                    break
                except (OSError, EOFError, ftplib.error_temp, ftplib.error_reply) as e:
                    print('retry %d %s: %s' % (attempt + 1, rp, e), flush=True)
                    time.sleep(2 * (attempt + 1))
                    connect()
            else:
                raise SystemExit('gave up on ' + rp)
            sent += 1
            total += n
    dt = time.time() - t0
    print('pushed %d files (%.1f MB, %.1f MB/s), %d already there -> %s' %
          (sent, total / 1e6, total / 1e6 / max(dt, 0.1), skipped, remote))
    ftp.quit()

main()
