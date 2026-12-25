# SPDX-License-Identifier: GPL-3.0-only
"""Chorus BBD, physical regression targets and packed PI32 streaming tests."""
import ctypes as C
import json
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile

from latency_modules import Params, call, module

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "modules/pedal-effects/chorus-bbd.c"
SPEC = json.loads(SRC.with_suffix(".json").read_text())
FS = 1 << 23
DEFAULT = [28, 70, 42, 50, 50, 60, 0, 0, 10, 1, 0, 1]


def params(rate=21, depth=50, manual=50, mix=50, feedback=20, volume=50,
           stereo=0, mode=0, sat=10, clean=0):
    return Params(rate, depth, manual, mix, feedback, volume, stereo, mode, sat, clean)


def render(fn, state, p, x, frames=16):
    assert len(x) % (2*frames) == 0
    out = []
    for i in range(0, len(x), 2*frames):
        out.extend(call(fn, state, p, x[i:i+2*frames]))
    return out


def harmonic(y, hz):
    w = 2*math.pi*hz/48000
    a = sum(v*math.sin(w*i) for i, v in enumerate(y))
    b = sum(v*math.cos(w*i) for i, v in enumerate(y))
    return math.hypot(a, b)*2/len(y)


def level(fn, State, mix, v, hz=1000, sat=10):
    # Black Box voltage reference, H2-H5 over an integer number of cycles.
    x = [round(FS*v/1.62*math.sin(2*math.pi*hz*i/48000))
         for i in range(7680) for _ in range(2)]
    p = params(depth=0, feedback=0, mix=mix, sat=sat)
    y = render(fn, State(), p, x)[-7680::2]
    h = [harmonic(y, hz*k) for k in range(1, 6)]
    return h[0], 100*math.hypot(*h[1:])/h[0]


