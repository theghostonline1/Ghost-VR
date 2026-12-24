#!/opt/homebrew/bin/python3
"""gvr-view (tools/console/gvr_view.py) against stand-ins for the console, on the Mac: TGOVR's and PS5XR's ports
(the line protocol of ps4/payload/standin_srv.c and pc/ps5xr/runtime/src/xr_debug.c), Ghost Stream's engine (its
HTTP control and a real H.264 MPEG-TS made by ffmpeg) and the console's FTP (in memory). The sheet shows the TV and
both eyes, the words for buttons reach each layer as its own, the stand-in file is written and read with the
console's clock, a title the tool didn't start is never closed, and the player in the headset is seen.

  test_gvr_view.py <scratch dir> [<test_standin binary> <its port>]

With the test_standin binary (tests/run.sh builds it) it also drives the real payload server and agent (standin_srv.c,
standin.c) with a simulated game, through gvr-view: the state, both eyes in their colours, the words for buttons.
"""
import http.server
import io
import json
import os
import socket
import subprocess
import sys
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools', 'console'))
import gvr_view as gv  # noqa: E402

fails = checks = 0


def check(what, cond):
    global fails, checks
    checks += 1
    if not cond:
        fails += 1
        print('FAIL', what)


def free_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    p = s.getsockname()[1]
    s.close()
    return p


# ---------------------------------------------------------------- a VR layer's port
class FakeLayer(threading.Thread):
    def __init__(self, port, kind, real=0):
        super().__init__(daemon=True)
        self.kind, self.real, self.got = kind, real, []
        self.ls = socket.socket()
        self.ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.ls.bind(('127.0.0.1', port))
        self.ls.listen(4)

    def ppm(self, w, h):
        row = bytes([200, 0, 0]) * (w // 2) + bytes([0, 0, 200]) * (w - w // 2)
        return f'P6\n{w} {h}\n255\n'.encode() + row * h

    def run(self):
        while True:
            try:
                c, _ = self.ls.accept()
            except OSError:
                return  # the test closed this port
            f = c.makefile('rb')
            for raw in f:
                line = raw.decode().strip()
                self.got.append(line)
                w = line.split()
                if not w:
                    continue
                if w[0] == 'ping':
                    c.sendall(b'pong\n')
                elif w[0] == 'state':
                    if self.kind == 'ps4':
                        c.sendall(f'now {int(time.time())}\nstandin 1\nsession ps4 CUSA12345\nheadset worn 1 real '
                                  f'{self.real}\nvr 1 tracked 1 frames 900\nhead 0.000 1.600 0.000 q 0 0.38 0 0.92 '
                                  f'(stand-in)\n.\n'.encode())
                    else:
                        c.sendall(f'session FOCUSED app "The Lab" frames 900 fps 90.0 mode 1 eye 2000x2000\n'
                                  f'headset status 1 worn 1 real {self.real} tracked 1 head 0 1.6 0 q 0 0 0 1\n.\n'.encode())
                elif w[0] == 'shot':
                    img = self.ppm(960, 540) if self.kind == 'ps4' else self.ppm(1000, 500)
                    c.sendall(f'OK {len(img)}\n'.encode() + img)
                elif w[0] == 'log':
                    c.sendall(b'vr2: headset worn (stand-in)\n.\n')
                else:
                    c.sendall(b'ok\n')
            c.close()


# ---------------------------------------------------------------- Ghost Stream's engine
def make_ts(path):
    subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-y', '-f', 'lavfi', '-i', 'testsrc2=size=1280x720:rate=30',
                    '-t', '4', '-c:v', 'libx264', '-preset', 'ultrafast', '-g', '15', '-pix_fmt', 'yuv420p', '-f',
                    'mpegts', path], check=True)


class Engine(http.server.BaseHTTPRequestHandler):
    ts = b''
    starts = 0

    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path.startswith('/api/status'):
            body = json.dumps({'stream': None, 'eventText': 'ready'}).encode()
            self.send_response(200), self.send_header('Content-Length', str(len(body))), self.end_headers()
            self.wfile.write(body)
        elif self.path.startswith('/stream.ts'):
            self.send_response(200), self.send_header('Content-Type', 'video/mp2t'), self.end_headers()
            try:
                for i in range(0, len(Engine.ts), 188 * 64):
                    self.wfile.write(Engine.ts[i:i + 188 * 64])
                    time.sleep(0.01)
            except (BrokenPipeError, ConnectionResetError):
                pass
        else:
            self.send_response(404), self.end_headers()

    def do_POST(self):
        Engine.starts += 1
        body = b'{"ok":true}'
        self.send_response(200), self.send_header('Content-Length', str(len(body))), self.end_headers()
        self.wfile.write(body)


