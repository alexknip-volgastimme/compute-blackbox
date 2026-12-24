"""Packaged PI32 regression including the archived PERCOLATOR identity."""

import hashlib
import json
import math
import random
import re
import struct
import sys
import tempfile
from pathlib import Path

from latency_modules import Params, call, module

package = Path(
    sys.argv[1]
    if len(sys.argv) > 1
    else "web/modules/pedal-effects-v1/harmonik-fuzz.llfx"
)
original = Path("archive/llfx/percolator/percolator-v2.llfx").read_bytes()
assert (
    hashlib.sha256(original).hexdigest()
    == "8f58ef898ce0450ebcf1bcff49624d1b5cb3475595ee6303cc477f9e7ce55a87"
)
assert struct.unpack_from("<II", original, 12) == (0x50455243, 2)
assert struct.unpack_from("<II", package.read_bytes(), 12) == (0x484B4631, 5)
source = Path("modules/pedal-effects/harmonik-fuzz")
spec = json.loads((source / "module.json").read_text())
assert spec["latency_frames"] == 7
assert [
    (q["name"], q["bits"], q["min"], q["max"], q["default"], q["step"])
    for q in spec["parameters"]
] == [
    ("HARMONICS", 8, 0, 100, 60, 1),
    ("FAT", 8, 0, 100, 50, 1),
    ("TONE", 8, 0, 100, 50, 1),
    ("VOLUME", 8, 0, 100, 90, 1),
    ("DRY MIX", 8, 0, 200, 0, 1),
    ("PULSE", 8, 0, 100, 50, 1),
]

# The v4 Q2 transfer has no clamp. Starting at zero, each body update is
# a convex combination with b - C32*t, where |b| <= 1 and |curve| <= 1
# as long as the next argument stays in [-3, 3].
c = {
    int(i): float(v)
    for i, v in re.findall(r"#define C(\d+) ([-+\d.e]+)f", (source / "fit.h").read_text())
}
assert 0 < 2 * c[13] <= 1
bias = c[14]
zero = bias * (27 + bias**2) / (27 + 9 * bias**2)
body_limit = 1 + abs(c[32]) * (1 + abs(zero))
arg_limit = abs(bias) + abs(c[15]) * (1 + abs(c[12]) * body_limit)
assert body_limit < 1.77 and arg_limit < 1.72
assert abs(c[29] * c[15]) < 0.320001

