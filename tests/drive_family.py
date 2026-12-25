"""DSP regression against the pre-split checkout (af967cb5). Requires NumPy, Clang and JieLi."""
import argparse
import ctypes as ct
import itertools
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np

from gain_staging import stimulus

FX = Path("modules/pedal-effects")
AMPS = ["jvm-od1", "pv52", "xtc", "crunch88", "blackmesa"]
PEDALS = [s + "-distortion" for s in ("mass", "pv52", "xtc", "x88", "recto")]
FS = 1 << 23
NOMINAL = np.asarray(stimulus())[::2] / FS


def db(x):
    return 20 * np.log10(np.maximum(1e-12, x))


def rms(x):
    return np.mean(x*x)**.5


def build(dest, folder, code):
    subprocess.run(["clang", "-O3", "-shared", "-fPIC", "-ffp-contract=off", "-Wall", "-Werror",
                    "-DLLFX_HEADROOM=1", "-DLLFX_SAMPLE_RATE=48000", "-Isdk/llfx", "-I", folder,
                    "-x", "c", "-", "-o", dest], text=True, input=code, check=True)
    return ct.CDLL(str(dest))


class Host:
    def __init__(self, work, model, base=None):
        folder = base / FX if base else FX
        self.spec = json.loads((folder / f"{model}.json").read_text())
        self.state = ct.c_uint8 * self.spec["state_bytes"]
        source = (folder / f"{model}.c").read_text()
        if model == PEDALS[0] and base:
            # Count both rail events on the unmodified v3 signal path.
            md = (folder / "megadrive-core.h").read_text()
            md = md.replace("REAL excess = eq-target;", "REAL excess = eq-target; rails[0]+=eq!=target;")
            md = md.replace("m->output +=", "rails[1]+=out!=scaled-m->output; m->output +=")
            probe = work / "meter.h"
            probe.write_text("int rails[2];\n" + md)
            source = source.replace('"megadrive-core.h"', f'"{probe}"')
            source += """
void impulse(float *y,int n,const uint8_t *p) {
    Mass s={0};
    controls(&s,p);
    for (int i=0;i<n;++i) {
        float ac=(i==0?.01f:0.f)-s.mem.dc;
        s.mem.dc+=s.md.post_hp*ac;
        float unused;
        float band=eq_integrate(&s.z,ac,MID_G,s.a1,s.a2,&unused);
        y[i]=tone_stage(&s.mem,&s.md,ac+s.mix*band);
    }
}
"""
        elif model == PEDALS[0]:
            source += """
void impulse(float *y,int n,const uint8_t *p) {
    Pedal s={0};
    pedal_controls(&s,p);
    for (int i=0;i<n;++i) y[i]=pedal_output(&s.tone,i==0?.01f:0.f);
}
"""
        self.lib = build(work / (("old-" if base else "")+model+".so"), folder, source)

    def knobs(self, **kw):
        return bytes(kw.get(p["name"], p["default"]) for p in self.spec["parameters"])

    def render(self, x, state=None, **kw):
        if state is None:
            state = self.state()
        buf = np.repeat(np.rint(x*FS).astype(np.int32), 2)
        self.lib.llfx_process(state, self.knobs(**kw), ct.c_void_p(buf.ctypes.data), len(x))
        assert np.all(buf[::2] == buf[1::2])
        return buf[::2] / FS

    def response(self, rate, b, m, t):
        out = np.zeros(rate, np.float32)
        self.lib.impulse(ct.c_void_p(out.ctypes.data), rate, self.knobs(BASS=b, MIDDLE=m, TREBLE=t))
        return db(abs(np.fft.rfft(out.astype(float))[40:12001]))


