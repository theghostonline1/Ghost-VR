#!/usr/bin/env python3
"""Reads test_special's output as a game would through Wine's DirectInput
(dlls/dinput/joystick_hid.c at Wine 490f6d5): the device type from the top
collection, the Simulation link collections and the steering axis; each
value's DIJOYSTATE slot by its usage; then decodes every input report and
checks it against what the script did. Exit 0 when everything matches."""
import sys

def items(desc):
    i = 0
    while i < len(desc):
        b = desc[i]; size = (0, 1, 2, 4)[b & 3]; tag = b & 0xfc
        data = desc[i + 1:i + 1 + size]; i += 1 + size
        yield tag, int.from_bytes(data, 'little'), int.from_bytes(data, 'little', signed=True) if size else 0

def parse(desc):
    g = {'page': 0, 'lmin': 0, 'lmax': 0, 'size': 0, 'count': 0, 'id': 0}
    usages, umin, umax = [], None, None
    fields, collections, stack, bits = [], [], [], {}
    top = None
    for tag, u, s in items(desc):
        if tag == 0x04: g['page'] = u
        elif tag == 0x14: g['lmin'] = s
        elif tag == 0x24: g['lmax'] = s if g['lmin'] < 0 else u
        elif tag == 0x74: g['size'] = u
        elif tag == 0x94: g['count'] = u
        elif tag == 0x84: g['id'] = u
        elif tag == 0x08: usages.append((g['page'] if u <= 0xffff else u >> 16, u & 0xffff))
        elif tag == 0x18: umin = u
        elif tag == 0x28: umax = u
        elif tag == 0xa0:
            usage = usages[0] if usages else None
            if top is None: top = usage
            stack.append(usage); collections.append((u, usage))
            usages, umin, umax = [], None, None
        elif tag == 0xc0: stack.pop()
        elif tag == 0x80:   # Input
            if umin is not None: us = [(g['page'], x) for x in range(umin, umax + 1)]
            else: us = usages
            off = bits.setdefault(g['id'], 8 if g['id'] else 0)
            for k in range(g['count']):
                usage = us[min(k, len(us) - 1)] if us else None
                if not (u & 1):  # data, not constant
                    fields.append({'id': g['id'], 'bit': off, 'size': g['size'], 'usage': usage,
                                   'lmin': g['lmin'], 'lmax': g['lmax'], 'link': list(stack)})
                off += g['size']
            bits[g['id']] = off
            usages, umin, umax = [], None, None
    return top, collections, fields

GENERIC, SIM, BUTTON = 0x01, 0x02, 0x09
def dinput_type(top, collections, fields):
    if top == (GENERIC, 0x05): t = 'GAMEPAD'
    elif top == (GENERIC, 0x04): t = 'JOYSTICK'
    else: return None
    for kind, usage in collections:
        if usage == (SIM, 0x02): t = 'DRIVING'
        if usage == (SIM, 0x01): t = 'FLIGHT'
    have = {f['usage'] for f in fields}
    if (GENERIC, 0x30) not in have or (GENERIC, 0x31) not in have: t = 'SUPPLEMENTAL'
    if (SIM, 0xc8) in have: t = 'DRIVING'
    return t

# joystick_hid.c's enum: which DIJOYSTATE slot a value lands in
SLOT = {(GENERIC, 0x30): 'X', (GENERIC, 0x31): 'Y', (GENERIC, 0x32): 'Z', (GENERIC, 0x33): 'Rx',
        (GENERIC, 0x34): 'Ry', (GENERIC, 0x35): 'Rz', (SIM, 0xc8): 'X', (SIM, 0xc4): 'Y', (SIM, 0xbb): 'Z',
        (GENERIC, 0x38): 'Z', (SIM, 0xba): 'Rz', (SIM, 0xc5): 'Rz'}
def slots(fields):
    out, sliders, pov, buttons = {}, 0, 0, 0
    for f in fields:
        u = f['usage']
        if u in SLOT:
            name = SLOT[u]
            assert name not in out, f'two values on {name}'
            out[name] = f
        elif u in ((GENERIC, 0x36), (GENERIC, 0x37)):
            out[f'Slider{sliders}'] = f; sliders += 1
        elif u == (GENERIC, 0x39):
            out[f'POV{pov}'] = f; pov += 1
        elif u and u[0] == BUTTON:
            out[f'B{u[1]}'] = f; buttons += 1
    return out, buttons

def value(data, f):
    v = int.from_bytes(data, 'little') >> (f['bit']) & ((1 << f['size']) - 1)
    return v

