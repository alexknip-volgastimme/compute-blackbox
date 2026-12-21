"""PLATFORM v1 package regression. Run python3 tests/platform_amp.py."""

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
assert blob[32] == 10 and blob[34] & 128
assert struct.unpack_from("<H", blob, 26)[0] == 192
for i in range(10):
    assert blob[88 + 24 * i : 90 + 24 * i] == bytes([8 * i, 8])
fs = 1 << 23
knobs = [40, 50, 50, 50, 50, 0, 50, 50, 1, 0]

with tempfile.TemporaryDirectory() as tmp:
    process, State = module(package, Path(tmp) / "pi32")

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
        assert not any(state[192:])
        return y

    wave = [round(1700000 * math.sin(2 * math.pi * i / 120)) for i in range(4800)]
    assert not any(call(process, State(), Params(*knobs), [fs, -fs] * 8))
    for model, pa, jazz in product(range(3), range(2), range(2)):
        p = knobs.copy()
        p[5], p[8], p[9] = model, pa, jazz
        y = render(wave, p)
        assert y == render(wave, p, 16)
        assert max(y) > 100000
        p[1] = 25
        assert max(abs(2 * b - a) for a, b in zip(y, render(wave, p))) <= 1
        p[1] = 0
        assert not any(render(wave, p))
        p[1] = 50
        if jazz:
            p[8] ^= 1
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
    for k, v in [(8, 0), (9, 1), (5, 1), (5, 2), (9, 0), (8, 1), (5, 0)]:
        p[k] = v
        y = render(wave, p, state=s)
        assert y[63] == 0 and max(abs(i - j) for i, j in zip(y, y[1:])) < fs // 16
    rng = random.Random(1903)
    a, b = State(), State()
    for _ in range(1000):
        p = [
            rng.randrange(top + 1)
            for top in (100, 100, 100, 100, 100, 2, 100, 100, 1, 1)
        ]
        x = [rng.randrange(-8 * fs, 8 * fs) for _ in range(16)]
        assert render(x, p, 8, a) == render(x, p, 16, b)
    assert max(map(abs, render([0] * 48000, knobs, 16, a)[-32:])) < 64
print("PASS PLATFORM PI32 controls, headroom, JAZZ, transitions, tails, DMA8/16")
