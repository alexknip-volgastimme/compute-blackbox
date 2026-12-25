# SPDX-License-Identifier: GPL-3.0-only
"""Measure MULTIGATE DSP and compare host PCM with the built PI32 entry."""
import ctypes as ct
from itertools import product
import json
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
MODULE = ROOT / "modules/pedal-effects"
SPEC = json.loads((MODULE / "multigate.json").read_text())
FS = 1 << 23
RATE = 48000
TICK = 8
I32 = ct.c_int32


class Band(ct.Structure):
    _fields_ = [(name, ct.c_float) for name in
                ("gain", "target", "step", "phase", "release", "peak", "open", "sustain")]
    _fields_ += [("hold", ct.c_uint)]


class State(ct.Structure):
    _fields_ = [("band", Band*3), ("raw", ct.c_float*2), ("audio", ct.c_float*2)]
    _fields_ += [(name, ct.c_uint) for name in ("controls", "tick", "separate", "wide", "mode", "mute")]
    _fields_ += [(name, ct.c_float) for name in ("reference", "loud", "mute_floor")]


def host(out):
    so = Path(out).resolve() / "multigate.so"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC",
                    "-Wall", "-Wextra", "-Werror", "-ffp-contract=off", "-DLLFX_HEADROOM=1",
                    "-DLLFX_SAMPLE_RATE=48000", "-Isdk/llfx", "-I", MODULE, MODULE / "multigate.c",
                    "-o", so], cwd=ROOT, check=True)
    return ct.CDLL(str(so))


