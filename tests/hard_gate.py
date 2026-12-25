# SPDX-License-Identifier: GPL-3.0-only
"""HARD GATE dynamics and RAW INPUT regression at 48 kHz."""
import ctypes as ct
import json
import math
import os
import random
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
STATE = json.loads((ROOT / "modules/pedal-effects/hard-gate.json").read_text())["state_bytes"]
PCM = ct.c_int32


def host(out):
    so = Path(out).resolve() / "gate.so"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC",
                    "-Wall", "-Wextra", "-Werror", "-ffp-contract=off", "-DLLFX_HEADROOM=1",
                    "-DLLFX_SAMPLE_RATE=48000", "-Isdk/llfx", "modules/pedal-effects/hard-gate.c",
                    "firmware/audio/gate.c", "-o", so], cwd=ROOT, check=True)
    return ct.CDLL(str(so))


def render(lib, raw, audio, sens=50, decay=15, state=None, block=8, reset=False):
    if state is None:
        state = ct.create_string_buffer(STATE)
    assert len(raw) == len(audio) and len(raw) % 2 == 0
    port = (ct.c_uint8 * 128)(sens, decay)
    x = (PCM * len(raw))(*raw)
    y = (PCM * len(raw))(*audio)
    for i in range(0, len(raw), 2*block):
        port[16] = reset and not i
        ct.c_void_p.from_buffer(port, 68 + ct.sizeof(ct.c_void_p)).value = ct.addressof(x) + 4*i
        lib.llfx_process(state, port, ct.byref(y, 4*i), min(block, (len(raw)-i)//2))
    return list(y)


FS = 1 << 23
PROBE = 4000000


def probe(lib, levels, sens=50, decay=15, smart=False):
    # Right-only key, garbage in the high byte. The audio path stays loud.
    raw = [v for level in levels for v in (0, (int(level) & 0xffffff) | 0x5a000000)]
    audio = [PROBE, -PROBE//2]*len(levels)
    if smart:
        x = (PCM * len(raw))(*raw)
        y = (PCM * len(audio))(*audio)
        # Manual threshold number 14 = -45 dBFS, AUTO attack/release.
        state = (ct.c_uint32 * 10)(1, 14)
        lib.gate_process(state, x, y, y, len(levels))
    else:
        y = render(lib, raw, audio, sens, decay)
    assert all(abs(l + 2*r) <= 1 for l, r in zip(y[::2], y[1::2]))
    return y[::2]


def timing(lib):
    for sens, db in [(0, -80), (25, -57.5), (50, -45), (75, -32.5), (100, -15)]:
        threshold = FS*10**(db/20)
        assert not any(probe(lib, [threshold*.99]*960, sens))
        assert probe(lib, [threshold*1.01]*960, sens)[-1] == PROBE
        for decay, lo, hi in [(0, .95, 1.05), (15, 5, 8), (30, 12, 16),
                              (50, 25, 35), (75, 65, 80), (100, 145, 151)]:
            y = probe(lib, [threshold*3]*960 + [0]*8000, sens, decay)
            assert y[0] and y[5] == PROBE
            tail = y[960:]
            decision = next(i for i, v in enumerate(tail) if v < PROBE)
            closed = next(i+1 for i, v in enumerate(tail) if v <= PROBE*.001)
            assert decision == 96 and lo <= (closed-decision)/48 <= hi
            assert not any(tail[-128:]) and all(a >= b for a, b in zip(tail, tail[1:]))
            if sens == 50:
                print(f"DECAY {decay}: decision {decision/48:g}, fade {(closed-decision)/48:.3f}, "
                      f"total {closed/48:.3f} ms to -60 dB")
    for smart in (False, True):
        for peak in (48000, 800000):
            y = probe(lib, [0]*48000 + [peak]*4800 + [0]*48000, smart=smart)[48000:]
            onset = next(i for i, v in enumerate(y) if v)
            attack = next(i+1 for i, v in enumerate(y) if v >= PROBE*10**(-1/20))
            decision = next(i for i, v in enumerate(y[4800:]) if v < PROBE)
            closed = next(i+1 for i, v in enumerate(y[4800:]) if v <= PROBE*.001)
            print("Smart" if smart else "Hard", peak, f"detect {onset} frames, -1 dB "
                  f"{attack/48:.3f} ms, first frame {20*math.log10(y[0]/PROBE):.2f} dB, "
                  f"decision {decision/48:.3f} ms, -60 dB {closed/48:.3f} ms")
            assert onset == 0 and not any(y[-128:])
            if not smart:
                assert 4 <= attack <= 13 and closed < 400


def dynamics(lib):
    rng = random.Random(365)
    noise = [rng.randint(-7000, 7000) + 6000*math.sin(math.tau*50*i/48000)
             + 4000*math.sin(math.tau*100*i/48000) for i in range(48000)]
    assert not any(probe(lib, noise))
    for hz in (30.87, 41.20, 46.25, 55, 61.74, 65.41, 73.42, 82.41, 110, 440, 2000):
        tone = [math.sin(math.tau*hz*i/48000) for i in range(48000)]
        y = probe(lib, [48000*x for x in tone], decay=0)
        assert min(y[480:]) == PROBE, hz
        y = probe(lib, [80000*x*(1-i/48000) for i, x in enumerate(tone)], decay=0)
        assert min(y[480:30000]) == PROBE and not any(y[-960:]), hz
        assert all(a >= b for a, b in zip(y[480:], y[481:])), hz
    for hz in (30.87, 41.20, 46.25, 61.74, 65.41, 73.42, 82.41, 110, 130, 220):
        for harmonic in (.5, .6, .7, 1.):
            phase = math.tau*hz/48000
            tone = [math.sin(i*phase) + harmonic*math.sin(2*i*phase) for i in range(9600)]
            for peak in (48000, 150000, 509536):
                scale = peak / max(tone)
                y = probe(lib, [x*scale for x in tone], decay=0)
                assert min(y[480:]) == PROBE, (hz, harmonic, peak)
    # Damp a palm-muted note in 3 ms, then leave hum on the input.
    palm = [400000*math.cos(math.tau*82.41*i/48000)*min(1, (1104-i)/144)
            for i in range(1104)]
    y = probe(lib, palm + noise)
    assert min(y[24:960]) == PROBE and not any(y[1104+720:])
    end = next(i+1 for i, v in enumerate(y[1104:]) if v <= .001*PROBE)
    print(f"Palm mute after 3 ms damping: {end/48:.3f} ms to -60 dB")
    # Same residual at 17% of threshold. A soft descent through the
    # hysteresis band must not take the abrupt-mute shortcut.
    for bridge, wait in (([], 96), ([30000]*8, 384), ([19000]*8, 768)):
        y = probe(lib, [800000]*240 + bridge + [8000]*1200)
        assert next(i for i, v in enumerate(y[240:]) if v < PROBE) == wait + (8 if wait == 384 else 0)
    # Sixteenths and sixteenth-note triplets at 240 BPM.
    for beat in (3000, 2000):
        y = probe(lib, ([800000]*240 + [0]*(beat-240))*32)
        assert y[5::beat] == [PROBE]*32 and not any(y[beat-1::beat])
    y = probe(lib, [800000]*240 + [0]*240 + [800000]*240)
    assert PROBE*.4 < y[479] < y[480] < PROBE*.8 and y[485] == PROBE
    # Control edits change the decision and slope without resetting the ramp.
    state = ct.create_string_buffer(STATE)
    def run(s, d, n, reset=False):
        return render(lib, [60000, -60000]*n, [PROBE]*2*n, s, d, state, reset=reset)[::2]
    assert run(50, 100, 24)[-1] == PROBE
    fading = run(100, 100, 600)
    assert 0 < fading[-1] < PROBE
    faster = run(100, 0, 60)
    assert fading[-1] > faster[0] > faster[-1] == 0
    assert run(0, 15, 16)[-1] == PROBE and not any(run(100, 15, 32, True))
    # Change SENS partway through the first envelope tick after a reset.
    def mid_tick(seed):
        old = ct.create_string_buffer(bytes([seed])*STATE, STATE)
        render(lib, [0]*14 + [60000]*2, [PROBE]*16, 50, 0, old, reset=True)
        return render(lib, [0]*1400, [PROBE]*1400, 100, 0, old)
    edited = mid_tick(0)
    assert edited == mid_tick(255) and edited[2*480] > 0 and not any(edited[-128:])
    loud = [(8*FS)-1, -8*FS]*1200
    assert render(lib, [-800000, 800000]*1200, loud)[12:] == loud[12:]
    assert not any(render(lib, [8000]*2400, loud))
    assert not any(render(lib, [0]*2400, loud))


def parity(lib, package, out, di):
    from pi32_model import translate
    blob = Path(package).read_bytes()
    assert blob[32] == 2 and blob[116:120] == b"LMD1" and blob[125] & 2
    for i, (name, default) in enumerate(((b"SENS", 50), (b"DECAY", 15))):
        desc = struct.unpack_from("<12sHHHBBBBH", blob, 68+24*i)
        assert desc == (name.ljust(12, b"\0"), 0, 100, default, 1, 0, 8*i, 8, 0)
    start = (68 + 24*blob[32] + int.from_bytes(blob[64:68], "little") + 15) & ~15
    size = int.from_bytes(blob[28:30], "little")
    entry = int.from_bytes(blob[30:32], "little")
    native = translate(blob[start:start+size], entry, out, STATE, 128,
                       raw_input=True, raw_input_offset=68)
    native.llfx_process = native.process
    raw = ([2000000, -400000]*215 + [5200, -7300]*451 + [0]*256)*12
    if di:
        sys.path.insert(0, str(ROOT / "tools/compumulator"))
        import pcm
        dry = pcm.read(di).tolist()
        raw += dry
        for smart in (False, True):
            gain = probe(lib, dry[::2], smart=smart)
            print("Smart" if smart else "Hard", "DI frames", len(gain),
                  "openings", sum(a == 0 < b for a, b in zip([0]+gain, gain)),
                  "silent frames", gain.count(0))
    audio = [3500123, -1200001]*(len(raw)//2)
    for s, d in ((0, 0), (50, 15), (75, 50), (100, 100)):
        ref = render(lib, raw, audio, s, d)
        for block in (8, 16):
            y = render(native, raw, audio, s, d, block=block)
            assert y == ref, (s, d, block, next(
                (i, a, b) for i, (a, b) in enumerate(zip(y, ref)) if a != b))
        print(s, d, len(ref)//2, "frames exact PI32/host, DMA8/16,",
              sum(a == 0 < b for a, b in zip(ref[::2], ref[2::2])), "reopens")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        lib = host(work)
        timing(lib)
        dynamics(lib)
        parity(lib, sys.argv[1], Path(work), sys.argv[2] if len(sys.argv) > 2 else None)