def equalizer(old, new):
    worst = (0,)
    for knobs in itertools.product(range(0, 101, 25), repeat=3):
        delta = new.response(48000, *knobs) - old.response(96000, *knobs)
        i = np.argmax(abs(delta))
        assert np.isfinite(delta).all()
        worst = max(worst, (abs(delta[i]), knobs, i+40))
    print("Maximum dB error, B/M/T, Hz", worst)
    assert worst[0] < .5
    center = new.response(48000, 50, 50, 50)
    for pos in (0, 100):
        bass = new.response(48000, pos, 50, 50) - center
        mid = new.response(48000, 50, pos, 50) - center
        treble = new.response(48000, 50, 50, pos) - center
        i = np.argmax(abs(bass))
        print(pos, "bass Hz/dB, mid dB, treble dB", int(i+40), round(bass[i], 3),
              round(mid[760], 3), np.round(treble[[1960, 3960, 7960]], 3))
    for level in (-42, -18, -9):
        for pos in (50, 100):
            rails = (ct.c_int * 2).in_dll(old.lib, "rails")
            rails[0] = rails[1] = 0
            x = NOMINAL * 10**((level+18)/20)
            kw = dict(GAIN=100, BOOST=100, BASS=pos, MIDDLE=pos, TREBLE=pos, VOLUME=100)
            y = old.render(x, **kw)
            z = new.render(x, **kw)
            error = db(rms(y-z)/rms(y))
            print(level, pos, "rail hits / 49152", list(rails), "residual dB", round(error, 2))
            assert abs(db(rms(z)/rms(y))) < .2 and error < -25
    burst = NOMINAL.copy()
    burst[:2048] = 0
    burst[8192:12288] = 0
    burst[12288:] *= .05
    y, z = [h.render(burst, GAIN=85, BOOST=75, BASS=90, MIDDLE=25, TREBLE=80) for h in (old, new)]
    for start in (2048, 8192, 12288):
        window = slice(start, start+960)
        change = db(rms(z[window])/rms(y[window]))
        print("20 ms burst transition", start, "RMS change dB", round(change, 3))
        assert abs(change) < .5
    # Coherent single tones. Omit DC and direct harmonics from the folded bins.
    for hz in (4579, 7301, 9479):
        x = .25*np.sin(2*np.pi*hz*np.arange(96000)/48000)
        def folded(h):
            y = h.render(x, GAIN=100, BOOST=100)[48000:]
            power = abs(np.fft.rfft(y))**2
            direct = power[hz::hz].sum()
            return db(((power[1:].sum()-direct)/direct)**.5)
        print(hz, "Hz folded/direct dB v3, new", np.round([folded(old), folded(new)], 2))


def native_entry(work, root, spec):
    from pi32_model import translate
    library = root / "web/modules"
    rows = json.loads((library/"catalog.json").read_text())["modules"]
    file = next(m["file"] for m in rows if m["id"] == int(spec["id"], 0))
    blob = (library/file).read_bytes()
    start = (68+24*blob[32]+int.from_bytes(blob[64:68], "little")+15) & ~15
    size = int.from_bytes(blob[28:30], "little")
    entry = int.from_bytes(blob[30:32], "little")
    work.mkdir()
    fn = translate(blob[start:start+size], entry, work, spec["state_bytes"], 128, 8).process
    return fn, (ct.c_uint8 * spec["state_bytes"])()


def compare_edits(work, base, name, old, new):
    from latency_modules import call
    from pedal_effects import controls
    prior, a = native_entry(work / (name+"-base"), base, old.spec)
    current, b = native_entry(work / name, Path("."), new.spec)
    host = new.state()
    for i, block in enumerate(np.split(NOMINAL, len(NOMINAL)//8)):
        p = controls(new.spec, ("default", "max", "min", "default")[i//768])
        words = np.repeat(np.rint(block*FS).astype(np.int32), 2).tolist()
        before = call(prior, a, p, words)
        after = call(current, b, p, words)
        assert before == after, (name, i, "PI32")
        assert after == call(new.lib.llfx_process, host, p, words), (name, i, "host")


def verify(base, work):
    for i, name in enumerate(AMPS + PEDALS):
        h = Host(work, name)
        if i < 7:
            old = Host(work, name, base)
            for k in ("id", "parameters", "latency_frames", "abi_minor"):
                assert old.spec[k] == h.spec[k]
        if name in AMPS:
            # Deliver identical snapshots at exact DMA boundaries, independent of USB scheduling.
            compare_edits(work, base, name, old, h)
            print(name, "exact PCM")
            continue
        if name == PEDALS[0]:
            equalizer(old, h)
        if name in PEDALS[:2]:
            for params in ({}, dict(GAIN=100, BOOST=100, BASS=100, MIDDLE=100, TREBLE=100)):
                prior = old.render(NOMINAL, **params)
                current = h.render(NOMINAL, **params)
                change = db(rms(current)/rms(prior))
                print(name, "factory" if not params else "hot at Volume 75", "delta dB", round(change, 3))
                assert abs(change) < (.05 if not params else 1.2)
        y = h.render(NOMINAL)
        print(name, "RMS, peak dBFS", np.round(db([rms(y), max(abs(y))]), 3))
        assert abs(db(rms(y))+19.71) < .15 and max(abs(y)) < 1
        for p in h.spec["parameters"]:
            assert not np.array_equal(h.render(NOMINAL, **{p["name"]:100}), y), p
        x = .18*np.sin(2*np.pi*110*np.arange(38048)/48000)
        state = h.state()
        hot = dict(GAIN=100, BOOST=100, BASS=100, MIDDLE=100, TREBLE=100)
        h.render(x[:36000], state, VOLUME=100, **hot)
        mute = h.render(x[36000:37024], state, VOLUME=0, **hot)
        resume = h.render(x[37024:], state, VOLUME=100, **hot)
        assert not mute[800:].any() and abs(resume[0]) < .02
        assert abs(mute[np.flatnonzero(mute)[-1]]) < .02
        tail = h.render(np.zeros(240000), state, VOLUME=100, **hot)
        assert np.max(abs(tail[-4800:])) < 1e-4


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path)
    with tempfile.TemporaryDirectory() as work:
        verify(parser.parse_args().base, Path(work))