def serve(port, handler):
    srv = http.server.ThreadingHTTPServer(('127.0.0.1', port), handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


# ---------------------------------------------------------------- the console's FTP, in memory
class FakeFTP:
    files = {'/mnt/sandbox/NPXS40000_000': b'', '/mnt/sandbox/pfsmnt': b''}
    dirs = {'/', '/data', '/mnt', '/mnt/sandbox'}  # a fresh 14.23 console: no /data/ghostvr/debug, no /data/ps5-appctl
    clock_ahead = 100  # the console's clock is 100 s ahead of the Mac's
    mdtm = True        # 14.23's ftpsrv answers MDTM with 502

    def connect(self, *a, **k):
        pass

    def login(self, *a):
        pass

    def quit(self):
        pass

    def mkd(self, d):
        if d in FakeFTP.dirs:
            raise gv.ftplib.error_perm('550 exists')
        FakeFTP.dirs.add(d)

    def storbinary(self, cmd, fp):
        p = cmd.split(' ', 1)[1]
        if p.rsplit('/', 1)[0] not in FakeFTP.dirs:
            raise gv.ftplib.error_perm('550 No such file or directory')
        FakeFTP.files[p] = fp.read()

    def retrbinary(self, cmd, cb):
        p = cmd.split(' ', 1)[1]
        if p not in FakeFTP.files:
            raise gv.ftplib.error_perm('550 no such file')
        cb(FakeFTP.files[p])

    def delete(self, p):
        if p not in FakeFTP.files:
            raise gv.ftplib.error_perm('550 no such file')
        del FakeFTP.files[p]

    def sendcmd(self, cmd):
        if cmd.startswith('MDTM '):
            if not FakeFTP.mdtm:
                raise gv.ftplib.error_perm('502 Command not recognized')
            t = time.gmtime(time.time() + FakeFTP.clock_ahead)
            return '213 ' + time.strftime('%Y%m%d%H%M%S', t)
        return '200 ok'

    def retrlines(self, cmd, cb):
        d = cmd.split(' ', 1)[1].rstrip('/') + '/'
        for p in sorted(FakeFTP.files):
            if p.startswith(d) and '/' not in p[len(d):]:
                cb(p)


def real_server(binary, port, scratch):
    """gvr-view and the real TGOVR stand-in (the payload's server, the agent's side, a simulated game)"""
    from PIL import Image
    gv.PORT_PS4, gv.PORT_PC = port, free_port()
    p = subprocess.Popen([binary, scratch, 'serve', '25'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        la, end = None, time.time() + 15   # the file is read once a second, the port checked once a second (ASan: slower)
        while not la and time.time() < end:
            la = gv.find_layer(timeout=2)
            if not la:
                time.sleep(0.2)
        check('real: the port opens with the file', la is not None and la.kind == 'ps4')
        if not la:
            return
        st = gv.layer_state(la)
        la.close()
        check('real: worn as told, the sensor says no', st.get('worn_told') == 1 and st.get('real') == 0 and
              st.get('session') == 'ps4 CUSA00000')
        path, st2, err = gv.headset_shot(os.path.join(scratch, 'real_headset.png'))
        im = Image.open(path).convert('RGB') if path else None
        check(f'real: both eyes at half size ({err})', im is not None and im.size == (960, 540))
        check('real: BGRA turned into RGB, left eye red, right eye blue', im is not None and
              im.getpixel((100, 100)) == (200, 0, 0) and im.getpixel((800, 100)) == (0, 0, 200))
        r = gv.press('right', 'trigger,a', 300)
        check(f'real: trigger,a -> r2,cross taken ({r})', r.get('sent') == 'press right r2,cross 300' and r.get('answer') == 'ok')
        r = gv.layer_cmd('head 30 -10')
        check(f'real: head taken ({r})', r.get('answer') == 'ok')
        time.sleep(0.2)
        la = gv.find_layer()
        st = gv.layer_state(la)
        la.close()
        head = [ln for ln in st['lines'] if ln.startswith('head ')]
        check(f'real: the state shows the stand-in head ({head})', head and 'stand-in' in head[0])
        check(f'real: release all ({gv.release("all")})', gv.release('all').get('answer') == 'ok')
        r = gv.layer_cmd('log', multi=True)
        check('real: the log comes back', 'answer' in r)
    finally:
        p.kill()
        p.wait()


def main():
    scratch = sys.argv[1] if len(sys.argv) > 1 else '/tmp/gvr-view-test'
    os.makedirs(scratch, exist_ok=True)
    os.environ['GVR_VIEW_DIR'] = os.path.join(scratch, 'out')
    gv.STATE = os.path.join(scratch, 'state.json')
    if os.path.exists(gv.STATE):
        os.remove(gv.STATE)
    gv.HOST = '127.0.0.1'
    gv.PORT_PS4, gv.PORT_PC, gv.ENGINE_CTL, gv.ENGINE_TS = free_port(), free_port(), free_port(), free_port()
    gv.ftp = lambda: FakeFTP()
    ftp_port = socket.socket()  # status() probes the FTP port before it reads the stand-in and the apps
    ftp_port.bind(('127.0.0.1', 0))
    ftp_port.listen(8)
    gv.FTP_PORT = ftp_port.getsockname()[1]
    ts = os.path.join(scratch, 'tv.ts')
    make_ts(ts)
    Engine.ts = open(ts, 'rb').read()
    serve(gv.ENGINE_CTL, Engine)
    serve(gv.ENGINE_TS, Engine)

    # nothing runs a VR layer yet: the sheet says so, the TV is there
    r = gv.sheet('none')
    check('no layer: a sheet all the same', os.path.exists(r['sheet']))
    check('no layer: the TV frame', r['tv'] and os.path.exists(r['tv']))
    check('no layer: why there is no headset picture', 'no VR layer port' in (r['headset_error'] or ''))
    check('the engine was started for the frame', Engine.starts >= 1)

    # a PS4 game with the stand-in on
    ps4 = FakeLayer(gv.PORT_PS4, 'ps4')
    ps4.start()
    r = gv.sheet('ps4')
    from PIL import Image
    im = Image.open(r['sheet']).convert('RGB')
    check(f'the sheet is {gv.SHEET_W} wide', im.width == gv.SHEET_W)
    tv = Image.open(r['tv'])
    check('the TV panel: 1280 x 720 at the top', tv.size == (1280, 720) and im.getpixel((640, 360)) != (0, 0, 0))
    y = 720 + 4 + 100
    check('the headset panel: the left eye on the left', im.getpixel((200, y)) == (200, 0, 0))
    check('the headset panel: the right eye on the right', im.getpixel((1000, y)) == (0, 0, 200))
    check('the state: worn as told, not by the sensor', r['state'] and r['state'].get('worn_told') == 1 and
          r['state'].get('real') == 0 and r['state'].get('layer') == 'ps4')
    check('a PS4 shot is asked at half size', 'shot 2' in ps4.got)
    cap = im.crop((0, im.height - 120, gv.SHEET_W, im.height)).convert('L')
    check('the caption has its lines (time, session, head, vr)', sum(1 for yy in range(cap.height)
          if any(cap.getpixel((xx, yy)) > 150 for xx in range(0, 600, 2))) > 40)

    # the words for buttons, as each layer takes them
    gv.press('right', 'trigger,a,grip')
    check('PS4: trigger, a, grip -> r2, cross, r1', 'press right r2,cross,r1' in ps4.got)
    gv.press('left', 'stick,menu', 200)
    check('PS4: stick, menu -> l3, options, with the time', 'press left l3,options 200' in ps4.got)
    gv.layer_cmd('head 45.0 -10.0')
    check('head goes as given', 'head 45.0 -10.0' in ps4.got)
    gv.release('all')
    check('release all', 'release all' in ps4.got)

    # the player in the headset: status says so
    ps4.real = 1
    st = gv.status()
    check('status: the player is there when the sensor says worn', st['user_present'] is True and 'head' in st['user_present_why'])
    ps4.real = 0
    st = gv.status()
    check('status: nobody there at Home', st['user_present'] is False)

    # a PC game instead
    ps4.ls.close()
    time.sleep(0.2)
    pc = FakeLayer(gv.PORT_PC, 'pc')
    pc.start()
    gv.press('left', 'l2,r1,cross')
    check('PC: l2, r1, cross -> trigger, grip, cross', 'press left trigger,grip,cross' in pc.got)
    p, s, err = gv.headset_shot(os.path.join(scratch, 'pc.png'))
    check('PC: a shot at quarter size', p and 'shot 4' in pc.got and Image.open(p).size == (1000, 500))

    # the stand-in file, with the console's clock
    FakeFTP.files.pop(gv.STANDIN, None)
    check('no file: off', gv.standin_show()['standin'] == 'off')
    r = gv.standin_on(2)
    until = r['until']
    check('on: two hours of the console\'s time', abs(until - (time.time() + 100 + 7200)) < 5 and
          abs(r['console_clock_skew_s'] - 100) <= 2)
    check('on: the file the layers read', FakeFTP.files[gv.STANDIN].startswith(f'until={until}\n'.encode()))
    check('on: said so', gv.standin_show()['standin'] == 'on')
    check('on: at most 6 hours', gv.standin_on(50)['until'] - time.time() - 100 <= gv.MAX_HOURS * 3600)
    gv.standin_off()
    check('off: the file is gone', gv.STANDIN not in FakeFTP.files and gv.standin_show()['standin'] == 'off')
    FakeFTP.files[gv.STANDIN] = f'until={int(time.time()) - 60}\n'.encode()
    check('a file whose time is up: off', gv.standin_show()['standin'] == 'off')
    FakeFTP.mdtm = False                                   # 14.23's ftpsrv (console run 12-22)
    r = gv.standin_on(1)
    check('no MDTM: the Mac\'s clock, no crash', r['console_clock_skew_s'] == 0 and abs(r['until'] - time.time() - 3600) < 5)
    check('no MDTM: the clock probe file is gone', not any(p.endswith('/.clock') for p in FakeFTP.files))
    gv.standin_off()
    FakeFTP.mdtm = True

    # titles: one at a time, and never close what the player started
    FakeFTP.files['/mnt/sandbox/PPSA01316_000'] = b''
    check('launch refused while another app runs', 'refused' in gv.launch('CUSA12345'))
    check('close refused for a title gvr-view didn\'t start', 'refused' in gv.close('PPSA01316'))
    st = gv.status()
    check('status: an app the tool didn\'t start = the player', st['user_present'] is True and 'PPSA01316' in st['user_present_why'])
    del FakeFTP.files['/mnt/sandbox/PPSA01316_000']
    asked = []

    def fake_load(req, timeout=None):  # Payload Manager runs ps5-appctl: it reads cmd and writes result
        if '/loadpayload:' not in getattr(req, 'full_url', str(req)):
            return real_urlopen(req, timeout=timeout)
        cmd = FakeFTP.files[gv.APPCTL_DIR + '/cmd'].decode().strip()
        asked.append(cmd)
        verb, title = cmd.split()
        if verb == 'launch':
            FakeFTP.files[f'/mnt/sandbox/{title}_000'] = b''
        else:
            FakeFTP.files.pop(f'/mnt/sandbox/{title}_000', None)
        FakeFTP.files[gv.APPCTL_DIR + '/result'] = f'{verb} {title} ok {len(asked)}'.encode()
        return io.BytesIO(b'')

    real_urlopen = gv.urllib.request.urlopen
    gv.urllib.request.urlopen = fake_load
    gv.APPCTL_POLL = 0.05
    r = gv.launch('CUSA12345')
    check('launch: through ps5-appctl, its answer read back', asked == ['launch CUSA12345'] and
          r.get('appctl') == 'launch CUSA12345 ok 1')
    check('a second launch refused: one game at a time', 'refused' in gv.launch('CUSA99999'))
    r = gv.close('CUSA12345')
    check('close: its own game, by title (kill), only it', asked[-1] == 'kill CUSA12345' and 'closed' in r and
          gv.sandboxes() == [])
    check('close again refused: no longer ours', 'refused' in gv.close('CUSA12345'))
    gv.urllib.request.urlopen = real_urlopen

    # the command line
    for argv in (['--help'], ['look', '-x']):
        try:
            gv.main(argv)
            check(f'{argv} refused', False)
        except SystemExit as e:
            check(f'{argv} refused, not run', 'no options' in str(e.code))
    try:
        gv.main(['frobnicate'])
        check('an unknown command refused', False)
    except SystemExit as e:
        check('an unknown command refused', 'unknown command' in str(e.code))
    check('stick takes negative numbers', gv.main(['stick', 'left', '-0.5', '-1']) == 0 and
          'stick left -0.5 -1.0' in pc.got)

    if len(sys.argv) > 3:
        real_server(sys.argv[2], int(sys.argv[3]), scratch)
    print(f'test_gvr_view: {checks} checks, {"FAILED" if fails else "all ok"}')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
