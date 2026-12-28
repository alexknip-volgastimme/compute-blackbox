"""FRAMESYNTH v3. Exercise RAW and slot input separately, including packaged PI32."""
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

from pi32_model import translate

SPEC = json.loads(Path("modules/pedal-effects/framesynth.json").read_text())
State = C.c_uint8 * SPEC["state_bytes"]
Port = C.c_uint8 * 128
FS = 48000
ONE = 32768


def params(frame=50, rate=300, follow=1, shift=0, quant=0, decay=50, hold=0,
           randomize=0, offset=0, mix=100, flags=1, sync=0):
    p = Port(follow, frame, 24+shift, quant, rate & 255, rate >> 8, decay,
             hold, randomize, offset, mix, flags | (4 << 2))
    p[23] = 255
    if sync:
        p[13] = 2
        struct.pack_into("<f", p, 24, sync)
    return p


def tone(hz, count, level=2000000):
    return [int(level*math.sin(math.tau*hz*i/FS)) for i in range(count)]


def render(proc, s, p, x, raw=None, block=8):
    n = len(x)//2
    data = (C.c_int32 * (2*n))(*x)
    if raw is not None:
        assert len(raw) == n
        adc = (C.c_int32 * (2*n))(*(v for a in raw for v in (a, a)))
    for i in range(0, n, block):
        struct.pack_into("P", p, 68+C.sizeof(C.c_void_p), C.addressof(adc)+8*i if raw is not None else 0)
        proc(s, p, C.byref(data, 8*i), min(block, n-i))
    return list(data)


def cents(hz, ref):
    return 1200*math.log2(hz/ref)


def host(work):
    # Inspect the actual C layout. No debug fields in the installed module.
    src = work/"probe.c"
    src.write_text("""
#include "modules/pedal-effects/framesynth.c"
void lock(Framesynth *s, const uint8_t *p, float hz) {
    s->period = 48000.f/hz;
    s->note = 69.f + 12.f*LOG2E_F*eb_logf(hz/440.f);
    configure(s, p);
}
float readout(Framesynth *s, unsigned j, unsigned k) {
    Channel *c = s->ch+j;
    Voice *v = c->voice+c->active, *tail = c->voice+!c->active;
    float values[] = {s->loop ? 48000.f*ONE/s->loop : 0, s->period, s->cycle_left, c->remaining,
                      v->valid, c->fade, tail->held ? 48000.f*ONE/tail->held : 0, tail->phase/(float)ONE,
                      c->duration, c->active, c->weight, c->index, v->phase/(float)ONE, s->loop};
    return values[k];
}
""")
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off",
                    "-fPIC", "-shared", "-I.", "-Isdk/llfx", "-DLLFX_SAMPLE_RATE=48000",
                    "-DLLFX_HEADROOM=1", src, "-o", work/"ref.so"], check=True)
    lib = C.CDLL(str(work/"ref.so"))
    lib.readout.restype = C.c_float
    lib.lock.argtypes = [C.c_void_p, C.c_void_p, C.c_float]
    return lib


