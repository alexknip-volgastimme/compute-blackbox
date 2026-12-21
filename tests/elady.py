# SPDX-License-Identifier: GPL-3.0-only
"""Streaming and acoustic anchors for the released MISTRESS (ELAD)."""
from pathlib import Path
import random
import struct
import sys
import tempfile
from latency_modules import Params, call, module


def settings(rate=32, span=75, color=50, mix=50, volume=50, mode=0, manual=50, stereo=0):
    return Params(rate, span, color, mix, volume, mode, manual, stereo)


def render(p, data, frames=16, state=None):
    if state is None:
        state = State()
    out = []
    for i in range(0, len(data), 2*frames):
        out.extend(call(fn, state, p, data[i:i+2*frames]))
    return out


def verify():
    rng = random.Random(49000)
    noise = [rng.randrange(-2**21, 2**21) for _ in range(8192)]
    assert render(settings(mix=0), noise) == noise
    wide = [rng.randrange(-2**26, 2**26) for _ in range(512)]
    assert render(settings(mix=0), wide) == wide
    assert not any(render(settings(volume=0), noise))
    # Anti-phase input cancels at the wet send. Only Mix scales the dry pair.
    side = [x for v in noise[::2] for x in (4*v, -4*v)]
    for mix in (25, 50, 75, 100):
        expected = [v*(100-mix)//100 for v in side]
        assert render(settings(mix=mix, stereo=100, color=100), side) == expected
    mono = render(settings(mix=100), noise)
    stereo = render(settings(mix=100, stereo=100), noise)
    assert stereo[::2] == mono[::2] == mono[1::2]
    assert stereo[1::2] != mono[1::2]
    assert stereo == render(settings(mix=100, stereo=100), noise, 8)
    pulse = [2**22]*2 + [0]*2046
    for span, expected in zip(range(0, 101, 25), [38, 105, 168, 238, 296]):
        for manual in [0, 50, 100]:
            p = settings(0, span, 0, 100, 50, 1, manual)
            wet = render(p, pulse)[::2]
            peak = max(range(len(wet)), key=lambda i: abs(wet[i]))
            assert abs(peak-expected*(.8+.004*manual)) < 2 and wet[peak] > 500000
            p[0] = p[7] = 100
            assert render(p, pulse)[1::2] == wet
    s = State()
    p = settings(rate=100, color=100, stereo=100)
    render(p, noise, state=s)
    p[16] = 1
    assert call(fn, s, p, noise[:32]) == call(fn, State(), p, noise[:32])
    p[16] = 0
    assert render(p, pulse[32:], state=s) == render(p, noise[:32]+pulse[32:])[32:]
    for i in range(400):
        p = settings(i%101, i*7%101, 100, 100, 50, (i//70)%2, i*5%101, i*3%101)
        struct.pack_into('<f', p, 28, 12.5)
        call(fn, s, p, noise[i:i+32])
    tail = render(settings(color=100), [0]*96000, state=s)
    assert max(map(abs, tail[-1024:])) < 100
    for width in [0, 100]:
        s = State()
        costs = []
        p = settings(stereo=width)
        for i in range(128):
            fn.instructions.value = 0
            call(fn, s, p, noise[i:i+16])
            if i >= 64:
                costs.append(fn.instructions.value)
        print('MISTRESS PI32 instructions / 8 frames, Stereo, mean, peak:',
              width, sum(costs)/len(costs), max(costs))


with tempfile.TemporaryDirectory() as tmp:
    fn, State = module(sys.argv[1], Path(tmp)/'model', count_instructions=True)
    verify()