def verify(fn, State):
    rng = random.Random(3007)
    noise = [rng.randrange(-FS, FS) for _ in range(16384)]
    zeros = [0]*len(noise)
    assert render(fn, State(), params(), zeros) == zeros
    assert render(fn, State(), params(mix=0, clean=1), noise) == noise
    assert render(fn, State(), params(volume=0), noise) == zeros
    p = params(mix=100, stereo=100, feedback=100, depth=100)
    y = render(fn, State(), p, noise)
    assert y == render(fn, State(), p, noise, 8)
    p[9] = 1
    assert y == render(fn, State(), p, noise)  # dry selector cannot move wet
    p[6] = 0
    mono = render(fn, State(), p, noise)
    assert y[::2] == mono[::2] == mono[1::2]
    assert y[::2] != y[1::2]
    p[6] = 100
    s = State()
    render(fn, s, p, noise)
    p[6] = 0
    closed = render(fn, s, p, noise)
    assert closed[512::2] == closed[513::2]
    p[16] = 1
    assert call(fn, s, p, zeros[:16]) == zeros[:16]
    p[16] = 0
    assert render(fn, s, p, zeros) == zeros

    # Adjacent v2 positions between the old marks must move the sound.
    for field in (1, 4, 6):
        p = params(mix=100, stereo=52, feedback=53, depth=54)
        before = render(fn, State(), p, noise)
        p[field] += 1
        assert render(fn, State(), p, noise) != before, field

    # Static endpoints, full line history and no modulation at Depth zero.
    x = [FS//2]*2 + [0]*16382
    for manual, ms in [(0, .2), (50, 9.09), (100, 35.26)]:
        p = params(mix=100, manual=manual, depth=0, feedback=0, sat=0)
        out = render(fn, State(), p, x)
        p[0], p[6] = 100, 100
        assert render(fn, State(), p, x) == out
        peak = max(range(8192), key=lambda i: abs(out[2*i]))
        assert abs(peak-48*ms) < 4, peak
        ratio = harmonic(out[::2], 4000)/harmonic(out[::2], 1000)
        assert (.85 < ratio < 1.05) if manual < 100 else (.49 < ratio < .7)

    # Linear bypass and voltage-calibrated saturation around A01/A02.
    assert level(fn, State, 100, .76, sat=0)[1] < .05
    assert .7 < level(fn, State, 0, .76)[1] < 1.3
    assert 7.5 < level(fn, State, 0, .76, 2500)[1] < 9.5
    a, low = level(fn, State, 100, .303)
    b, high = level(fn, State, 100, .76)
    assert 2 < low < 3.5 and 12 < high < 15 and b/a < 1.7, (low, high)

    # After an excitation both maximum-feedback paths must decay. The
    # colored return attenuates bass relative to the neutral return.
    bass = []
    for mode in (0, 1):
        p = params(mix=100, manual=46, depth=0, feedback=100, mode=mode, sat=0)
        s = State()
        y = render(fn, s, p, x)[::2]
        bass.append(harmonic(y[700:1020], 600)/harmonic(y[700:1020], 3700))
        for _ in range(7):
            tail = render(fn, s, p, zeros)
        assert max(map(abs, tail)) < 10, mode
    assert bass[0] < .8*bass[1], bass

    # Subdivisions, live changes and opposite head phases across ring wrap.
    a, b = State(), State()
    for i in range(512):
        p = params(i%101, i%101, i*7%101, i*13%101, i%101, i*3%101,
                   i*5%101, (i//24)%2, (i//12)%11, i%2)
        p[10], p[11], p[17] = 1, 12 if i > 256 else 1, 250 if i > 256 else 120
        block = noise[i*32:(i+1)*32]
        assert render(fn, a, p, block, 8) == render(fn, b, p, block)
    print("Chorus BBD: levels, time, bandwidth, tails, bypass, stereo, edits and reset OK")


def sweep(fn, State):
    # Sample the packaged left read head after each 16 frames. The 48 kHz
    # ring precedes four u32 counters, followed by the left tap in frames.
    offset = 5120*2 + 4*4
    for rate, depth, manual, limits in [
        (21, 50, 50, (10.45, 11.95)), (21, 100, 50, (11.51, 24.56)),
        (100, 100, 50, (13.44, 17.12)), (21, 100, 100, (43.61, 98.32))
    ]:
        state = State()
        p = params(rate=rate, depth=depth, manual=manual, sat=0)
        data = (C.c_int32*32)()
        values = []
        for _ in range(3900):
            fn(state, p, data, 16)
            values.append((struct.unpack_from("<f", state, offset)[0]+6)/48)
        assert abs(min(values)-limits[0]) < .25, min(values)
        assert abs(max(values)-limits[1]) < .35, max(values)
    print("Depth, Rate and long-range delay anchors OK")


def costs(fn, State):
    totals = []
    for stereo, sat in [(0, 0), (0, 10), (100, 10)]:
        p = params(stereo=stereo, sat=sat)
        s = State()
        count = []
        for i in range(320):
            fn.instructions.value = 0
            call(fn, s, p, [FS//4, -FS//8]*8)
            if i >= 256:
                count.append(fn.instructions.value)
        totals.append(sum(count)/len(count))
        print("PI32 instructions/8 frames, Stereo, Sat, avg, peak:",
              stereo, sat, totals[-1], max(count))
    assert totals[0] < totals[1] < totals[2]


if __name__ == "__main__":
    assert [p["default"] for p in SPEC["parameters"]] == DEFAULT
    assert SPEC["state_bytes"] <= 11*1024
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        so = work/"host.so"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-Wall",
                        "-Wextra", "-Werror", "-ffp-contract=off", "-shared", "-fPIC",
                        "-DLLFX_HEADROOM=1", "-DLLFX_SAMPLE_RATE=48000",
                        "-I"+str(ROOT/"sdk/llfx"), SRC, "-o", so], check=True)
        verify(C.CDLL(str(so)).llfx_process, C.c_uint32*(SPEC["state_bytes"]//4))
        if len(sys.argv) > 1:
            native = module(sys.argv[1], work/"native", count_instructions=True)
            verify(*native)
            sweep(*native)
            costs(*native)
