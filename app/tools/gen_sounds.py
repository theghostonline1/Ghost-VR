#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Synthesise Ghost VR's interface sounds (48 kHz, 16-bit, mono WAV) into ghost-vr/assets/sounds.

Every sound is made here from sine partials and filtered noise, so the set carries no third-party
licence. The set is one instrument, a soft-struck tine in a small room, tuned to a stack of fifths
(B, F#, C#, G#): open and spacious, like the space a headset puts you in. The focus pok, heard most,
is the quietest and far shorter than the D-pad repeat; Cross is short enough for fast typing; Back
slides down, a blocked move bumps and sags, a tab change flicks upward (the app pans it to the
shoulder pressed); a finished job climbs the fifths, and a launch blooms up into all of them.

  python3 app/tools/gen_sounds.py
"""
import math
import random
import struct
import wave
from pathlib import Path

RATE = 48000
OUT = Path(__file__).resolve().parent.parent / "ghost-vr" / "assets" / "sounds"


# The tuning: a stack of fifths from B4.
B4, FS5, CS6, GS6 = 493.88, 739.99, 1108.73, 1661.22

# A struck bar's partials (ratio, level, how fast it dies against the fundamental): not harmonics,
# which is what makes it a tine and not a bell.
TINE = ((1, 1.0, 1.0), (2.76, 0.2, 0.4), (5.4, 0.06, 0.2))


def pluck(f0, f1, start, length, gain, decay, slide=0.012, partials=TINE, attack=0.0015):
    """A struck tone whose pitch settles from f0 to f1 with time constant `slide`."""
    def sample(t):
        if t < start or t > start + length:
            return 0.0
        u = t - start
        cycles = f1 * u + (f0 - f1) * slide * (1 - math.exp(-u / slide))
        return gain * min(1.0, u / attack) * sum(
            a * math.exp(-u / (decay * d)) * math.sin(2 * math.pi * ratio * cycles) for ratio, a, d in partials)
    return sample


def bloom(freq, start, length, gain, rise, decay):
    """A note that swells in over `rise` seconds and dies away, with a little beating from a detuned twin."""
    def sample(t):
        if t < start or t > start + length:
            return 0.0
        u = t - start
        env = (1 - math.exp(-u / rise)) * math.exp(-u / decay)
        return gain * env * (math.sin(2 * math.pi * freq * u) + 0.5 * math.sin(2 * math.pi * freq * 1.003 * u))
    return sample


def sub(f0, f1, start, length, gain):
    """A low swell gliding up, felt more than heard."""
    def sample(t):
        if t < start or t > start + length:
            return 0.0
        u = (t - start) / length
        ratio = f1 / f0
        cycles = f0 * length * (ratio ** u - 1) / math.log(ratio)
        return gain * math.sin(math.pi * u) ** 2 * math.sin(2 * math.pi * cycles)
    return sample


def tap(start, gain, cutoff, length=0.005, seed=3):
    """The felt touching the bar: a few milliseconds of low-passed noise."""
    rng = random.Random(seed)
    alpha = 1 - math.exp(-2 * math.pi * cutoff / RATE)
    state = [0.0]

    def sample(t):
        if t < start or t > start + length:
            return 0.0
        state[0] += alpha * (rng.uniform(-1, 1) - state[0])
        return gain * (1 - (t - start) / length) * state[0] * 3.0
    return sample


def swish(f0, f1, start, length, gain, q=5.0, seed=5):
    """Noise through a resonant filter sweeping from f0 to f1: moving air."""
    rng = random.Random(seed)
    state = [0.0, 0.0]   # low, band

    def sample(t):
        if t < start or t > start + length:
            return 0.0
        u = (t - start) / length
        g = 2 * math.sin(math.pi * f0 * (f1 / f0) ** u / RATE)
        high = rng.uniform(-1, 1) - state[0] - state[1] / q
        state[1] += g * high
        state[0] += g * state[1]
        return gain * math.sin(math.pi * u) ** 1.3 * state[1]
    return sample


def room(data, echoes, damp=0.3):
    """Adds a space: delayed copies ((ms, level), ...) through a low-pass, longest tail first to last."""
    wet = [0.0] * len(data)
    for ms, level in echoes:
        delay = int(ms * RATE / 1000)
        for i in range(delay, len(data)):
            wet[i] += level * data[i - delay]
    low = 0.0
    for i, value in enumerate(wet):
        low += damp * (value - low)
        data[i] += low
    return data


SMALL = ((11, 0.16), (17, 0.12), (29, 0.08), (43, 0.05))
HALL = ((23, 0.3), (37, 0.26), (61, 0.22), (89, 0.18), (127, 0.14), (181, 0.1), (241, 0.07), (331, 0.05))


def render(name, seconds, parts, peak_db, space=None):
    n = int(seconds * RATE)
    data = [sum(p(i / RATE) for p in parts) for i in range(n)]
    if space:
        data = room(data, space)
    fade = int(0.006 * RATE)
    for i in range(fade):
        data[n - 1 - i] *= i / fade
    top = max(1e-9, max(abs(v) for v in data))
    scale = 10 ** (peak_db / 20) / top
    OUT.mkdir(parents=True, exist_ok=True)
    with wave.open(str(OUT / f"{name}.wav"), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(b"".join(struct.pack("<h", int(max(-1, min(1, v * scale)) * 32767)) for v in data))


def main():
    render("focus", 0.036, [pluck(780, 640, 0, 0.036, 1.0, 0.007, partials=TINE[:2]), tap(0, 0.3, 2600)], -25)
    render("confirm", 0.2, [pluck(FS5, FS5, 0, 0.2, 0.8, 0.05), pluck(CS6, CS6, 0.008, 0.19, 1.0, 0.055), tap(0, 0.5, 3000)],
           -16, SMALL)
    render("back", 0.17, [pluck(680, B4, 0, 0.17, 1.0, 0.045, slide=0.03), tap(0, 0.35, 1800)], -17, SMALL)
    render("error", 0.17, [pluck(340, 160, 0, 0.17, 1.0, 0.04, slide=0.028, partials=TINE[:2]), tap(0, 0.5, 900, length=0.008)],
           -18, SMALL)
    render("page", 0.11, [swish(620, 2900, 0, 0.09, 1.0), pluck(GS6, GS6, 0.07, 0.04, 0.05, 0.012)], -20, SMALL)
    render("done", 0.95, [pluck(FS5, FS5, 0, 0.9, 0.8, 0.2), pluck(CS6, CS6, 0.09, 0.8, 0.9, 0.22), pluck(GS6, GS6, 0.18, 0.75, 0.8, 0.26),
                          bloom(B4, 0.14, 0.8, 0.28, 0.06, 0.26)], -15, HALL)
    render("launch", 1.3, [sub(46, 98, 0, 0.85, 0.5), swish(160, 3400, 0.08, 0.8, 0.8, q=3.0, seed=11),
                           bloom(B4, 0.6, 0.7, 0.5, 0.03, 0.26), bloom(FS5, 0.63, 0.67, 0.42, 0.03, 0.26),
                           bloom(CS6, 0.66, 0.64, 0.34, 0.03, 0.24), bloom(GS6, 0.69, 0.6, 0.24, 0.03, 0.22)], -14, HALL)
    print("sounds ->", OUT)


if __name__ == "__main__":
    main()