with tempfile.TemporaryDirectory() as work:
    proc, State = module(package, Path(work) / "model", True)

    def play(knobs, src, size=8):
        s = State()
        p = Params(*knobs, 50) if len(knobs) == 5 else Params(*knobs)
        out = []
        for i in range(0, len(src), size * 2):
            out.extend(call(proc, s, p, src[i : i + size * 2]))
        return out

    rng = random.Random(4792)
    src = [rng.randrange(-8388608, 8388608) for _ in range(8192)]
    wet = play([60, 50, 50, 100, 0], src)
    delayed = [0] * 14 + src[:-14]
    assert play([60, 50, 50, 0, 100], src) == delayed
    assert not any(play([60, 50, 50, 0, 0], src))
    mix = play([60, 50, 50, 100, 100], src)
    assert max(abs(m - a - b) for m, a, b in zip(mix, wet, delayed)) <= 2
    assert mix == play([60, 50, 50, 100, 100], src, 16)
    assert not any(play([100, 100, 100, 100, 0], [0] * 1024))
    for h in (0, 10, 50, 90, 100):
        z = play([h, 100, 100, 100, 0], src + [0] * 192000)
        assert max(map(abs, z[-512:])) < 150

    # Physical midpoint H/F/T, full wet volume. Follow the measured
    # staircase to retain the charge history at each new level.
    def pulse(hz, width_control=50):
        period = 48000 // hz
        x = []
        for dbfs in (-66, -54, -48, -42, -36, -30, -20, -9.606):
            peak = 4.6631 * 10 ** (dbfs / 20)
            for n in range(4800):
                fade = min(1.0, n / 95.98, (4799 - n) / 95.98)
                v = peak * math.sin(2 * math.pi * n / period)
                v *= 0.5 - 0.5 * math.cos(math.pi * fade)
                x.extend([round(v * 8388608 / 1.62)] * 2)
        # Fixed UCX high-pass and fractional delay from the loopback.
        prev = state = 0.0
        r = math.tan(math.pi * 4.8 / 48000)
        y = []
        for value in play([66, 35, 51, 100, 0, width_control], x)[14::2]:
            hp = (value - state) / (1 + r)
            state += 2 * r * hp
            y.append(0.54 * hp + 0.46 * prev)
            prev = hp

        def measure(step):
            at = step * 4800
            part = y[at + 1440 : at + 4320]
            wave = [sum(part[j::period]) for j in range(period)]
            dc = sum(wave) / period
            lo, hi = min(wave), max(wave)
            ratio = 20 * math.log10((dc - lo) / (hi - dc))
            width = 100 * sum(v < (hi + lo) / 2 for v in wave) / period
            print("Pulse Hz, step, peak ratio dB, width %", hz, step, ratio, width)
            return ratio, width

        return measure(1), measure(5), measure(7)

    quiet, bass, hard = pulse(100)
    _, treble, _ = pulse(1000)
    # Pedal at 147 mV peak gives 8.70 dB / 30% and 4.33 dB / 34.5%.
    # The 1.54 V low note narrows further, to 24.7% at the same settings.
    assert abs(quiet[0]) < 1 and 48 < quiet[1] < 54
    assert 7.3 < bass[0] < 9.8 and 28 < bass[1] < 33
    assert 3.6 < treble[0] < 5.2 and 32 < treble[1] < 38
    assert hard[0] > bass[0] + 1 and 21 < hard[1] < 26.5

    # Six cycles of the measured 147 mV reference. Only the centre
    # position represents the physical pedal.
    widths = [pulse(100, p)[1][1] for p in (0, 25)] + [bass[1]]
    widths += [pulse(100, p)[1][1] for p in (75, 100)]
    assert 47 < widths[0] < 53 and 8 < widths[-1] < 13, widths
    assert all(a > b + 4 for a, b in zip(widths, widths[1:])), widths
    for p in (0, 100):
        assert play([60, 50, 50, 0, 100, p], src) == delayed
        assert not any(play([100, 100, 100, 100, 0, p], [0] * 1024))
        for h in (0, 50, 100):
            z = play([h, 100, 100, 100, 0, p], src + [0] * 384000)
            assert max(map(abs, z[-512:])) < 150

    # UCX-like pilot at 14.75 mV peak around two opposite 1.54 V bursts.
    # Measure each 8 ms window by a coherent projection onto its five cycles.
    def recovery(sign):
        def sine(hz, n):
            return math.sin(2 * math.pi * hz * n / 48000)

        raw = [
            sine(75, n) + 0.48 * math.cos(2 * math.pi * 150 * n / 48000)
            for n in range(11520)
        ]
        scale = 1.543 / max(map(abs, raw))
        x = []
        for n in range(23040):
            j = n - 7680
            v = 0.01475 * sine(625, n)
            if 0 <= j < len(raw):
                fade = min(1.0, j / 96, (len(raw) - 1 - j) / 96)
                v += scale * raw[j] * (0.5 - 0.5 * math.cos(math.pi * fade))
            x.extend([round(sign * v * 8388608 / 1.62)] * 2)
        y = play([66, 35, 51, 100, 0], x)[14::2]

        def pilot(n):
            return abs(
                sum(
                    v * complex(sine(625, j), math.cos(2 * math.pi * 625 * j / 48000))
                    for j, v in enumerate(y[n : n + 384])
                )
            )

        ref = pilot(3840)
        return [20 * math.log10(pilot(19200 + 384 * i) / ref) for i in range(4)]

    pos, neg = recovery(1), recovery(-1)
    print("Pilot recovery in dB", pos, neg)
    assert pos[0] < neg[0] - 6
    assert max(map(abs, pos[2:] + neg[1:])) < 1

    def level(h, f, t, hz):
        x = [
            round(2000 * math.sin(2 * math.pi * hz * n / 48000))
            for n in range(9600)
            for _ in range(2)
        ]
        y = play([h, f, t, 100, 0], x)[-4800::2]
        return math.sqrt(sum(s * s for s in y) / len(y))

    assert level(100, 50, 50, 1000) > 10 * level(0, 50, 50, 1000)
    assert level(60, 100, 50, 80) > 3 * level(60, 0, 50, 80)
    assert level(60, 50, 100, 4500) > 3 * level(60, 50, 0, 4500)
    # An abrupt tone change must not multiply two independent ramps into a bass boost.
    source = [
        round(900 * math.cos(2 * math.pi * 85 * n / 48000))
        for n in range(9600)
        for _ in range(2)
    ]

    def ramp(start, end):
        state = State()
        result = []
        for i in range(0, len(source), 16):
            p = Params(60, 50, start if i < 16384 else end, 100, 0, 50)
            result.extend(call(proc, state, p, source[i : i + 16]))
        return max(map(abs, result[16384:16928]))

    assert ramp(0, 100) < 1.25 * max(ramp(0, 0), ramp(100, 100))
    # A PULSE-only change must invalidate the cache and ramp. Compare
    # against a fixed centre at the very first 8-frame block and later.
    a, b = State(), State()
    for i in range(0, 4096, 16):
        for state in (a, b):
            call(proc, state, Params(66, 35, 51, 100, 0, 50), src[i:i+16])
    def change(state, pulse_value):
        p = Params(66, 35, 51, 100, 0, pulse_value)
        return [v for i in range(4096, 8192, 16)
                for v in call(proc, state, p, src[i:i+16])]
    delta = [abs(v-w) for v, w in zip(change(a, 100), change(b, 50))]
    assert max(delta[:16]) < 10000 and max(delta[512:]) > 100000

    # Repeated target interruptions must be independent of block partition.
    a, b = State(), State()
    for i in range(1200):
        p = Params(*(rng.randrange(101) for _ in range(4)), rng.randrange(201), rng.randrange(101))
        x = [rng.randrange(-67108864, 67108864) for j in range(32)]
        assert call(proc, a, p, x) == call(proc, b, p, x[:16]) + call(
            proc, b, p, x[16:]
        )
print(
    "PASS HARMONIK FUZZ DMA8/16, headroom, controls, dry delay, silence and legacy identity"
)
