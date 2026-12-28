# SPDX-License-Identifier: GPL-3.0-or-later
"""SCHIM DLY host, native and optional strict firmware checks."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import ctypes as ct
import json
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import tempfile
import zlib

from palindrom_dly import BANK, FS, RAW_OFFSET, ROOT, level, pulse, read, wav

SOURCE = ROOT / "modules/pedal-effects/schim-dly.c"
SPEC = json.loads(SOURCE.with_suffix(".json").read_text())


def strict(firmware, module, out, selected=()):
    out.mkdir(parents=True, exist_ok=True)
    source = [0]*48000
    for at, hz in ((500, 220), (500, 330), (2300, 175), (7100, 247), (11100, 294)):
        pulse(source, at, 640, FS*.13, hz)
    wav(out/"phrase.wav", source)
    wav(out/"short.wav", source[:8000])

    def run(case):
        name, modules, dma, overrides, options = case
        mask = (1 << len(modules))-1
        spec = dict(dma=dma, modules=list(map(str, modules)), parameters=overrides,
                    require_execution=[p.name for p in modules], **options)
        spec.setdefault("events", []).insert(0, {"frame":128, "expect":{"fx_live.enabled":mask}})
        path = out/f"{name}.json"
        path.write_text(json.dumps(spec, indent=2))
        dest = out/name
        with (out/f"{name}.log").open("w") as log:
            subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict", "--mhz", "360",
                            "--firmware", firmware, "--elf", firmware.with_name("compute.elf"),
                            "--scenario", path, "--input", out/("short.wav" if name.startswith("tails") else "phrase.wav"), "--out", dest],
                           check=True, stdout=log, stderr=subprocess.STDOUT)
        r = json.loads((dest/"report.json").read_text())
        print(f"{name} IRQ {r['cpu0_irq_percent']:.2f}% peak {r['irq_peak_us']:.2f} us "
              f"slack {r['minimum_slack_us']:.2f} us DMA {r['last_dma_frames']}", flush=True)
        a, b = r["before"], r["after"]
        assert not r["failure"] and not r["diagnostics"] and r["mode"] == "strict", name
        assert r["peak_dma_frames"] == r["last_dma_frames"] == 8, name
        assert r["clock_mhz"] == r["capture_clock_mhz"] == 360, name
        assert not any(r[k] for k in ("late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames")), name
        assert r["minimum_slack_us"] > 0 and b["fx_live.enabled"] == mask and not b["llp_missing"], name
        assert a["runtime_deadline_misses"] == b["runtime_deadline_misses"], name
        if module in modules:
            crc = int.from_bytes(module.read_bytes()[-4:], "little")
            assert b[f"slot{modules.index(module)}.crc"] == crc, name
        if name == "edits":
            assert a["slot0.budget_key"] != b["slot0.budget_key"]
        if name.startswith("tails"):
            y = read(dest/"output.wav")
            during = level(y, 5100, 6800)
            assert (during > 4000 if name == "tails-1" else during <= 32), (name, during)
            assert level(y, 74000, 80000) <= 32, name
        if name.startswith("nam"):
            assert b["spl.bound"] and not b["spl.long_on"] and b["nam_lane.jobs"] > a["nam_lane.jobs"]
            for key in ("nam_lane.misses", "spl.misses", "spl.drops", "spl.overruns", "fm1_cpu1_fault.count"):
                assert a[key] == b[key], (name, key)

    def cases():
        for dma in (8, "minimal"):
            for name, modules in (("empty", []), ("palindrom", [BANK/"palindrom-dly.llfx"]),
                                  ("digital", [BANK/"ddly.llfx"]), ("schim", [module])):
                yield f"{name}-{dma}", modules, dma, {}, {}
                if modules:
                    yield f"nam-{name}-{dma}", [BANK/"NAM-DUAL.llfx", BANK/"CAB-IR.llfx", *modules], dma, {
                        "1":{"Long":0}}, {"ir":str(BANK/"ir/Atlanta.llir"), "require_cpu1_jobs":True}

            extreme = dict(TIME=10, PITCH=0, REVERSE=0, FEEDBACK=100, WET=61, DRY=0)
            yield f"nam-slow-{dma}", [BANK/"NAM-DUAL.llfx", BANK/"CAB-IR.llfx", module], dma, {
                "1":{"Long":0}, "2":extreme}, {"ir":str(BANK/"ir/Atlanta.llir"), "require_cpu1_jobs":True}
            yield f"fast-{dma}", [module], dma, {"0":dict(extreme, PITCH=48, REVERSE=1)}, {}
        yield "edits", [module], 8, {"0":dict(extreme, REVERSE=1)}, {
            "mappings":[[21,0,1,0,48], [22,0,2,0,1], [23,0,0,10,80]],
            "events":[{"frame":t, "cc":cc, "value":v} for t,cc,v in (
                (1920,21,127), (3600,22,0), (5400,21,64), (7200,23,127),
                (9000,21,0), (12000,22,127), (14400,23,0), (18000,21,44))]}
        yield "maximum", [module], 8, {"0":dict(extreme, TIME=1200, REVERSE=1)}, {
            "tail_frames":94000, "pcm":[{"start":57600, "end":115200, "min_rms":200}]}
        yield "sync", [module], 8, {"0":{"SYNC":1, "DIVISION":4, "TIME":10}}, {}
        for tails in (0, 1):
            yield f"tails-{tails}", [module], 8, {"0":dict(extreme, TIME=50, PITCH=24, TAILS=tails)}, {
                "mappings":[[21,0,8]], "tail_frames":76000, "events":[
                    {"frame":4064, "cc":21, "value":0},
                    {"frame":5000, "expect":{"fx_live.enabled":0}},
                    {"frame":72000, "cc":21, "value":127},
                    {"frame":74000, "expect":{"fx_live.enabled":1}}]}

    jobs = [case for case in cases() if not selected or case[0] in selected]
    names = {case[0] for case in jobs}
    assert set(selected) <= names
    with ThreadPoolExecutor(max_workers=3) as pool:
        list(pool.map(run, jobs))
    # 1/8 @ 120 BPM is the same 250 ms as Factory Default.
    if {"sync", "schim-8"} <= names:
        assert read(out/"sync/output.wav") == read(out/"schim-8/output.wav")


def params(time=250, pitch=12, reverse=1, feedback=35, wet=52, dry=61, retrig=1, sync_frames=0):
    p = bytearray(128)
    struct.pack_into("<H8B", p, 0, time, pitch+24, reverse, feedback, wet, dry, retrig, 4,
                     3 if sync_frames else 1)
    struct.pack_into("<f", p, 24, sync_frames)
    return p


def render(proc, x, p, *, block=64, raw=None, edits=None):
    state = ct.create_string_buffer(SPEC["state_bytes"])
    result = []
    for i in range(0, len(x)//2, block):
        if edits and i in edits:
            p = edits[i]
        audio = x[2*i:2*(i+block)]
        data = (ct.c_int32 * len(audio))(*audio)
        side = type(data)(*(audio if raw is None else raw[2*i:2*(i+block)]))
        port = bytearray(p)
        struct.pack_into("P", port, RAW_OFFSET, ct.addressof(side))
        proc(state, (ct.c_uint8 * 128).from_buffer(port), data, len(audio)//2)
        result.extend(data)
        p[16] = 0
    return result


def mono(y):
    return [(l+r)*.5 for l, r in zip(y[::2], y[1::2])]


def tone(hz, frames):
    return [v for i in range(frames) for v in [round(.18*FS*math.sin(2*math.pi*i*hz/48000))]*2]


def verify_stereo(proc):
    # Identical mono plucks at the four LFO quadrants and one full turn.
    # A moving side reflection must leave the centre echo on the same beat.
    quarter = 32768
    x = [0]*(2*(4*quarter+2048))
    for j in range(5):
        pulse(x, j*quarter+256, 100, FS//5, 940)
    y = render(proc, x, params(20, 0, 0, 0, 61, 0, 0), block=31)
    centre = mono(y)
    side = [(l-r)*.5 for l, r in zip(y[::2], y[1::2])]
    delays = []
    for j in range(5):
        at = j*quarter
        assert max(abs(centre[at+i]-centre[i]) for i in range(2048)) <= 2
        k = max(range(at, at+2048), key=lambda i: abs(centre[i]))
        assert abs(k-at-1216) < 20 and abs(centre[k]) > FS*.12
        pan = side[k]/centre[k]
        assert abs(pan-(.38, 0, -.38, 0, .38)[j]) < .03, (j, pan)
        tap = max(range(k+240, k+550), key=lambda i: abs(side[i]))
        assert abs(side[tap]) > .5*abs(centre[k]) and abs(centre[tap]) <= 2
        delays.append(tap-k)
    assert 284 <= min(delays) <= 292 and 500 <= max(delays) <= 508, delays
    assert y[:4096] == y[8*quarter:]

    # The live octave starts on the opposite side to the plain echo.
    live = render(proc, x[:8192], params(250, 12, 1, 0, 61, 0))
    onset = next(i for i, v in enumerate(mono(live)) if abs(v) > FS*.005)
    attack = live[2*onset:2*(onset+240)]
    assert max(map(abs, attack[1::2])) > 1.8*max(map(abs, attack[::2]))
    # Include the default reverse repeats. The old static taps nearly
    # cancelled at 440 Hz, although the two PCM streams were unequal.
    wet = render(proc, tone(440, 72000), params(dry=0))
    width = sum((l-r)**2 for l, r in zip(wet[::2], wet[1::2]))
    mid = sum((l+r)**2 for l, r in zip(wet[::2], wet[1::2]))
    assert .20*mid < width < .80*mid, (width, mid)
    print(f"PASS stereo pan, spread {min(delays)/48:.2f}–{max(delays)/48:.2f} ms, "
          f"wet side/mid {10*math.log10(width/mid):.2f} dB")


def verify_host(proc):
    verify_stereo(proc)
    rng = random.Random(490)
    x = [rng.randrange(-8*FS, 8*FS) for _ in range(4096)]
    assert render(proc, x, params(wet=0), block=7) == x
    assert not any(render(proc, x, params(wet=0, dry=0)))
    wet = dict(wet=61, dry=0, feedback=0, retrig=0)
    # No direct dry or echo in this window. The pitch must be audible
    # immediately, regardless of TIME or the direction of later repeats.
    n = 12000
    x = tone(1000, 2*n)
    for st in range(-24, 25):
        a = mono(render(proc, x, params(1200, st, 0, **wet)))
        b = mono(render(proc, x, params(250, st, 1, **wet)))
        assert a[:n] == b[:n], st
        if not st:
            assert not any(a) and max(map(abs, b[n:])) > FS*.12
            continue
        target = 1000*2**(st/12)
        part = a[4800:]
        crossings = [j-v/(w-v) for j, (v, w) in enumerate(zip(part, part[1:])) if v < 0 <= w]
        hz = 48000*(len(crossings)-1)/(crossings[-1]-crossings[0])
        assert abs(hz/target-1) < .003, (st, hz, target)
        for start in range(4800, 2*n, 480):
            assert max(map(abs, a[start:start+480])) > FS*.035, (st, start)
    print("PASS live pitch range, continuous 10 ms windows, independent of TIME/REVERSE")

    # Exercise the actual defaults, including the RAW trigger. +12 used
    # to leave the last 125 ms of every reverse echo silent.
    x = tone(440, 6*n)
    for st in (12, 24):
        y = mono(render(proc, x, params(pitch=st, dry=0, wet=61)))
        first = next(i for i, v in enumerate(y) if abs(v) > FS*.005)
        assert first < 960, first
        floor = min(max(map(abs, y[i:i+960])) for i in range(2400, len(y)-959, 480))
        assert floor > FS*.008, (st, floor)
        print(f"+{st} onset {first/48:.2f} ms, minimum 20 ms peak {floor/FS:.4f} FS")
    edits = {i*3840:params(100, st, i%2, 80, 61, 0)
             for i, st in enumerate((12, -12, 7, 24, 0, -24, 12))}
    changed = render(proc, x, params(), block=8, edits=edits)
    assert changed == render(proc, x, params(), block=16, edits=edits)
    assert max(map(abs, changed)) < FS
    # Adversarial automation must neither pump the anti-alias filters
    # nor resurrect their state when returning from unison in silence.
    x = [FS//4]*2 + [0]*31998
    edits = {8*i:params(1200, 24 if i%2 else -12, 0, **wet) for i in range(2000)}
    y = render(proc, x, params(), block=8, edits=edits)
    assert max(map(abs, y)) < FS and not any(y[16000:])
    x = tone(740, 8000)+[0]*48000
    edits = {2048:params(1200, 0, 0, **wet), 16000:params(1200, 12, 0, **wet)}
    assert not any(render(proc, x, params(1200, 12, 0, **wet), edits=edits)[32000:])
    # Two distinct timestamps distinguish a true reversal from a delayed copy.
    for ms in (10, 250, 800, 1200):
        t = ms*48
        x = [0]*(6*t)
        pulse(x, t//3, 80, FS//4)
        pulse(x, 3*t//4, 80, FS//8)
        for reverse in (0, 1):
            y = render(proc, x, params(ms, 0, reverse, 75, 61, 0, 0))
            assert not any(y[:2*t]) and y[::2] != y[1::2]
            for j in (1, 2):
                at = j*t
                mid = mono(y[2*at:2*(at+t)])
                peak = max(range(t), key=lambda k: abs(mid[k]))
                assert abs(peak - (2*t//3 if reverse and j == 1 else t//3)) < 20, (ms, reverse, peak)
    # A sustained chord must already be shifted before the first echo.
    # Measure both voices, the first echo and regeneration independently.
    def amplitude(part, hz):
        w = 2*math.pi*hz/48000
        return 2*math.hypot(sum(v*math.sin(w*i) for i,v in enumerate(part)),
                            sum(v*math.cos(w*i) for i,v in enumerate(part)))/len(part)

    t = 24000
    x = [int((a+b)*.5) for a,b in zip(tone(320, t), tone(480, t))] + [0]*(6*t)
    for st in (-12, 12):
        for reverse in (0, 1):
            y = mono(render(proc, x, params(500, st, reverse, 80, 61, 0, 0)))
            for f in (320, 480):
                target = f*2**(st/12)
                for j in (0, 1, 2):
                    part = y[j*t+4800:(j+1)*t-2400]
                    wanted = amplitude(part, target)
                    assert wanted > max(FS*.002, 3*amplitude(part, target*1.13)), (st, reverse, j, f, wanted)
    print("PASS stereo dry and wet, order, 10–1200 ms, live chord and pitched returns")
    # RAW sidechain differs from the in-chain input. Reset the recording
    # at frame 960 even when the phrase reaches this slot 600 frames later.
    x = [0]*20000
    pulse(x, 1560, 180, FS*.2)
    raw = [0]*len(x)
    raw[1921] = FS//4
    y = render(proc, x, params(80, 0, 1, 0, 61, 0), raw=raw)
    assert level(y, 7900, 8100) > FS*.12 and level(y, 5900, 6300) < 100
    plain = render(proc, x, params(80, 0, 1, **wet), raw=raw)
    assert level(plain, 5900, 6300) > FS*.12
    assert plain == render(proc, x, params(10, 0, 1, sync_frames=3840, **wet))
    x = [0]*90000
    for at in range(600, 44000, 12000):
        pulse(x, at, 400, FS*.2)
    assert level(render(proc, x, params(1200)), 12000, 42000) > 4000
    reset = params(1200, -24, 1, 100, 61, 0)
    reset[16] = 1
    x = tone(440, 57600)+[0]*130000
    assert not any(render(proc, x, params(1200), edits={57600:reset})[115200:])
    p = params(500, 24, 0, **wet)
    good = level(render(proc, tone(750, 4800), p), 3200, 4600)
    alias = level(render(proc, tone(6000, 4800), p), 3200, 4600)
    assert good > FS*.1 and alias < good*.003, (good, alias)
    # The centre carries the feedback signal. Channel peaks also follow
    # the output pan, which is deliberately independent of regeneration.
    for hz in (5, 800):
        y = render(proc, tone(hz, 9600)+[0]*76800, params(200, 0, 0, 100, 61, 0, 0))
        centre = mono(y)
        first = max(map(abs, centre[12000:16800]))
        last = max(map(abs, centre[40800:45600]))
        assert last < .01*first if hz == 5 else last > .95*first
    # A connected RAW port also exists throughout digital silence.
    impulse = [3*FS//4]*2 + [0]*800000
    for st in (0, 12, -12):
        tail = render(proc, impulse, params(10, st, 0, 100, 61, 0, 0))
        assert not any(tail[-4800:]), (st, max(map(abs, tail[-4800:])))
    print("PASS RAW attack/re-arm, SYNC, reset, HPF and anti-aliasing")


def verify_package(proc, path, work):
    from pi32_model import translate
    img = path.read_bytes()
    assert img[:8] == b"LLFX\x82\x01\x05\x01"
    assert struct.unpack_from("<4I", img, 8) == (len(img), int(SPEC["id"], 0), 3, 48000)
    assert struct.unpack_from("<H", img, 26)[0] == SPEC["state_bytes"]
    assert img[40:60].split(b"\0")[:2] == [b"SCHIM DLY", b"DLY"]
    assert img[32] == 10 and img[35:38] == bytes(3)
    assert [img[68+24*i+19] for i in range(10)] == [1,0,0,0,3,2,0,6,4,12]
    assert zlib.crc32(img[:-4]) == int.from_bytes(img[-4:], "little")
    start = (68+24*img[32]+int.from_bytes(img[64:68],"little")+15)&~15
    size, entry = struct.unpack_from("<HH",img,28)
    assert img[start+size+24:start+size+40] == params()[:16]
    native = translate(img[start:start+size], entry, work, SPEC["state_bytes"], 128,
                       raw_input=True, raw_input_offset=68).process
    x = tone(443, 24000)
    for block in (8, 16):
        edits = {i*3840:params(20, st, i%2, 100, 61, 0) for i, st in enumerate((-24, 24, -7, 0, 12, 5))}
        a = render(proc, x, params(), block=block, edits=edits)
        b = render(native, x, params(), block=block, edits=edits)
        assert a == b, next((i,l,r) for i,(l,r) in enumerate(zip(a,b)) if l!=r)
    print(f"PASS {len(img)} B, factory, CRC and exact PI32/host PCM with RAW, DMA8/16")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--firmware", type=Path)
    parser.add_argument("--case", action="append", default=[])
    parser.add_argument("--out", type=Path, default=ROOT/"build/schim-strict")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        shared = Path(tmp)/"schim.so"
        subprocess.run([os.getenv("CC","cc"), "-std=c11", "-O2", "-ffp-contract=off", "-Wall", "-Wextra",
                        "-Werror", "-shared", "-fPIC", "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1",
                        "-I", ROOT/"sdk/llfx", SOURCE, "-lm", "-o", shared], check=True)
        proc = ct.CDLL(str(shared)).llfx_process
        proc.restype = None
        verify_host(proc)
        verify_package(proc, args.package, Path(tmp))
    if args.firmware:
        strict(args.firmware.resolve(), args.package.resolve(), args.out.resolve(), args.case)
