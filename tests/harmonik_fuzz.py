"""Packaged PI32 regression including the archived PERCOLATOR identity."""

import hashlib
import math
import random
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
assert struct.unpack_from("<II", package.read_bytes(), 12) == (0x484B4631, 1)
with tempfile.TemporaryDirectory() as work:
    proc, State = module(package, Path(work) / "model", True)

    def play(knobs, src, size=8):
        s = State()
        p = Params(*knobs)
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
            p = Params(60, 50, start if i < 16384 else end, 100, 0)
            result.extend(call(proc, state, p, source[i : i + 16]))
        return max(map(abs, result[16384:16928]))

    assert ramp(0, 100) < 1.25 * max(ramp(0, 0), ramp(100, 100))
    # Repeated target interruptions must be independent of block partition.
    a, b = State(), State()
    for i in range(1200):
        p = Params(*(rng.randrange(101) for _ in range(4)), rng.randrange(201))
        x = [rng.randrange(-67108864, 67108864) for j in range(32)]
        assert call(proc, a, p, x) == call(proc, b, p, x[:16]) + call(
            proc, b, p, x[16:]
        )
print(
    "PASS HARMONIK FUZZ DMA8/16, headroom, controls, dry delay, silence and legacy identity"
)