def main(path):
    devices, reports, errors = {}, [], []
    for line in open(path):
        w = line.split()
        if w[0] == 'created':
            desc = bytes.fromhex(line.rsplit('descriptor=', 1)[1].strip())
            name = line.split('"')[1]
            top, cols, fields = parse(desc)
            sl, nb = slots(fields)
            devices[w[1]] = {'name': name, 'type': dinput_type(top, cols, fields), 'slots': sl, 'buttons': nb,
                             'vidpid': w[2], 'gamepad': 'gamepad=1' in line, 'step': line.split('step=')[1].split()[0]}
        elif w[0] == 'report':
            reports.append((w[1], w[2][5:], bytes.fromhex(w[4][5:])))
        elif w[0] == 'removed':
            devices[w[1]]['removed'] = w[2][5:]
    def expect(cond, what):
        print(('ok   ' if cond else 'FAIL ') + what)
        if not cond: errors.append(what)
    by = {d['name']: (k, d) for k, d in devices.items()}
    wid, wheel = by['PS5 Racing Wheel']
    fid, flight = by['PS5 Flight Stick']
    gid, other = by['PS5 Special Controller']
    expect(by['Controller (XBOX 360 For Windows)'][1]['gamepad'], "the DualSense's Xbox 360 device is still made, as a gamepad")
    expect(wheel['type'] == 'DRIVING', f"wheel is DI8DEVTYPE_DRIVING ({wheel['type']})")
    expect(flight['type'] == 'FLIGHT', f"flight stick is DI8DEVTYPE_FLIGHT ({flight['type']})")
    expect(other['type'] == 'JOYSTICK', f"guitar is DI8DEVTYPE_JOYSTICK ({other['type']})")
    expect(not wheel['gamepad'] and not flight['gamepad'] and not other['gamepad'], 'no special device is an XInput gamepad')
    expect(wheel['step'] == 'wheel-plugged' and wheel.get('removed') == 'wheel-unplugged', 'wheel comes with its plug and goes with its unplug')
    expect(set(['X', 'Y', 'Rz', 'Slider0', 'Slider1', 'POV0']) <= set(wheel['slots']), f"wheel slots {sorted(k for k in wheel['slots'] if not k.startswith('B'))}")
    expect(wheel['buttons'] == 35, f"wheel has 27 buttons + 8 gears ({wheel['buttons']})")
    def last(dev, step):
        rs = [d for k, s, d in reports if k == dev and s == step]
        return rs[-1] if rs else None
    r = last(wid, 'wheel-driving'); s = wheel['slots']
    expect(r is not None, 'wheel sent a report while driving')
    if r:
        got = {k: value(r, s[k]) for k in ('X', 'Y', 'Rz', 'Slider0', 'Slider1', 'POV0')}
        expect(got == {'X': 0xc000, 'Y': 0xffff, 'Rz': 0x1000, 'Slider0': 0x2000, 'Slider1': 0x8080, 'POV0': 2},
               f'wheel: steering X, accelerator Y, brake Rz, clutch slider 0, handbrake slider 1, hat up-right {got}')
        pressed = sorted(int(k[1:]) for k in s if k.startswith('B') and value(r, s[k]))
        expect(pressed == [2, 5, 13, 30], f'cross (2), L1 (5), PS (13) and gear 3 (30) held {pressed}')
    r = last(wid, 'wheel-intercepted')
    if r:
        pressed = sorted(int(k[1:]) for k in s if k.startswith('B') and value(r, s[k]) and int(k[1:]) <= 27)
        expect(pressed == [] and value(r, s['POV0']) == 0, f'no pad buttons or hat while the system has the wheel {pressed}')
    r = last(fid, 'flight-plugged'); s = flight['slots']
    if r:
        got = {k: value(r, s[k]) for k in ('X', 'Y', 'Z', 'Rz', 'Rx', 'Ry', 'Slider0', 'Slider1')}
        expect(got == {'X': 0x4000, 'Y': 0x2000, 'Z': 0xc0, 'Rz': 0x90, 'Rx': 0x10, 'Ry': 0x20, 'Slider0': 0x70, 'Slider1': 0x55},
               f'flight: X, Y, throttle Z, twist Rz, toe brakes Rx Ry, rudder slider 0, antenna slider 1 {got}')
        pressed = sorted(int(k[1:]) for k in s if k.startswith('B') and value(r, s[k]))
        expect(pressed == [2] and value(r, s['POV0']) == 5, f'flight: cross held, hat down {pressed} {value(r, s["POV0"])}')
    r = last(gid, 'guitar-plugged'); s = other['slots']
    if r:
        got = {k: value(r, s[k]) for k in ('X', 'Y', 'Rx', 'Ry', 'Z', 'Rz', 'Slider0', 'Slider1')}
        expect(got == {'X': 0x10, 'Y': 0x20, 'Rx': 0x30, 'Ry': 0x40, 'Z': 0x50, 'Rz': 0x60, 'Slider0': 7, 'Slider1': 0xa0},
               f'guitar: sticks, triggers, whammy and tilt on the sliders {got}')
    expect(not any(d['name'].startswith('PS5') and d['step'] == 'user3-signin' for d in devices.values()),
           'a user with nothing on the special port gets no device')
    print('PASS' if not errors else f'{len(errors)} FAILED')
    return 1 if errors else 0

sys.exit(main(sys.argv[1]))
