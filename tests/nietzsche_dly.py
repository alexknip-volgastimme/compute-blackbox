# SPDX-License-Identifier: GPL-3.0-or-later
"""Signal and control regressions for the NIETZSCHE DLY synchronous entry."""
import argparse
import ctypes as ct
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
MODULE = ROOT / "modules/pedal-effects/nietzsche-dly"
SPEC = json.loads(MODULE.with_suffix(".json").read_bytes())
FIELDS = {p["name"]: p for p in SPEC["parameters"]}
FS = 1 << 23
RATE = 48000


def time_index(ms):
    return FIELDS["TIME"]["choices"].index(f"{ms:g} ms")


def params(ms=310, *, sync_frames=0, spill=False, **values):
    overrides = {"TIME": time_index(ms), **values}
    bit = word = 0
    for p in SPEC["parameters"]:
        if p["name"] == "SYNC":
            word |= 1 << bit  # Host's TAILS bit is ahead of SYNC.
            bit += 1
        word |= overrides.get(p["name"], p["default"]) << bit
        bit += p["bits"]
    runtime = bytearray(96)
    runtime[:16] = word.to_bytes(16, "little")
    struct.pack_into("<f", runtime, 24, sync_frames)
    # The effect only checks presence of the borrowed slice.
    if not spill:
        ptr_size = ct.sizeof(ct.c_void_p)
        runtime[68+ptr_size] = 1
    return runtime