def pitch(lib):
    # A tagged ramp exposes the read position even when a longer period
    # produces no audible subharmonic. Check every non-seam sample.
    worst = 0
    frames = 28800  # one 600 ms clock interval
    for hz, st, q in [(30.87, -12, 0), (41.203, -12, 0), (223.37, 0, 0),
                      (223.37, 7, 50), (443.1, 12, 100), (1301, 12, 0)]:
        s, p = State(), params(rate=600, shift=st, quant=q)
        lib.lock(s, p, hz)
        note = 12*math.log2(hz/440)
        expected = 440*2**((note+(round(note)-note)*q/100+st)/12)
        expected = max(20, expected)  # 50 ms hard limit after transpose
        loop = int(lib.readout(s, 0, 13))
        n = (loop+ONE-1)//ONE
        assert abs(n-FS/expected) <= 1
        x = [2048*i for i in range(n+1)] + [0]*(frames-n-1)
        y = render(lib.llfx_process, s, p, [v for a in x for v in (a, -a)])
        assert max(abs(l+r) for l, r in zip(y[::2], y[1::2])) < 8
        span = min(32, max(2, loop//(8*ONE)))
        for t, sample in enumerate(y[2*n::2]):
            pos = t*ONE % loop
            if t >= 48 and pos >= span*ONE:
                assert abs(sample-pos/16) <= 2, (t, sample, pos/16)
        # Reconstruct the mean period from the actual read head after wraps.
        phase = lib.readout(s, 0, 12)
        wraps = round((frames-n-phase)*expected/FS)
        actual = FS*wraps/(frames-n-phase)
        worst = max(worst, abs(cents(actual, expected)))
    print("worst loop error (cents)", worst)
    assert worst < .01
    s, p = State(), params()
    x = tone(230, 12000)
    stereo = [v for a in x for v in (a, -a)]
    assert render(lib.llfx_process, s, p, stereo) == stereo
    y = render(lib.llfx_process, s, p, stereo, tone(110, len(x)))
    assert abs(cents(lib.readout(s, 0, 0), 110)) < 3 and y != stereo
    assert max(abs(l+r) for l, r in zip(y[::2], y[1::2])) < 8
    phase, bend = 0, []
    for i in range(24000):
        phase += math.tau/FS * (110 + 55*i/24000 + 2*math.sin(math.tau*6*i/FS))
        bend.append(int(2000000*math.sin(phase)))
    # Sample the control throughout the bend. The RATE clock is slower
    # than the tracker and must not quantize pitch changes to capture ticks.
    for i in range(0, len(bend), 480):
        render(lib.llfx_process, s, p, [0]*960, bend[i:i+480])
        assert abs(lib.readout(s, 0, 0) - (110 + 55*i/24000)) < 6
    assert 155 < lib.readout(s, 0, 0) < 169
    rng = random.Random(42)
    noise = [rng.randint(-800000, 800000) for _ in range(24000)]
    for i in range(0, len(noise), 240):
        render(lib.llfx_process, s, p, [0]*480, noise[i:i+240])
        assert 150 < lib.readout(s, 0, 0) < 175
    render(lib.llfx_process, s, p, stereo, tone(330, len(x), 500))
    assert 150 < lib.readout(s, 0, 0) < 175


def clock(lib):
    def feed(n):
        render(lib.llfx_process, s, p, [0]*(2*n))
    for options in [dict(randomize=100, flags=3), dict(sync=963.375)]:
        s, p = State(), params(rate=20, frame=1, follow=0, decay=100, offset=100, **options)
        lib.lock(s, p, 200)
        elapsed, seen = 0, set()
        for i in range(100):
            feed(1)
            n = int(lib.readout(s, 0, 2)) + 1
            elapsed += n
            seen.add(n)
            if p[13]:
                assert abs(elapsed - (i+1)*963.375) <= .5
            assert lib.readout(s, 0, 3) == 47 and not lib.readout(s, 1, 3)
            feed((n+1)//2)
            assert lib.readout(s, 1, 3) == 47
            feed(n-1-(n+1)//2)
        if not p[13]:
            assert seen == {240, 480, 1920, 3840, 320, 640, 1280, 2560}
    s, p = State(), params(rate=20, frame=15, follow=0, offset=100)
    lib.lock(s, p, 200)
    feed(1441)
    assert lib.readout(s, 1, 3) == 719
    p[23] = 4
    feed(8)
    assert lib.readout(s, 0, 2) == 955
    p[23] = 255
    # Only the free RATE control is capped. SYNC and RANDOM can run longer.
    for rate, sync, expected in [(600, 0, 28800), (1000, 0, 28800), (600, 43200, 43200)]:
        s, p = State(), params(rate=rate, follow=0, sync=sync, offset=100)
        feed(1)
        assert lib.readout(s, 0, 2) == expected-1
        feed(expected//2)
        assert lib.readout(s, 1, 3) == 2399
    s, p = State(), params(rate=600, follow=0, randomize=100)
    intervals = set()
    for _ in range(24):
        feed(1)
        n = int(lib.readout(s, 0, 2))+1
        intervals.add(n)
        feed(n-1)
    assert intervals == {7200, 14400, 57600, 115200}
    s, p = State(), params(rate=20, frame=50, follow=0)
    lib.lock(s, p, 110)
    feed(2399)
    assert not lib.readout(s, 0, 4) and lib.readout(s, 0, 3) == 1
    feed(1)
    assert lib.readout(s, 0, 4) == 2400
    s, p = State(), params(rate=20, frame=1, follow=0, flags=129)
    lib.lock(s, p, 110)
    feed(256)
    assert not lib.readout(s, 0, 4)
    p[18] = p[19] = 1
    feed(256)
    assert lib.readout(s, 0, 11) == 48
    p[21] = 1
    assert render(lib.llfx_process, s, p, [12345]*256)[-64:] == [12345]*64


def tails(lib):
    for hold in (0, 1):
        for d in (0, 50, 100):
            s, p = State(), params(rate=100, decay=d, hold=hold)
            lib.lock(s, p, 200)
            x = tone(200, 3200)+tone(300, 1600)
            render(lib.llfx_process, s, p, [a for v in x for a in (v, v)], x)
            n = math.ceil(lib.readout(s, 0, 13)/ONE)
            render(lib.llfx_process, s, p, [0]*2*n)
            assert abs(lib.readout(s, 0, 0)-300) < 1
            assert lib.readout(s, 0, 5) == max(48, 48*d)
            assert abs(lib.readout(s, 0, 6)-200) < 1
            if not d:
                continue
            # The next pitch result cannot overwrite the frozen tail.
            lib.lock(s, p, 120)
            render(lib.llfx_process, s, p, [0]*1000)
            assert abs(lib.readout(s, 0, 6)-200) < 1
            start = lib.readout(s, 0, 7)
            render(lib.llfx_process, s, p, [0]*800)
            end = lib.readout(s, 0, 7)
            if hold:
                assert min(abs(end-start-400+cycles*240) for cycles in (1, 2)) < 1
            else:
                assert abs(end-start) < .1


def original(lib, work):
    # The unmodified FRAMERATE v2 and the manual 1x loop should match
    # after the initial transition, including all subsequent loop seams.
    so = work/"framerate.so"
    subprocess.run([os.environ.get("CC", "cc"), "-O2", "-fPIC", "-shared", "-Isdk/llfx",
                    "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1", "-ffp-contract=off",
                    "modules/pedal-effects/framerate.c", "-o", so], check=True)
    ref = C.CDLL(str(so)).llfx_process
    rng = random.Random(5)
    x = [rng.randint(-3000000, 3000000) for _ in range(24000)]
    for ms in (10, 11, 20):
        port = Port()
        struct.pack_into("<I", port, 0, ms | 300 << 8 | 100 << 25)
        a = render(ref, (C.c_uint8 * 38488)(), port, x)
        b = render(lib.llfx_process, State(), params(follow=0, frame=ms, decay=0), x)
        at = 2*(ms*48+48)
        assert a[at:] == b[at:], (ms, max(abs(i-j) for i,j in zip(a[at:],b[at:])))
    print("PASS FRAMERATE 10/11/20 ms PCM after initial transition")


def manual(lib):
    # Manual windows from 0.5 to 3 ms must preserve the tagged sequence
    # through repeated wraps, even with no RAW input.
    for ms, st in ((1, 12), (1, 0), (1, -12), (3, 0)):
        p, s = params(follow=0, frame=ms, shift=st, rate=600), State()
        n = round(ms*48*2**(-st/12))
        x = [2048*i for i in range(1200)]
        y = render(lib.llfx_process, s, p, [u for a in x for u in (a, a)])[::2]
        for i in range(n+48, len(y)):
            if i % n >= max(2, n//8):
                assert y[i] == x[i % n]
    # Include the cap, its neighbors, and raw snapshots outside v3 ranges.
    for frame, shift in [(1,12), (1,0), (3,-12), (40,7), (25,-12), (26,-12),
                         (50,0), (50,12), (50,-12), (200,24), (10,-24)]:
        p, s = params(follow=0, frame=frame, shift=shift, rate=600), State()
        target = min(2400, 48*min(50,frame)*2**(-min(12,max(-12,shift))/12))
        n = math.ceil(target)
        x = tone(443, n+max(n,256))
        y = render(lib.llfx_process, s, p, [a for v in x for a in (v, v)])[::2]
        assert abs(lib.readout(s,0,13)/ONE-target) < .01
        assert y[:n] == x[:n]
        if n == 2400:
            assert max(abs(a-b) for a,b in zip(y[n+48:],x[48:n])) <= 1024
    p, s = params(follow=0, frame=3, rate=600, quant=100), State()
    render(lib.llfx_process, s, p, [0]*16000, tone(223, 8000))
    assert lib.readout(s,0,13) == 144*ONE
    assert abs(lib.readout(s,0,1)-FS/223) < 1


def grow(lib):
    # Extend well beyond the first period, then shorten behind the cursor.
    # An unrecorded suffix must not leak into either voice.
    s, p = State(), params(rate=600)
    lib.lock(s, p, 1000)
    x = [i*2048 for i in range(1400)]
    def stereo(a):
        return [v for u in a for v in (u,-u)]
    render(lib.llfx_process, s, p, stereo(x[:144]))
    start = lib.readout(s, 0, 12)
    lib.lock(s, p, 50)
    y = render(lib.llfx_process, s, p, stereo(x[144:844]))[::2]
    assert max(abs(y[i]-(start+i)*2048) for i in range(32,len(y))) <= 2
    lib.lock(s, p, 1100)
    z = render(lib.llfx_process, s, p, stereo(x[844:]))[::2]
    assert z[0] == y[-1] and max(map(abs,z[32:])) < 48*2048


def levels(lib):
    # Alternating DC exposes discontinuities even at the shortest transition.
    for d in (0, 50, 100):
        p, s = params(rate=20, decay=d), State()
        lib.lock(s, p, 220)
        x = [2000000 if (i//960) % 2 else -2000000 for i in range(9600)]
        y = render(lib.llfx_process, s, p, [v for a in x for v in (a, a)])[::2]
        assert max(map(abs, y)) <= 2001024
        step = max(abs(b-a) for a,b in zip(y, y[1:]))
        assert step <= math.ceil(2*2001024/max(48, 960*d//100)) + 1, (d, step)
    p, s = params(mix=0), State()
    x = [67108863, -67108864]*8000
    assert render(lib.llfx_process, s, p, x, tone(110, 8000)) == x


def parity(lib, path, work):
    img = path.read_bytes()
    assert img[32] == 17
    for i, limits in [(1, (1, 50, 50)), (2, (12, 36, 24)), (4, (20, 600, 300))]:
        assert struct.unpack_from("<HHH", img, 68+24*i+12) == limits
    # All v2 coordinates, including native clock and foot controls, must survive.
    legacy, = SPEC["metadata"]["legacy"]
    assert legacy["tag"] == "N" and legacy["schema"] == "0xbc359c16"
    coords = b"".join(img[88+24*i:90+24*i] for i in range(img[32]))
    assert b"N"+struct.pack("<BI", 17, 0xbc359c16)+coords in img
    start = (68+24*img[32]+int.from_bytes(img[64:68], "little")+15) & ~15
    size, entry = struct.unpack_from("<HH", img, 28)
    native = translate(img[start:start+size], entry, work, C.sizeof(State), 128,
                       raw_input=True, raw_input_offset=68).process
    raw = tone(223, 8000)+tone(330, 8000)+tone(110, 32000)
    x = [v for a in tone(331, len(raw)) for v in (a, -a//2)]
    for block in (8, 16):
        for p in (params(rate=20, shift=12, quant=70, offset=100, hold=1, randomize=100,
                         flags=3, decay=100), params(rate=20, follow=0, frame=50, shift=-12)):
            ref = render(lib.llfx_process, State(), p, x, raw, block)
            out = render(native, State(), p, x, raw, block)
            assert ref != x and max(map(abs, out)) <= 2400000
            assert out == ref, next((i,a,b) for i,(a,b) in enumerate(zip(out,ref)) if a!=b)
    print("PASS exact PI32/host PCM, DMA8/16")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        lib = host(work)
        pitch(lib)
        original(lib, work)
        manual(lib)
        grow(lib)
        clock(lib)
        tails(lib)
        levels(lib)
        parity(lib, Path(sys.argv[1]), work)
