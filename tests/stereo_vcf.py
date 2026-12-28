"""STEREO VCF audio, control timeline and packaged PI32 regression."""
import argparse
import csv
import ctypes as C
import json
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import tempfile

SRC = Path("modules/pedal-effects/stereo-vcf.c")
SPEC = json.loads(SRC.with_suffix(".json").read_text())
FS = 1 << 23
RAW = 68 + C.sizeof(C.c_void_p)
Port = C.c_uint8 * (RAW + C.sizeof(C.c_void_p))
State = C.c_uint32 * (SPEC["state_bytes"] // 4)


def port(cut=120, res=30, env=0, mode=0, depth=0, rate=50, shape=0,
         width=0, dry=0, wet=100, sync=0, div=3, bpm=120):
    p = Port(cut, res, env+100, mode, depth, rate, shape, width, dry, wet, sync, div)
    p[17] = bpm
    return p


def render(fn, p, x, raw=None, block=16, state=None):
    s = state if state is not None else State()
    data = (C.c_int32 * len(x))(*x)
    rx = (C.c_int32 * len(x))(*raw) if raw is not None else None
    ptr = C.c_void_p.from_buffer(p, RAW)
    for i in range(0, len(x), 2*block):
        ptr.value = C.addressof(rx) + i*4 if rx is not None else None
        fn(s, p, C.byref(data, i*4), min(block, (len(x)-i)//2))
    ptr.value = None
    return list(data)


def response(fn):
    rows = []
    labels = SPEC["parameters"][0]["choices"]
    assert len(set(labels)) == 201
    for i, label in enumerate(labels):
        assert abs(float(label.split()[0])-20*1000**(i/200)) <= .5
    # Compare measured small-signal gain with independent bilinear prototypes.
    fc = 20*1000**.6
    for mode, name in enumerate(("LP24", "LP12", "BP", "HP")):
        for res in (0, 50, 100):
            k0 = 1/math.sqrt(10) if not mode else .1
            k = k0+(math.sqrt(2)-k0)*(1-res/100)**2
            gains = []
            for hz in (150, 600, 1260, 2400, 4800):
                w = math.tan(math.pi*hz/48000)/math.tan(math.pi*fc/48000)
                h = (1, 1, w, w*w)[mode]/math.hypot(1-w*w, k*w)
                if not mode:
                    h *= h
                x = [round(240000*math.sin(math.tau*hz*i/48000)) for i in range(4800)]
                y = render(fn, port(res=res, mode=mode), [v for a in x for v in (a, 0)])
                assert not any(y[1::2])
                gain = 10*math.log10(sum(v*v for v in y[4800::2])/sum(v*v for v in x[2400:]))
                assert abs(gain-20*math.log10(h)) < .1, (name, res, hz, gain, h)
                gains.append(round(gain, 2))
                rows.append((name, res, hz, gain))
            print(name, res, "dB at 150/600/1260/2400/4800 Hz", gains)
    return rows


def modulation(fn):
    # Observe the two log-frequency targets at 3 kHz before the coefficient ramp.
    def pitches(p, n, raw=None, audio=None):
        s = State()
        a = (C.c_float * len(s)).from_buffer(s)
        out = []
        for i in range(n):
            render(fn, p, audio or [0]*32, raw, state=s)
            out.append((a[13], a[27]))
        return out

    for shape in range(5):
        for sync, period in ((0, 150), (1, 180)):
            p = port(cut=100, depth=80, rate=100, shape=shape, width=100,
                     sync=sync, div=6, bpm=125)
            left, right = zip(*pitches(p, period*5))
            assert max(left)-min(left) > 1
            for i in range(1, len(left)-period//2):
                if i % period and (i+period//2) % period:
                    assert abs(left[i]-right[i+period//2]) < .001, (shape, sync, i)
            if shape == 0:
                assert left[1] < left[period//2] > left[period-1]
            elif shape < 3:
                assert (left[1] < left[period-1]) == (shape == 1)
            elif shape == 3:
                assert len(set(left[:period-1])) == 1 and len(set(left)) >= 4
            else:
                assert max(abs(a-b) for a, b in zip(left, left[1:])) < .1
            p[7] = 0
            assert all(l == r for l, r in pitches(p, period*2))

    for div in range(1, 19):
        p = port(depth=50, shape=1, sync=1, div=div)
        s = State()
        for bpm in (60, 180):
            p[17] = bpm
            render(fn, p, [0]*8192, state=s)
            expected = bpm/240 * (1, 1.5, 2/3)[(div-1)//6] * 2**((div-1)%6)
            assert abs(C.c_float.from_buffer(s, 4*35).value-expected) < .0001

    # A preceding effect can change the graph samples but cannot drive ENV.
    raw = [0, 0xa5c00000]*16
    clean = [0, -FS//2]*16
    audio = [FS//4, -FS//8]*16
    def track(env, depth, rx, x):
        return pitches(port(cut=100, env=env, depth=depth, shape=0), 96, rx, x)
    base = track(0, 0, raw, audio)
    up = track(50, 0, raw, audio)
    down = track(-50, 0, raw, audio)
    assert up == track(50, 0, clean, None) == track(50, 0, [-FS//2, 0]*16, audio)
    assert base == track(50, 0, None, audio) == track(0, 0, None, None)
    assert up[-1][0] > base[-1][0] > down[-1][0]
    assert all(l == r for l, r in up)
    lfo, both = track(0, 25, raw, audio), track(50, 25, raw, audio)
    assert all(abs(u[0]+l[0]-b[0]-v[0]) < .00001 for u,l,b,v in zip(up,lfo,base,both))


def audio_checks(fn):
    rng = random.Random(426)
    x = [rng.randrange(-FS, FS) for _ in range(8192)]
    wet = render(fn, port(), x)
    assert wet == render(fn, port(rate=100, width=100, shape=4, sync=1), x, x)
    for dry, level in ((0, 0), (100, 0), (200, 0), (0, 200), (100, 100), (200, 200)):
        y = render(fn, port(dry=dry, wet=level), x)
        assert max(abs(v-(dry*a+level*b)/100) for v,a,b in zip(y,x,wet)) <= 4
    for mode in range(4):
        impulse = [FS//2, 0]+[0]*30
        assert render(fn, port(cut=200, mode=mode), impulse)[0] != 0
        for cut in (0, 200):
            p = port(cut, 100, -100, mode, 100, 100, 4, 100)
            s = State()
            y = render(fn, p, x, x, state=s)
            assert y == render(fn, p, x, x, 8)
            assert max(map(abs, y)) <= FS
            tail = render(fn, p, [0]*192000, state=s)
            assert max(map(abs, tail[-960:])) < 16
            p[16] = 1
            assert render(fn, p, impulse, state=s) == render(fn, p, impulse)
    print("RAW isolation, ENV + LFO, 18 divisions, stereo phase, levels, latency and limits OK")


def parity(host, path, tmp):
    from pi32_model import translate
    blob = Path(path).read_bytes()
    size, code, entry = struct.unpack_from("<HHH", blob, 26)
    assert size == C.sizeof(State) and blob[33] == 2 and not any(blob[35:38])
    start = (68+24*blob[32]+int.from_bytes(blob[64:68], "little")+15) & ~15
    model = translate(blob[start:start+code], entry, tmp, size, C.sizeof(Port),
                      raw_input=True, raw_input_offset=68, count_instructions=True)
    count = C.c_uint.in_dll(model, "instruction_count")
    rng = random.Random(532)
    for mode in range(4):
        costs = []
        for shape in range(5):
            p = port(100, 100, 65, mode, 100, 100, shape, 100, 30, 120, 1, 12, 240)
            x = [rng.randrange(-FS, FS) for _ in range(8192)]
            raw = [rng.randrange(-FS, FS) for _ in x]
            ref = render(host, p, x, raw)
            for block in (8, 16):
                y = render(model.process, p, x, raw, block)
                assert y == ref, (mode, shape, block, next(
                    (i,a,b) for i,(a,b) in enumerate(zip(ref,y)) if a != b))
            s = State()
            for i in range(64):
                count.value = 0
                render(model.process, p, x[:16], raw[:16], 8, s)
                costs.append(count.value)
        assert render(model.process, port(cut=200, mode=mode), [FS//2, 0]+[0]*14)[0]
        print("Exact RAW PI32/host, mode", mode, "instructions/DMA8 mean/peak",
              round(sum(costs)/len(costs)), max(costs))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", nargs="?", type=Path)
    parser.add_argument("--response-csv", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        lib = Path(work)/"vcf.so"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-Wall", "-Wextra",
                        "-Werror", "-ffp-contract=off", "-shared", "-fPIC", "-DLLFX_HEADROOM=1",
                        "-DLLFX_SAMPLE_RATE=48000", "-Isdk/llfx", SRC, "-o", lib], check=True)
        host = C.CDLL(str(lib)).llfx_process
        rows = response(host)
        if args.response_csv:
            args.response_csv.parent.mkdir(parents=True, exist_ok=True)
            with args.response_csv.open("w", newline="") as stream:
                writer = csv.writer(stream)
                writer.writerow(("type", "res", "frequency_hz", "gain_db"))
                writer.writerows(rows)
        modulation(host)
        audio_checks(host)
        if args.package:
            parity(host, args.package, Path(work))
