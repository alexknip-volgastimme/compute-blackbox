# SPDX-License-Identifier: GPL-3.0-or-later
"""PALINDROM DLY audio regressions and optional strict 360 MHz/DMA8 matrix."""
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
import sys
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "modules/pedal-effects/palindrom-dly.c"
SPEC = json.loads(SOURCE.with_suffix(".json").read_text())
BANK = ROOT / "web/modules/pedal-effects-v1"
sys.path.insert(0, str(ROOT / "tools/compumulator"))
from pcm import wav, read

FS = 1 << 23
RAW_OFFSET = 68 + ct.sizeof(ct.c_void_p)


def params(sync_frames=0, **overrides):
    packed, offset = 0, 0
    for field in SPEC["parameters"]:
        packed |= overrides.get(field["name"], field["default"]) << offset
        offset += field["bits"]
    packed |= 1 << offset
    p = bytearray(packed.to_bytes(16, "little") + bytes(112))
    struct.pack_into("<f", p, 24, sync_frames)
    return p


def render(proc, source, p, *, raw=None, block=64, edits=None):
    state = ct.create_string_buffer(SPEC["state_bytes"])
    output = []
    edits = dict(edits or {})
    for i in range(0, len(source) // 2, block):
        p = bytearray(edits.get(i, p))
        sample = source[2*i:2*(i+block)]
        audio = (ct.c_int32 * len(sample))(*sample)
        sidechain = type(audio)(*(sample if raw is None else raw[2*i:2*i+len(sample)]))
        struct.pack_into("P", p, RAW_OFFSET, ct.addressof(sidechain))
        port = (ct.c_uint8 * len(p)).from_buffer_copy(p)
        proc(state, port, audio, len(sample)//2)
        output.extend(audio)
        p[16] = 0
    return output


def pulse(out, center, length, level, hz=1900):
    for i in range(length):
        x = round(level * math.sin(math.pi * i / length)**2 * math.sin(2*math.pi*hz*i/48000))
        at = (center - length//2 + i) * 2
        out[at] += x
        out[at+1] += x


def level(signal, start, end):
    return max(map(abs, signal[2*start:2*end]), default=0)


FLAT = {"WET": 61, "DRY": 0, "LOW CUT": 0, "HIGH CUT": 11100, "MOD DEPTH": 0, "WIDTH": 0}


def verify_host(proc):
    rng = random.Random(49)
    x = [rng.randrange(-8 * FS, 8 * FS) for _ in range(4096)]
    assert render(proc, x, params(WET=0), block=7) == x
    source = [0]*4096
    pulse(source, 200, 80, FS//4)
    source[401] //= 2
    opts = {**FLAT, "TIME": 10, "FEEDBACK": 0, "RETRIG": 0}
    dry = render(proc, source, params(WET=0, DRY=67))
    wet = render(proc, source, params(**{**opts, "WET": 67}))
    unity = render(proc, source, params(**opts))
    both = render(proc, source, params(**{**opts, "WET": 67, "DRY": 67}))
    boost = 10**(6/20)
    assert not any(render(proc, source, params(WET=0, DRY=0)))
    assert max(abs(a-boost*b) for a,b in zip(dry,source)) < 3
    assert max(abs(a-boost*b) for a,b in zip(wet,unity)) < 4
    assert both == [a+b for a,b in zip(dry,wet)]
    for ms in (10, 50, 250, 1200):
        n = ms * 48
        marks = [round(n * f) for f in (.22, .46, .71)]
        x = [0] * (8*n)
        for i, mark in enumerate(marks):
            pulse(x, mark, n//10, FS * (.08 + .06*i))
        for fb in (0, 50, 100):
            y = render(proc, x, params(**FLAT, TIME=ms, FEEDBACK=fb, RETRIG=0))
            assert y[::2] == y[1::2] and not any(y[:2*n]), (ms, fb, "mono and wet-only")
            first = []
            for repeat in (1, 2, 3):
                center = [(repeat+1)*n-1-m if repeat & 1 else repeat*n+m for m in marks]
                peaks = [level(y, p-n//16, p+n//16) for p in center]
                assert peaks == sorted(peaks), (ms, fb, repeat, peaks)
                if repeat == 1:
                    assert min(peaks) > .06*FS
                    first = peaks
                elif fb:
                    for p, initial in zip(peaks, first):
                        assert abs(p/initial - (fb*.01)**(repeat-1)) < .07, (ms, fb, repeat, peaks)
                else:
                    assert max(peaks) <= 2, (ms, fb, repeat, peaks)

    # The chain signal arrives after RAW INPUT and can keep sounding between
    # raw attacks. Fast notes are part of the original phrase.
    n = 2400
    raw_frames = (720, 4080, 15440)
    graph_frames = tuple(t + 80 for t in raw_frames)
    x, raw = [0]*44000, [0]*44000
    for a, g in zip(raw_frames, graph_frames):
        raw[2*a+1] = FS // 8
        pulse(x, g, 72, FS//4)
    flat = {**FLAT, "TIME": 50, "FEEDBACK": 0}
    y = render(proc, x, params(**flat), raw=raw)
    for g, start in zip(graph_frames, (720, 3120, 15440)):
        at = 2 * (start + n) - g
        assert level(y, at-48, at+48) > FS//8, (g, start, at)
    assert y == render(proc, x, params(**flat), raw=raw, block=7)
    off = render(proc, x, params(**flat, RETRIG=0), raw=raw)
    assert y != off == render(proc, x, params(**flat), raw=[0]*len(x))
    assert level(off, 2*n-graph_frames[0]-48, 2*n-graph_frames[0]+48) > FS//8

    # Changing RETRIG on a sustained note must preserve quiet qualification
    # even when more toggles occur before the next boundary than queue entries.
    x = [FS//8, FS//8] * 60000
    on = params(**{**flat, "TIME": 1200})
    off = params(**{**flat, "TIME": 1200}, RETRIG=0)
    edits = {i: on if i % 128 else off for i in range(64, 32000, 64)}
    assert render(proc, x, on, raw=x, edits=edits) == render(proc, x, on, raw=x)

    # A large TIME edit must converge even when attacks keep arriving before
    # the old 1200 ms recording would otherwise finish.
    x, raw = [0]*564000, [0]*564000
    for a in range(1024, 275000, 10000):
        raw[2*a] = FS//8
        pulse(x, a+80, 72, FS//4)
    y = render(proc, x, on, raw=raw, edits={2560: params(**flat)})
    last_echo = a + 2*n - 80
    assert level(y, last_echo-48, last_echo+48) > FS//8

    # Alias rejection and first-pass/feedback filtering.
    n = 2400
    def tone(hz, **extra):
        x = [v for i in range(n) for v in [round(.2*FS*math.sin(2*math.pi*hz*i/48000))]*2] + [0]*(4*n)
        return render(proc, x, params(**{**flat, **extra}))
    def rms(y, repeat):
        a = y[2*(repeat*n+250):2*((repeat+1)*n-250):2]
        return math.sqrt(sum(v*v for v in a)/len(a))
    assert rms(tone(18000), 1) < .005*rms(tone(6000), 1)
    assert rms(tone(70, **{"LOW CUT": 1000}), 1) < .11*rms(tone(70), 1)
    cut = tone(3800, **{"HIGH CUT": 500, "FEEDBACK": 100})
    assert rms(cut, 2) < .2*rms(cut, 1) < .04*rms(tone(3800), 1)
    mono = tone(6000)
    wide = tone(6000, WIDTH=100)
    assert wide[::2] != wide[1::2]
    assert max(abs(l+r-2*m) for l, r, m in zip(wide[::2], wide[1::2], mono[::2])) <= 4
    shapes = [tone(1200, WIDTH=100, **{"MOD DEPTH": 100, "MOD RATE": 140,
                                        "MOD SHAPE": k}) for k in range(3)]
    assert len({tuple(y) for y in shapes}) == 3

    # Check the host Sync frame override directly, plus reset with a full line.
    x = [0]*14000
    pulse(x, 900, 160, FS//4)
    a = params(**flat, sync_frames=1440)
    b = params(**{**flat, "TIME": 30})
    assert render(proc, x, a) == render(proc, x, b)
    reset = params(**{**flat, "TIME": 1200, "FEEDBACK": 100})
    reset[16] = 1
    x = [FS//4, FS//3]*57600 + [0]*120000
    y = render(proc, x, params(TIME=1200, WET=61, DRY=0), edits={57600: reset})
    assert not any(y[2*57600:]), "reset exposed stale history"
    print("PASS host dry, palindrome, feedback, SRC, filters, stereo, mod, RAW INPUT, Sync and reset")


def verify_package(package):
    img = package.read_bytes()
    assert struct.unpack_from("<4s4B", img) == (b"LLFX", 0x82, 1, 4, 1)
    assert struct.unpack_from("<4I", img, 8) == (len(img), int(SPEC["id"], 0), SPEC["version"], 48000)
    assert struct.unpack_from("<H", img, 26)[0] == SPEC["state_bytes"]
    assert img[35] == 0 and img[36:38] == b"\0\0"
    assert img[40:60].split(b"\0")[:2] == [b"PALINDROM DLY", b"DLY"]
    assert struct.unpack_from("<I", img, len(img)-4)[0] == zlib.crc32(img[:-4])
    fields = SPEC["parameters"]
    assert img[32] == len(fields)+1
    i = 68+24*len(fields)
    assert img[i:i+5] == b"TAILS" and img[i+19] == 4
    assert struct.unpack_from("<H", img, i+16)[0] == 1
    for i, field in enumerate(fields):
        d = img[68+24*i:92+24*i]
        assert d[:12].rstrip(b"\0").decode() == field["name"]
        assert struct.unpack_from("<3H", d, 12) == tuple(field[k] for k in ("min", "max", "default"))
    bank = ((68+24*img[32]+int.from_bytes(img[64:68], "little")+15)&~15) + int.from_bytes(img[28:30], "little")
    assert img[bank:bank+8] == b"MPR1\x01\x01\x10" + bytes([len(fields)+1])
    assert img[bank+24:bank+40] == params()[:16]
    print(f"PASS native LLFX header, factory preset and CRC ({len(img)} bytes)")


def strict_cases(module):
    nam_cab = [BANK/"NAM-DUAL.llfx", BANK/"CAB-IR.llfx"]
    yield "empty", [], {}, {}
    yield "factory", [module], {}, {}
    yield "10ms", [module], {"0": {"TIME": 10, "FEEDBACK": 0}}, {}
    yield "50ms", [module], {"0": {"TIME": 50, "FEEDBACK": 50}}, {}
    yield "triangle-max", [module], {"0": {"TIME": 10, "FEEDBACK": 100, "WET": 61, "DRY": 0,
                                          "WIDTH": 100, "MOD DEPTH": 100, "MOD RATE": 140,
                                          "MOD SHAPE": 1}}, {}
    yield "1200ms-max", [module], {"0": {"TIME": 1200, "FEEDBACK": 100, "WET": 61, "DRY": 0,
                                        "WIDTH": 100, "MOD DEPTH": 100, "MOD RATE": 140}}, {
        "tail_frames": 114000, "pcm": [{"start": 110000, "end": 116000, "min_rms": 200}]}
    yield "platform-cabinet", [BANK/"PLATFORM-v1.llfx", BANK/"CABINET.llfx", module], {}, {}
    for name, modules in (("nam-cab-short", [*nam_cab, module]),
                          ("nam-cab-short-schwarzloch", [*nam_cab, module, BANK/"schwarzloch.llfx"])):
        yield name, modules, {"1": {"Long": 0}}, {
            "ir": str(BANK/"ir/Atlanta.llir"), "require_cpu1_jobs": True}
    yield "drive-comp", [BANK/"tommy-od.llfx", BANK/"computressor.llfx", module], {"2": {"TIME": 50}}, {}
    sync_field = next(i for i, field in enumerate(SPEC["parameters"]) if field["name"] == "SYNC")
    yield "time-sync", [module], {"0": {"TIME": 50, "WET": 61, "DRY": 0}}, {
        "mappings": [[21, 0, 0, 10, 450], [22, 0, sync_field+1, 0, 18]], "tail_frames": 80000,
        "events": [
            {"frame": 5200, "cc": 21, "value": 127}, {"frame": 8000, "cc": 22, "value": 21},
            {"frame": 14000, "cc": 22, "value": 106}, {"frame": 20000, "cc": 22, "value": 63},
            {"frame": 32000, "cc": 22, "value": 0}, {"frame": 34000, "cc": 21, "value": 0},
        ]}
    for tails in (0, 1):
        yield f"tails-{tails}", [module], {"0": {"TIME": 50, "FEEDBACK": 100, "WET": 61, "DRY": 0,
                                                "LOW CUT": 0, "HIGH CUT": 11100, "TAILS": tails}}, {
            "mappings": [[21, 0, 8]], "tail_frames": 152000, "events": [
                {"frame": 4064, "cc": 21, "value": 0},
                {"frame": 5000, "expect": {"fx_live.enabled": 0}},
                {"frame": 152000, "cc": 21, "value": 127},
                {"frame": 154000, "expect": {"fx_live.enabled": 1}},
            ]}


def strict_matrix(firmware, module, out, cases, jobs):
    out.mkdir(parents=True, exist_ok=True)
    # Internal PCM fixtures for deterministic checks. The source has a chord,
    # short gaps within a phrase and an isolated soft attack after quiet.
    n = 32000
    x = [0]*(2*n)
    for center, length, hz in ((600, 300, 210), (600, 300, 315), (2050, 430, 220),
                               (3850, 270, 330), (12600, 380, 145), (14100, 500, 220)):
        pulse(x, center, length, FS*.12, hz)
    fixture = out/"phrases.wav"
    wav(fixture, x)
    tail_input = out/"tail-input.wav"
    wav(tail_input, x[:8000])
    max_input = out/"max-input.wav"
    wav(max_input, x[:24000])
    sources = {"tails-0": tail_input, "tails-1": tail_input, "1200ms-max": max_input}

    def run(case):
        name, modules, values, options = case
        mask = (1 << len(modules))-1
        spec = dict(dma=8, modules=[str(f) for f in modules], parameters=values,
                    require_execution=[f.name for f in modules], **options)
        spec["events"] = [{"frame":128, "expect":{"fx_live.enabled":mask}}, *spec.get("events", ())]
        if name == "time-sync":
            edited_at = [e["frame"] for e in spec["events"] if "cc" in e]
            spec["events"] += [{"frame": t+96, "expect": {"fx_live.enabled": 1}} for t in edited_at]
            spec["events"].sort(key=lambda e: e["frame"])
        path = out/f"{name}.json"
        path.write_text(json.dumps(spec, indent=2))
        capture = out/name
        subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict", "--mhz", "360",
                        "--firmware", firmware, "--scenario", path, "--input", sources.get(name, fixture),
                        "--out", capture], check=True)
        r = json.loads((capture/"report.json").read_text())
        before, after = r["before"], r["after"]
        assert not r["failure"] and not r["diagnostics"] and r["mode"] == "strict", name
        assert r["peak_dma_frames"] == r["last_dma_frames"] == 8, name
        assert r["clock_mhz"] == r["capture_clock_mhz"] == 360, name
        assert not any(r[k] for k in ("late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames")), name
        assert r["minimum_slack_us"] > 0 and after["fx_live.enabled"] == mask and not after["llp_missing"], name
        assert before["runtime_deadline_misses"] == after["runtime_deadline_misses"], name
        if name == "time-sync":
            snapshots = {e["frame"]: e["state"] for e in r["events"] if "state" in e}
            for t in edited_at:
                assert 0 < snapshots[t+96]["slot0.budget_frames"] <= 96, t
            keys = [snapshots[t+96]["slot0.budget_key"] for t in edited_at]
            assert keys[0] == keys[4] and len(set(keys[1:4])) == 3
        if name.startswith("nam-"):
            assert after["spl.bound"] and not after["spl.long_on"] and after["nam_lane.jobs"] > before["nam_lane.jobs"]
            for k in ("nam_lane.misses", "spl.misses", "spl.drops", "spl.overruns", "fm1_cpu1_fault.count"):
                assert before[k] == after[k], (name, k)
        if name.startswith("tails-"):
            y = read(capture/"output.wav")
            during = level(y, 5100, 6800)
            assert (during > 4000 if name == "tails-1" else during <= 32), (name, during)
            assert level(y, 148000, 155000) <= 32, name
        print(f"{name}: {r['cpu0_irq_percent']:.2f}% IRQ, "
              f"{r['irq_peak_us']:.2f} µs peak, {r['minimum_slack_us']:.2f} µs slack", flush=True)

    selected = [c for c in strict_cases(module) if not cases or c[0] in cases]
    assert selected and set(cases).issubset({c[0] for c in selected})
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        list(pool.map(run, selected))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, nargs="?")
    parser.add_argument("--firmware", type=Path)
    parser.add_argument("--out", type=Path, default=ROOT/"build/palindrom-strict")
    parser.add_argument("--case", action="append", default=[])
    parser.add_argument("--jobs", type=int, default=3)
    args = parser.parse_args()
    if args.firmware and not args.package:
        parser.error("--firmware requires the packaged LLFX")
    if args.package:
        verify_package(args.package)
    with tempfile.TemporaryDirectory() as tmp:
        shared = Path(tmp)/"palindrom.so"
        subprocess.run([os.getenv("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off",
                        "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC",
                        "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1", "-I", ROOT/"sdk/llfx",
                        SOURCE, "-lm", "-o", shared], check=True)
        proc = ct.CDLL(str(shared)).llfx_process
        proc.restype = None
        verify_host(proc)
    if args.firmware:
        strict_matrix(args.firmware.resolve(), args.package.resolve(), args.out.resolve(), args.case, args.jobs)