def render(process, raw, audio, sens=50, decay=15, block=8, state=None, reset=False, track=None):
    if state is None:
        state = State()
    assert len(raw) == len(audio) and len(raw) % 2 == 0
    port = (ct.c_uint8 * 128)(sens, decay)
    x = (I32 * len(raw))(*raw)
    y = (I32 * len(audio))(*audio)
    for i in range(0, len(raw)//2, block):
        port[16] = reset and not i
        ct.c_void_p.from_buffer(port, 68 + ct.sizeof(ct.c_void_p)).value = ct.addressof(x) + 8*i
        process(ct.byref(state), port, ct.byref(y, 8*i), min(block, len(raw)//2-i))
        if track is not None:
            track.append(tuple(b.gain for b in state.band))
    return list(y)


def stereo(levels):
    return [v for level in levels for v in (int(level), int(level))]


def sine(f, amp, frames, phase=0):
    return [amp*math.sin(math.tau*f*i/RATE+phase) for i in range(frames)]


def db(ratio):
    return 20*math.log10(max(1.e-12, ratio))


def component(signal, freq):
    """Amplitude of an exact-bin sinusoid on this window."""
    a = sum(x*math.cos(math.tau*freq*i/RATE) for i, x in enumerate(signal))
    b = sum(x*math.sin(math.tau*freq*i/RATE) for i, x in enumerate(signal))
    return 2*math.hypot(a,b)/len(signal)


def timing(process):
    n = 960
    full = 700000
    for decay in (0, 15, 30, 50, 75, 100):
        gains = []
        raw = stereo(([full, full, full, -full]*240) + [0]*9000)
        out = render(process, raw, stereo([FS//2]*(len(raw)//2)), decay=decay, block=1, track=gains)
        open_ = next(i for i, g in enumerate(gains) if min(g) > 0)
        minus_one = next(i for i, g in enumerate(gains) if min(g) >= 10**(-1/20))
        starts = [next(i for i, g in enumerate(gains[n:]) if g[b] < 1) for b in range(3)]
        durations = [next(i+1 for i, g in enumerate(gains[n:]) if g[b] <= .001) - starts[b] for b in range(3)]
        assert open_ == 0 and minus_one == 14
        assert min(gains[n-1]) == 1 and not any(out[-128:])
        assert starts == [128]*3, starts
        lower, upper = {0:(1.4,1.6),15:(8.5,9),30:(18,19),50:(38,40),75:(83,85),100:(157,159)}[decay]
        assert lower <= durations[1]/48 <= upper, durations
        for band, ratio in enumerate((.81,1.,.68)):
            assert abs(durations[band]-ratio*durations[1]) <= TICK, durations
        if decay == 15:
            # Bound the steepest drop as well as the time to silence.
            for band, limit in enumerate((.0046,.0038,.0055)):
                steps = [a[band]-b[band] for a,b in zip(gains[n:],gains[n+1:])]
                assert min(steps) >= 0 and max(steps) < limit, (band,max(steps))
        print("DECAY", decay, "decision ms", starts[0]/48,
              "band fades ms", [round(x/48,3) for x in durations])
    # A sudden stop must not re-open the gate on its own filter tail.
    impulse_stop = sine(82.41,1500000,4800,math.pi/2-math.tau*82.41*4800/RATE)
    tracked = []
    render(process, stereo(impulse_stop+[0]*2200), stereo([1000000]*7000), block=1, track=tracked)
    assert all(all(a >= b for a,b in zip(u,v)) for u,v in zip(tracked[4800:],tracked[4801:]))
    assert max(tracked[4800+576]) == 0.
    # All other bands must stay shut while LOW stops and the audio path
    # still contains a high-frequency signal.
    low_note = sine(41.2,100000,4800,math.pi/2-math.tau*41.2*4800/RATE)
    tracked = []
    render(process, stereo(low_note+[0]*2200), stereo(sine(5500,1000000,7000)), track=tracked)
    assert tracked[599] == (1.,0.,0.)
    assert all(not g[1] and not g[2] for g in tracked[600:])
    # Sweep every pick offset, both from silence and partway through a fade.
    rise = []
    for offset in range(TICK):
        n = RATE+offset
        raw = stereo([0]*n+[full]*64+[0]*320+[full]*64)
        audio = stereo([FS//2]*(len(raw)//2))
        gains = []
        render(process, raw, audio, block=1, track=gains)
        assert gains[n-1] == (0.,)*3 and gains[n] == (.0625,)*3
        rise.append(next(i+1 for i,g in enumerate(gains[n:]) if min(g)>=10**(-1/20)))
        for start in (n,n+384):
            for band in range(3):
                attack = [g[band] for g in gains[start-1:start+24]]
                if start != n:
                    assert 0 < attack[0] < 1
                assert abs(attack[1]-(attack[0]+(1-attack[0])/16)) < 1.e-6
                assert attack[-1] == 1
                assert all(-1.e-6 <= b-a <= .062501 for a,b in zip(attack,attack[1:]))
    # A confident pick must not reschedule an already rising band.
    for offset in range(2*TICK):
        gains = []
        raw = stereo([50000]*(8+offset)+[full]*40)
        render(process, raw, raw, block=1, track=gains)
        assert [g[2] for g in gains[8:24]] == [(i+1)/16 for i in range(16)], offset
    assert min(rise) == 15 and max(rise) == 17, rise
    print("strong pick: first frame", round(db(.0625),2), "dB; -1 dB after",
          min(rise)/48, "to", max(rise)/48, "ms")


def dynamics(process):
    rng = random.Random(1)
    white = [8000*rng.uniform(-1,1) for _ in range(12000)]
    octaves = [[rng.uniform(-1000,1000) for _ in range((11999 >> bit)+1)] for bit in range(8)]
    pink = [sum(band[i>>bit] for bit,band in enumerate(octaves)) for i in range(12000)]
    hum = [a+b for a,b in zip(sine(50,3500,12000),sine(100,1600,12000))]
    for raw in ([0]*12000, white, pink, hum):
        assert not any(render(process, stereo(raw), stereo([FS-1]*len(raw))))
    for hz, harmonic, phase in product(
            (30.87, 41.20, 46.25, 55, 61.74, 65.41, 73.42, 82.41), (0,.5,1), (0,.7)):
        note = [a+b for a,b in zip(sine(hz, 1, 9600), sine(2*hz, harmonic, 9600, phase))]
        scale = 52000/max(map(abs,note))
        raw = stereo([scale*v for v in note])
        gains = []
        render(process, raw, raw, decay=0, track=gains)
        low = [g[0] for g in gains]
        first = low.index(1.)
        assert min(low[first:]) == 1., (hz, harmonic, phase, first)
    low = sine(82.41,500000,480,math.pi/2)
    high = sine(4682.41,100000,480,math.pi/2)
    pluck = [(a+b)*min(1,(480-i)/144) for i,(a,b) in enumerate(zip(low,high))]
    for beat in (3000, 2000):
        raw = stereo((pluck + [0]*(beat-len(pluck)))*8)
        out = render(process, raw, raw)
        assert all(any(out[2*i+32:2*i+360]) for i in range(0,len(raw)//2,beat))
        assert not any(out[-64:])
    # Simulate a decaying chord whose notes begin in three distinct bands.
    n = 14400
    notes = [sine(f, 140000, n) for f in (82.41,650,5400)]
    chord = [sum(a[i]*math.exp(-i/tau) for a,tau in zip(notes,(3800,6200,1600)))
             for i in range(n)]
    gains = []
    render(process, stereo(chord), stereo(chord), track=gains)
    assert gains[300] == (1.,1.,1.) and gains[1300][2] < gains[1300][1]
    # The noise remains muted even when upstream gear amplifies a subthreshold key.
    assert not any(render(process, stereo([10000]*2400), stereo([6000000]*2400)))
    # Running state follows live edits. Reset reproduces a new instance.
    state = State()
    on = stereo([90000]*80)
    assert any(render(process, on, on, state=state))
    assert any(render(process, on, on, sens=100, decay=100, state=state))
    rest = stereo([90000]*2200)
    assert not any(render(process, rest, rest, sens=100, decay=0, state=state)[-32:])
    assert render(process, rest, rest, state=state, reset=True) == render(process, rest, rest)
    # A mismatch in the middle of a callback starts the audio crossover
    # from the correct histories. Equal samples that follow cannot merge it.
    raw = stereo(sine(320,80000,2048))
    audio = raw.copy()
    audio[2*101:2*101+2] = [8*FS-1,8*FS-1]
    audio[2*389] = -8*FS
    split_from_start = State()
    split_from_start.separate = 1
    assert render(process, raw, audio) == render(process, raw, audio, state=split_from_start)
    guard = [8*FS-1,8*FS-1]*960
    key = stereo([800000,800000,800000,-800000]*240)
    out = render(process, key, guard)
    assert out[32:] == guard[32:]


def bands(process):
    for note, amp, noise, floor, limit in ((80,65000,5500,7000,-25),
                                           (650,65000,50,5500,-9),
                                           (5500,65000,100,5500,-20)):
        count = 9600
        src = [a+b for a,b in zip(sine(note,amp,count),sine(noise,floor,count))]
        y = render(process, stereo(src), stereo(src))[::2][-4800:]
        suppress = db(component(y,noise)/floor)
        useful = db(component(y,note)/amp)
        assert suppress < limit and useful > -5, (note, suppress, useful)
        print(f"{note} Hz note {useful:.2f} dB, {noise} Hz interference {suppress:.2f} dB")
    # Verify both shared and separate crossover histories and compute the
    # actual small-signal response with each fixed gain combination.
    for f in (50,200,400,900,1600,3200,7000):
        src = stereo(sine(f,500000,4800))
        state = State()
        render(process, src, src, block=16, state=state)
        ratio = [b.open/state.reference for b in state.band]
        assert abs(ratio[0]-.9)<1.e-6 and abs(ratio[1]-.72)<1.e-6 and abs(ratio[2]-.44)<1.e-6
        # Analyze all fixed gain combinations using the actual filter states.
        in_phase = [0.]*27
        quadrature = [0.]*27
        combos = list(product((0.,.5,1.),repeat=3))
        # Measure the two filters from the same recurrence used by the entry.
        path = State()
        p = (ct.c_uint8*128)(50,15)
        words = (I32*2)()
        ct.c_void_p.from_buffer(p,68+ct.sizeof(ct.c_void_p)).value = ct.addressof(words)
        for i in range(4800):
            x = src[2*i]
            words[0] = words[1] = x
            process(ct.byref(path),p,words,1)
            if i < 3840: continue
            low, upper = path.raw
            omega = math.tau*f*i/RATE
            c,s = math.cos(omega),math.sin(omega)
            for k,(a,b,d) in enumerate(combos):
                y = low*a+(upper-low)*b+(x-upper)*d
                in_phase[k] += y*c
                quadrature[k] += y*s
        # 960 samples is an integer period count for these frequencies.
        magnitude = [2*math.hypot(a,b)/(960*500000) for a,b in zip(in_phase,quadrature)]
        assert magnitude[0] == 0 and abs(magnitude[-1]-1)<.00001
        assert max(magnitude) <= 1.00001
        selected = [magnitude[18],magnitude[6],magnitude[2]]
        print(f"{f} Hz band magnitude in dB", [round(db(v),2) for v in selected])


def parity(process, package, work, di):
    from pi32_model import translate
    blob = Path(package).read_bytes()
    assert blob[32] == 2 and blob[116:120] == b"LMD1" and blob[125] & 2
    for i, (name, default) in enumerate(((b"SENS",50),(b"DECAY",15))):
        assert struct.unpack_from("<12sHHHBBBBH", blob, 68+24*i) == (
            name.ljust(12,b"\0"),0,100,default,1,0,8*i,8,0)
    start = (68+24*blob[32]+int.from_bytes(blob[64:68],"little")+15) & ~15
    size, entry = struct.unpack_from("<HH",blob,28)
    native = translate(blob[start:start+size], entry, Path(work), SPEC["state_bytes"], 128,
                       raw_input=True, raw_input_offset=68).process
    raw = stereo(([800000]*240+[0]*720+[8000]*180)*8)
    if di:
        sys.path.insert(0,str(ROOT / "tools/compumulator"))
        import pcm
        raw += pcm.read(di).tolist()
    signal = [v for a,b in zip(raw[::2],raw[1::2]) for v in (a*3+1000000,b*2-3000000)]
    for s,d in ((0,0),(50,15),(75,50),(100,100)):
        for audio in (raw,signal):
            expected = render(process, raw, audio, s, d)
            for block in (8,16):
                y = render(native, raw, audio, s, d, block=block)
                assert y == expected, (s,d,block,next(
                    (i,a,b) for i,(a,b) in enumerate(zip(y,expected)) if a!=b))
        print(s,d,len(raw)//2,"frames exact PI32/host, DMA8/16, shared and separate input")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        assert ct.sizeof(State) == SPEC["state_bytes"]
        process = host(work).llfx_process
        timing(process)
        dynamics(process)
        bands(process)
        parity(process, sys.argv[1], work, sys.argv[2] if len(sys.argv)>2 else None)
