"""PLATFORM v1 package regression. Run python3 tests/platform_amp.py."""

import ctypes as ct
from itertools import product
import math
from pathlib import Path
import random
import struct
import tempfile

from latency_modules import module, call, Params

package = Path("web/modules/pedal-effects-v1/PLATFORM-v1.llfx")
blob = package.read_bytes()
assert blob == Path("build/modules/pedal-effects/platform.llfx").read_bytes()
assert blob[32] == 11 and blob[34] & 128
assert struct.unpack_from("<H", blob, 26)[0] == 208
assert struct.unpack_from("<H", blob, 36)[0] == 0
for i in range(11):
    assert blob[88 + 24 * i : 90 + 24 * i] == bytes([8 * i, 8])
fs = 1 << 23
knobs = [40, 50, 50, 50, 50, 0, 50, 50, 0, 0, 0]

with tempfile.TemporaryDirectory() as tmp:
    process, State = module(package, Path(tmp) / "pi32")

    # Observe the actual pi32v2 return register through the instruction model.
    unchanged = 0xffffffff
    for n in (8, 16):
        pcm = (ct.c_int32 * (2*n))()
        p = Params(*knobs)
        s = State()
        def block():
            return process(s, p, pcm, n)

        assert block() == unchanged
        for index, value, latency in [(10,1,5), (8,1,unchanged), (9,1,0),
                                      (9,0,5), (10,0,0)]:
            p[index] = value
            assert [block() for _ in range(64//n)] == [unchanged]*(64//n)
            assert block() == latency
            assert all(block() == unchanged for _ in range(64//n))
        p[10] = 1
        assert process(State(), p, pcm, n) == 5
        p[9] = 1
        assert process(State(), p, pcm, n) == unchanged

    def render(x, p=knobs, n=8, state=None):
        state = State() if state is None else state
        y = []
        params = Params(*p)
        for i in range(0, len(x), n):
            pcm = [v for a in x[i : i + n] for v in (a, a)]
            out = call(process, state, params, pcm)
            assert out[::2] == out[1::2]
            assert all(-8 * fs <= v < 8 * fs for v in out)
            y.extend(out[::2])
        assert not any(state[208:])
        return y

    wave = [round(1700000 * math.sin(2 * math.pi * i / 120)) for i in range(4800)]
    assert not any(call(process, State(), Params(*knobs), [fs, -fs] * 8))

    def harmonics(gain, volts, oversample):
        # 400 Hz, PA off. Check weak notes separately from chord peaks.
        p = knobs.copy()
        p[0], p[10] = gain, oversample
        period = [round(fs * volts / 1.62 * math.sin(math.tau * i / 120)) for i in range(120)]
        y = render(period * 80, p)[-120:]
        def magnitude(h):
            angle = math.tau * h / 120
            return math.hypot(sum(v * math.sin(i * angle) for i, v in enumerate(y)),
                              sum(v * math.cos(i * angle) for i, v in enumerate(y)))
        fundamental = magnitude(1)
        thd = math.hypot(*(magnitude(h) for h in range(2, 13))) / fundamental
        return thd, magnitude(3) / fundamental

    for oversample in (0, 1):
        assert harmonics(20, .24, oversample)[0] < .02
        assert .02 < harmonics(40, .24, oversample)[0] < .035
        assert .20 < harmonics(70, .24, oversample)[0] < .35
        assert .35 < harmonics(100, .24, oversample)[0] < .49
        # At full drive the PA switch should preserve sustained RMS level.
        hot = knobs.copy()
        hot[0], hot[10] = 100, oversample
        bypass = render(wave, hot)[2400:]
        hot[8] = 1
        power = render(wave, hot)[2400:]
        assert abs(10 * math.log10(sum(v*v for v in bypass) / sum(v*v for v in power))) < .5
        # A chord peak alone missed the loss of crunch on a quiet note.
        # Check both 60 mV attacks and the much quieter sustain with PA off.
        assert .065 < harmonics(70, .06, oversample)[0] < .10
        assert .28 < harmonics(80, .06, oversample)[0] < .37
        assert .39 < harmonics(100, .06, oversample)[0] < .47
        assert harmonics(60, .012, oversample)[0] < .015
        thd, third = harmonics(90, .012, oversample)
        assert .19 < thd < .28 and third > .18
        thd, third = harmonics(100, .005, oversample)
        assert .20 < thd < .31 and third > .19
        assert harmonics(100, .001, oversample)[0] < .02

        # Turn the live control up and down without restarting the amp.
        # A quiet held note must reach the same waveform as a fresh start.
        note = [round(fs * .012 / 1.62 * math.sin(math.tau * i / 120)) for i in range(120)]
        p = knobs.copy()
        p[10] = oversample
        state = State()
        for gain in (40, 100, 40, 90):
            p[0] = gain
            out = render(note * 120, p, state=state)
            fresh = render(note * 120, p)
            assert max(abs(a - b) for a, b in zip(out[-120:], fresh[-120:])) < 256

    # At high gain the 2X path must not bypass the clipped signal with
    # a large high-frequency component of the interpolation residual.
    p = knobs.copy()
    p[0], p[10] = 100, 1
    for hz in (17000, 20000):
        treble = [round(fs * math.sin(math.tau * hz * i / 48000)) for i in range(4800)]
        assert max(map(abs, render(treble, p))) < fs // 4

    # No dummy alignment in native or JAZZ. In 2X, the linear response
    # passes through the five-frame delay before its first large sample.
    impulse = [10000] + [0] * 31
    for model, pa, jazz, os in product(range(3), range(2), range(2), range(2)):
        p = knobs.copy()
        p[5], p[8], p[9], p[10] = model, pa, jazz, os
        if model == 0:
            onset = render(impulse, p)
            lag = 5 if os and not jazz else 0
            assert abs(onset[lag]) > 100
            assert all(abs(x) <= 1 for x in onset[:lag])
        y = render(wave, p)
        for index in (6, 7):
            varied = p.copy()
            varied[index] = 100
            extreme = render(wave, varied)
            varied[index] = 0
            if not pa or jazz:
                assert extreme == y == render(wave, varied)
            else:
                assert extreme != y and render(wave, varied) != y
        assert y == render(wave, p, 16)
        assert max(y) > 100000
        p[1] = 25
        assert max(abs(2 * b - a) for a, b in zip(y, render(wave, p))) <= 1
        p[1] = 0
        assert not any(render(wave, p))
        p[1] = 50
        if jazz:
            p[8] ^= 1
            p[10] ^= 1
            assert y == render(wave, p)
            assert (
                max(abs(b - 2 * a) for a, b in zip(y, render([2 * i for i in wave], p)))
                <= 1
            )
        for b, m, t in product((0, 100), repeat=3):
            p[2:5] = [b, m, t]
            out = render([fs * 7] + [0] * 23999, p, 16)
            assert max(map(abs, out[-32:])) < 100

    hot = knobs.copy()
    hot[9] = 1
    wide = render([10 * x for x in wave], hot)
    assert max(map(abs, wide)) > fs
    assert (
        max(abs(2 * a - b) for a, b in zip(wide, render([20 * x for x in wave], hot)))
        <= 1
    )
    # Check saturation at both signed guard-bit endpoints.
    hot[1] = 100
    rail = render([32 * x for x in wave], hot)
    assert max(rail) == 8 * fs - 1 and min(rail) == -8 * fs
    # Hold a low-frequency tone across real discrete changes. At each
    # transition the outgoing sample reaches zero before state replacement.
    s = State()
    p = knobs.copy()
    render(wave, p, state=s)
    for k, v in [(10, 1), (8, 1), (10, 0), (9, 1), (5, 1), (5, 2), (9, 0), (8, 0), (5, 0)]:
        p[k] = v
        y = render(wave, p, state=s)
        assert y[63] == 0 and max(abs(i - j) for i, j in zip(y, y[1:])) < fs // 16
    # Hidden controls must never cause a fade, reset or filter change.
    for jazz in (0, 1):
        a, b = State(), State()
        p = knobs.copy()
        p[9] = jazz
        for value in (0, 100, 0):
            varied = p.copy()
            varied[6:8] = [value, 100 - value]
            if jazz:
                varied[8] = varied[10] = int(bool(value))
            assert render(wave, p, 8, a) == render(wave, varied, 8, b)
    rng = random.Random(1903)
    a, b = State(), State()
    for _ in range(1000):
        p = [
            rng.randrange(top + 1)
            for top in (100, 100, 100, 100, 100, 2, 100, 100, 1, 1, 1)
        ]
        x = [rng.randrange(-8 * fs, 8 * fs) for _ in range(16)]
        assert render(x, p, 8, a) == render(x, p, 16, b)
    assert max(map(abs, render([0] * 48000, knobs, 16, a)[-32:])) < 64
print("PASS PLATFORM PI32 controls, headroom, JAZZ, transitions, tails, DMA8/16")