def impulse(frames, strength=FS//3, at=0):
    data = [0]*(2*frames)
    data[2*at:2*at+2] = [strength, strength]
    return data


def sine(frames, freq, at=0):
    return [int(FS*.15*math.sin(2*math.pi*freq*(at+i)/RATE))
            for i in range(frames) for _ in range(2)]


def rms(values):
    return math.sqrt(sum(x*x for x in values)/len(values))


def verify(process):
    State = ct.c_uint32*(SPEC["state_bytes"]//4)

    def call(state, p, source, dma=128):
        p = (ct.c_uint8*len(p)).from_buffer(p)
        out = []
        for offset in range(0, len(source), 2*dma):
            block = source[offset:offset+2*dma]
            audio = (ct.c_int32*len(block))(*block)
            process(state, p, audio, len(block)//2)
            out.extend(audio)
        return out

    def render(p, source, dma=128):
        return call(State(), p, source, dma)

    cuts_off = {"LOW CUT": 0, "HIGH CUT": 106}
    clean = {"WET": 61, "DRY": 0, "FEEDBACK": 0, "MOD DEPTH": 0, "WIDTH": 0, **cuts_off}
    factory = params()
    assert FIELDS["TIME"]["choices"][factory[0]] == "310 ms"
    stereo = [v for i in range(1024) for v in (i*51143%(8*FS), -i*51173%(8*FS))]
    assert render(params(WET=0), stereo) == stereo
    assert not any(render(params(WET=61, DRY=0), [v for _ in range(1200) for v in (FS, -FS)]))

    source = impulse(1300)
    source[1] //= 2
    dry = render(params(20, WET=0, DRY=67), source)
    both = render(params(20, HEADS=3, **{**clean, "WET": 67, "DRY": 67}), source)
    wet = render(params(20, HEADS=3, **{**clean, "WET": 67}), source)
    unity = render(params(20, HEADS=3, **clean), source)
    boost = 10**(6/20)
    assert not any(render(params(20, WET=0, DRY=0), source))
    assert max(abs(a-boost*b) for a,b in zip(dry,source)) < 3
    assert max(abs(a-boost*b) for a,b in zip(wet,unity)) < 4
    assert both == [a+b for a,b in zip(dry,wet)]
    for ms in (0.5, 1, 5, 10, 20, 795, 800, 805, 1200):
        lag = round(ms*RATE/1000)
        source = impulse(lag+192)
        y = render(params(ms, HEADS=3, **clean), source)[::2]
        peak = max(range(len(y)), key=lambda i: abs(y[i]))
        # The causal SRCs add a few wet frames of group delay.
        assert lag <= peak <= lag+32, (ms, lag, peak)
        assert not any(y[:lag-2]) and abs(max(y)) > FS/28, ms

    for combo, label in enumerate(FIELDS["HEADS"]["choices"]):
        y = render(params(20, HEADS=combo, **clean), impulse(1200))[::2]
        for head in range(1, 5):
            lag = 240*head
            present = max(abs(v) for v in y[lag:lag+64]) > FS/30
            assert present == (str(head) in label), (combo, head)
    for head in range(4):
        left, right = (0, 1) if head < 2 else (1, 0)
        y = render(params(20, HEADS=head, **{**clean, "WIDTH": 100}), impulse(1200))
        lag = 240*(head+1)
        l = rms(y[lag*2+left:(lag+64)*2:2])
        r = rms(y[lag*2+right:(lag+64)*2:2])
        if head in (0, 3):
            assert min(l, r)==0 and max(l, r)>0
        else:
            assert .30 < min(l, r)/max(l, r) < .35, head

    # LAST hears the fourth tap internally even with its level at OFF,
    # and SUM remains independent of the output pan and mix.
    loop = {**clean, "HEADS": 0, "FEEDBACK": 80, "HEAD 4": 0}
    last = render(params(20, **loop), impulse(3800))[::2]
    all_levels = render(params(20, **{**loop, "HEAD 4": 37}), impulse(3800))[::2]
    summed = render(params(20, **{**loop, "FB MODE": 1}), impulse(3800))[::2]
    assert last == all_levels
    assert not any(last[480:960]) and max(last[1200:1240]) > FS/30
    assert max(summed[480:530]) > FS/30
    off = {f"HEAD {i}": 0 for i in range(1, 5)}
    assert not any(render(params(5, **{**loop, **off, "FB MODE": 1}), impulse(1200)))

    for sync_ms in (125., 187.5, 1000/12):  # At 120 BPM: straight, dotted, triplet.
        expected = round(sync_ms*48)
        y = render(params(10, sync_frames=sync_ms*48, HEADS=3, **clean),
                   impulse(expected+192))[::2]
        peak = max(range(len(y)), key=lambda i: abs(y[i]))
        assert expected <= peak <= expected+12, (sync_ms, peak)

    # Cuts process the first echo, and then act again on each round trip.
    def echo_gain(freq, **changes):
        capture = sine(4096, freq)+[0]*(2*10000)
        y = render(params(100, HEADS=3, **{**clean, "FEEDBACK": 95, **changes}), capture)[::2]
        return rms(y[5200:8000]), rms(y[10000:12800])

    for freq, cut in ((65, {"LOW CUT": 35}), (3500, {"HIGH CUT": 5})):
        dry, dry_second = echo_gain(freq)
        wet, wet_second = echo_gain(freq, **cut)
        assert wet < .45*dry and wet_second < .35*wet
        assert dry_second > .8*dry
    # Compare an in-band tone and its out-of-band alias in the long storage path.
    long_opts = params(1200, HEADS=3, **clean)
    low = render(long_opts, sine(4096, 2000)+[0]*(2*57600))[::2]
    alias = render(long_opts, sine(4096, 9200)+[0]*(2*57600))[::2]
    assert rms(alias[-3200:]) < .08*rms(low[-3200:])

    # The page boundaries must preserve old audio, even when crossing in
    # both directions with the deepest modulation on all heads.
    state = State()
    at = 0
    prev = 0
    for ms in (795, 805, 800, 1200, 20, 805, 795):
        p = params(ms, **{**clean, "HEADS": 14, "MOD RATE": 140, "MOD DEPTH": 100})
        for i in range(5):
            out = call(state, p, [FS//5]*(2*16384))
            if at >= 81920:
                assert min(out) > FS//5 and max(abs(j-k) for j,k in zip(out,[prev]+out)) < FS//50
            prev = out[-1]
            at += 16384

    # The FIR's half-rate path and the raw 24 kHz path must have aligned
    # timestamps. A tone with a half-period of seven wet frames would nearly
    # cancel in an unaligned write crossfade, while DC would pass unchanged.
    state = State()
    at = 0
    for ms in (795, 805, 795):
        p = params(ms, HEADS=3, **clean)
        length = 82048 if at==0 else 52096
        y = call(state, p, sine(length, 24000/14, at))[::2]
        if at:
            during = [rms(y[i:i+48]) for i in range(36000, 41000, 16)]
            assert min(during) > .85*max(during), (ms, min(during), max(during))
        at += length

    source = sine(10000, 340)
    for shape in range(3):
        p = params(.5, **{**clean, "FEEDBACK": 95, "HEADS": 14,
                         "MOD RATE": 140, "MOD DEPTH": 100, "MOD SHAPE": shape})
        assert render(p, source, 8) == render(p, source, 16)

    # Sustain a regenerative loop while active, then retire it on spillover.
    for mode in (0, 1):
        for gain in (95, 100, 150):
            opts = {**clean, "HEADS": 3, "FEEDBACK": gain, "FB MODE": mode}
            state = State()
            y = call(state, params(5, **opts), sine(2048, 420)+[0]*(2*32768))
            tail = y[-2048:]
            if gain==150:
                assert rms(tail) > FS/20, (mode, gain, rms(tail))
                assert max(tail) != -min(tail)
            elif gain==95:
                assert rms(tail) < FS/100, (mode, gain, rms(tail))
            else:
                assert FS/1000 < rms(tail) < FS/3, (mode, gain, rms(tail))
            z = call(state, params(5, spill=True, **opts), [0]*(2*32768))
            assert not any(z[-2048:]), (mode, gain)
    p = params(20, **clean)
    state = State()
    call(state, p, sine(2600, 550))
    p[16] = 1
    assert not any(call(state, p, [0]*16, 8))
    p[16] = 0
    assert not any(call(state, p, [0]*4800))
    print("NIETZSCHE DLY: heads, dry, panning, feedback, filters, storage, SYNC, DMA and tails OK")


def verify_package(path):
    img = path.read_bytes()
    assert img[:4] == b"LLFX" and img[6] == 4 and img[33] == 3
    assert (img[4]&0x7f) == 2  # Container 2 with micro presets, 16-byte snapshot.
    assert struct.unpack_from("<4I", img, 8) == (len(img), int(SPEC["id"], 0), SPEC["version"], 48000)
    assert struct.unpack_from("<H", img, 26)[0] == SPEC["state_bytes"]
    assert struct.unpack_from("<H", img, 36)[0] == 0
    assert struct.unpack_from("<I", img, len(img)-4)[0] == zlib.crc32(img[:-4])
    fields = SPEC["parameters"].copy()
    fields.insert(SPEC["host_tails"]["index"], {"name": "TAILS", "min": 0, "max": 1, "default": 1,
                       "step": 1, "bits": 1})
    assert img[32] == len(fields)
    offsets = {struct.unpack_from("<H", img, 68+24*i+22)[0] for i in range(11, 15)}
    assert len(offsets) == 1 and 0 not in offsets, "share one HEAD level table"
    bit = 0
    for i, p in enumerate(fields):
        offset = 68+24*i
        assert img[offset:offset+12].split(b"\0")[0].decode() == p["name"]
        assert struct.unpack_from("<3HB", img, offset+12) == (
            p["min"], p["max"], p["default"], p["step"])
        assert tuple(img[offset+20:offset+22]) == (bit, p["bits"])
        bit += p["bits"]
    length = struct.unpack_from("<H", img, len(img)-6)[0]
    bank = img[-4-length:-4]
    assert bank[:8] == b"MPR1"+bytes([1, 1, 16, len(fields)])
    assert bank[8:24].rstrip(b"\0") == b"Factory Default"
    assert bank[24:40] == params()[:16]
    print("NIETZSCHE DLY: LLFX header, CRC, snapshot and factory micro preset OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, nargs="?")
    args = parser.parse_args()
    if args.package:
        verify_package(args.package)
    with tempfile.TemporaryDirectory() as tmp:
        host = Path(tmp)/"nietzsche-dly.so"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-Wall", "-Wextra",
                        "-Werror", "-ffp-contract=off", "-shared", "-fPIC",
                        "-DLLFX_HEADROOM=1", "-DLLFX_SAMPLE_RATE=48000",
                        "-I"+str(ROOT/"sdk/llfx"), str(MODULE.with_suffix(".c")),
                        "-o", str(host)], check=True)
        lib = ct.CDLL(str(host))
        lib.llfx_process.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_void_p, ct.c_uint]
        lib.llfx_process.restype = None
        verify(lib.llfx_process)
