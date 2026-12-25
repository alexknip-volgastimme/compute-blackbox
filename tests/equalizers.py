"""Check the four EQ packages against double-precision EttoreBox/RBJ responses."""
import cmath
import ctypes as ct
import json
import math
from pathlib import Path
import random
import subprocess
import sys
import tempfile

from latency_modules import call, module

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from llfx_inventory import active_inventory

RATE = 48000
Params = ct.c_uint8 * 16
CENTERS = {"graphic-5": [80, 240, 750, 2200, 6600],
           "graphic-10": [31, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000]}


def snapshot(fields, values):
    data = b"".join(value.to_bytes(field["bits"]//8, "little") for field, value in zip(fields, values))
    return Params.from_buffer_copy(data.ljust(16, b"\0"))


def response(kind, hz, db, q, probe):
    w = 2*math.pi*hz/RATE
    a, c, sn = 10**(db/40), math.cos(w), math.sin(w)
    if kind == "peak":
        alpha = sn/(2*q)
        num = [1+alpha*a, -2*c, 1-alpha*a]
        den = [1+alpha/a, -2*c, 1-alpha/a]
    else:
        sign = 1 if kind == "low" else -1
        ap, am, t = a+1, a-1, math.sqrt(2*a)*sn
        num = [a*(ap-sign*am*c+t), 2*a*(sign*am-ap*c), a*(ap-sign*am*c-t)]
        den = [ap+sign*am*c+t, -2*(sign*am+ap*c), ap+sign*am*c-t]
    z = cmath.exp(-2j*math.pi*probe/RATE)
    def poly(k):
        return k[0]+z*(k[1]+z*k[2])
    return abs(poly(num)/poly(den))


def check_curve(effect, p, sections, probes, volume=0):
    process, State = effect
    state = State()
    level = 4194304
    silence = [0]*32
    # The left-channel impulse measures direct feedthrough, the response between
    # graphic centers and channel isolation in a single render.
    samples = []
    for i in range(4096):
        out = call(process, state, p, silence if i else [level]+silence[1:])
        assert not any(out[1::2])
        samples.extend(out[::2])
    assert samples[0] != 0
    worst = 0.
    for hz in probes:
        z = cmath.exp(-2j*math.pi*hz/RATE)
        value = 0j
        for sample in reversed(samples):
            value = value*z + sample
        actual = abs(value)/level
        expected = 10**(volume/20)*math.prod(response(*band, hz) for band in sections)
        error = abs(20*math.log10(actual/expected))
        assert error < .025, (sections, hz, error, actual, expected)
        worst = max(error, worst)
    return worst


def multitone(effect, p, sections, probes, volume):
    # Quiet high-Q impulse tails fall below one PCM count. Measure narrow bands
    # with steady, bin-centred tones at all probe frequencies simultaneously.
    probes = sorted(set(probes))
    inputs = [round(25000*sum(math.sin(2*math.pi*f*n/RATE+i) for i, f in enumerate(probes)))
              for n in range(RATE)]
    process, State = effect
    state = State()
    for cycle in range(3):
        measured = []
        for at in range(0, RATE, 16):
            block = [x for sample in inputs[at:at+16] for x in (sample, 0)]
            out = call(process, state, p, block)
            assert not any(out[1::2])
            if cycle == 2:
                measured.extend(out[::2])
    worst = 0.
    for f in probes:
        z = cmath.exp(-2j*math.pi*f/RATE)
        value = 0j
        for sample in reversed(measured):
            value = value*z + sample
        actual = 2*abs(value)/(RATE*25000)
        expected = 10**(volume/20)*math.prod(response(*band, f) for band in sections)
        error = abs(20*math.log10(actual/expected))
        assert error < .025, (sections, f, error)
        worst = max(worst, error)
    return worst


def curves(slug, effect, fields, defaults):
    worst = 0.
    if slug in CENTERS:
        centers = CENTERS[slug]
        for i, hz in enumerate(centers):
            for db in (-12, 12):
                values = defaults.copy()
                values[i] = 12+db
                error = check_curve(effect, snapshot(fields, values), [("peak", hz, db, 1.4)],
                                    [max(20, hz/2), hz, min(22000, hz*2)])
                worst = max(worst, error)
    else:
        studio = slug == "studio-eq"
        settings = [(20, -12, 60, 20000, 12, 4), (280, 12, 4, 3200, -12, 30)]
        for hz1, db1, q1, hz2, db2, q2 in settings:
            sections = [("peak", hz1, db1, q1/10), ("peak", hz2, db2, q2/10)]
            values = [hz1, db1+12, q1, hz2, db2+12, q2, 6]
            if studio:
                sections = [("low", 180, -8, 1)]+sections+[("high", 4500, 6, 1)]
                values = [180, 4]+values[:-1]+[4500, 18, 6]
            error = multitone(effect, snapshot(fields, values), sections,
                                [20, 80, 180, hz1, 700, hz2, 4500, 18000, 22000], -6)
            worst = max(worst, error)
        if studio:
            for low, high, low_db, high_db in [(20, 20000, 12, -12), (20000, 20, -12, 12)]:
                values = defaults.copy()
                values[0:2], values[-3:-1] = [low, low_db+12], [high, high_db+12]
                sections = [("low", low, low_db, 1), ("high", high, high_db, 1)]
                worst = max(worst, multitone(effect, snapshot(fields, values), sections,
                                             [10, 20, 1000, 20000, 23000], 0))
    return worst


def automation(effect, native, fields, defaults, size):
    process, State = effect
    small, large, host = State(), State(), State()
    rng = random.Random(320)
    values = defaults.copy()
    for block in range(490):
        if block % 11 == 1:
            values = [p["min"]+rng.randrange(1+(p["max"]-p["min"])//p["step"])*p["step"]
                      for p in fields] if block < 432 else defaults.copy()
        p = snapshot(fields, values)
        pcm = [rng.randrange(-500000, 500001) for _ in range(32)]
        out = call(process, large, p, pcm)
        assert out == call(process, small, p, pcm[:16])+call(process, small, p, pcm[16:])
        assert out == call(native, host, p, pcm), block
        if block == 0 or block >= 475:
            assert out == pcm
    assert bytes(large) == bytes(small)
    assert not any(bytes(large)[size:])
    # A live +/-12 dB volume step must traverse the full ramp on both channels.
    for i, db in enumerate([-12, 12]):
        new = defaults.copy()
        new[-1] += db
        pcm = [1000000, -1000000]*8
        result = []
        for _ in range(34):
            out = call(process, large, snapshot(fields, new), pcm)
            assert out[::2] == [-x for x in out[1::2]]
            result.extend(out[::2])
        assert abs(result[0]-(1000000 if i == 0 else 1000000*10**(-12/20))) <= 3
        assert abs(result[-1]-1000000*10**(db/20)) <= 3
        assert max(abs(a-b) for a, b in zip(result, result[1:])) < 15000
    hot = [8388607,-8388608]*8
    out = call(process, large, snapshot(fields, new), hot)
    assert max(abs(y-x*10**(.6)) for x,y in zip(hot,out)) < 16


def fade(effect, fields, defaults):
    # Compare a live edit to two independently rendered legs. A second edit
    # arrives halfway through the first transition and must converge to bypass.
    process, State = effect
    state, unchanged, target = State(), State(), State()
    start = defaults.copy()
    gain = next(i for i, f in enumerate(fields) if f.get("choices", [""])[0] == "-12 dB")
    start[gain] = 3
    end = start.copy()
    end[gain] = 24
    if fields[0]["bits"] == 16:
        end[0] = 7800
    for block in range(80):
        pcm = [round(500000*math.sin((16*block+j)*.013)) for j in range(16) for _ in range(2)]
        old = call(process, unchanged, snapshot(fields, start), pcm)
        if block < 32:
            assert call(process, state, snapshot(fields, start), pcm) == old
            continue
        new = call(process, target, snapshot(fields, end), pcm)
        result = call(process, state, snapshot(fields, end if block < 40 else defaults), pcm)
        for j in range(16):
            t = 16*(block-32)+j
            mix = min(t/256, 1)
            ref = old[j*2]*(1-mix)+new[j*2]*mix
            if t >= 256:
                mix = min((t-256)/256, 1)
                ref = new[j*2]*(1-mix)+pcm[j*2]*mix
            assert abs(result[j*2]-ref) <= 3, (block, j, ref, result[j*2])


def main():
    rows = {Path(path): (source, target)
            for path, (source, target) in active_inventory().items()
            if Path(path).parent == Path("modules/pedal-effects/eq")
            and Path(path).stem != "three-band-eq"}
    if rows:
        subprocess.run(["make", *(target for _, target in rows.values())], check=True)
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        for manifest, (source, target) in sorted(rows.items()):
            slug, spec = manifest.stem, json.loads(manifest.read_text())
            fields = spec["parameters"]
            defaults = [field["default"] for field in fields]
            image = Path(target)
            data = image.read_bytes()
            assert data[6] == 4 and data[35:38] == bytes(3)
            assert int.from_bytes(data[20:24], "little") == RATE
            source = Path(source).resolve()
            native = work/(slug+".so")
            subprocess.run(["cc", "-O2", "-ffp-contract=off", "-shared", "-fPIC",
                            "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1", "-Isdk/llfx", "-x", "c", "-", "-o", native],
                           input=f'#include "{source}"\n_Static_assert(sizeof(Equalizer)=={spec["state_bytes"]},"manifest state");',
                           text=True, check=True)
            effect = module(image, work/slug)
            automation(effect, ct.CDLL(str(native)).llfx_process, fields, defaults, spec["state_bytes"])
            fade(effect, fields, defaults)
            worst = curves(slug, effect, fields, defaults)
            print(f"{spec['name']}: DMA8/16, native equivalence, transitions, volume, stereo; "
                  f"max response error {worst:.3f} dB", flush=True)


if __name__ == "__main__":
    main()
