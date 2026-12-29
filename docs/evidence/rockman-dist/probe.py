"""Run from repo root with NumPy and cc. No recordings or trained weights."""
import ctypes as ct
import json
from pathlib import Path
import subprocess
import sys
import numpy as np

sys.path.insert(0, "tests")
from gain_staging import stimulus, FS

modes = ("CLN2", "CLN1", "EDGE", "DIST")
work = Path("build/rockman")
work.mkdir(parents=True, exist_ok=True)
src = Path("modules/pedal-effects/rockman-dist.c")
size = json.loads(src.with_suffix(".json").read_text())["state_bytes"]


def compile_host(label, source):
    lib = work / (label + ".so")
    subprocess.run(["cc", "-std=c11", "-O2", "-fPIC", "-shared", "-Isdk/llfx",
                    "-Imodules/pedal-effects", "-DLLFX_HEADROOM=1", "-DLLFX_SAMPLE_RATE=48000",
                    "-x", "c", "-", "-o", lib], input=source, text=True, check=True)
    fn = ct.CDLL(str(lib)).llfx_process
    fn.argtypes = [ct.c_void_p, ct.c_char_p, ct.c_void_p, ct.c_uint]
    fn.restype = None
    return fn


def render(x, mode, gain=50, tone=50, cab=1, vol=50, state=None,
           process=compile_host("probe", src.read_text())):
    if state is None:
        state = ct.create_string_buffer(size)
    buf = np.repeat(np.rint(x * FS).astype(np.int32), 2)
    process(state, bytes([mode, gain, tone, cab, vol] + [0]*11), buf.ctypes.data, len(x))
    assert np.array_equal(buf[::2], buf[1::2])
    return buf[::2]/FS


def sine(hz, level, n=24000):
    return 10**(level/20)*np.sin((2*np.pi*hz/48000)*np.arange(n))


def db(x):
    return 20*np.log10(np.maximum(1e-12, np.abs(x)))


def rms(x):
    return np.sqrt(np.mean(x*x))


def detector(source):
    # Read the modeled C106 voltage at the end of each DMA8 slice.
    tap = compile_host("gate", source + """
float read_gate(Rockman *s) { return s->z.gate; }
""")
    read = ct.CDLL(str(work/"gate.so")).read_gate
    read.argtypes = [ct.c_void_p]
    read.restype = ct.c_float
    x = np.concatenate((sine(500, -12, 14400), np.zeros(9600)))
    for mode, name in enumerate(modes):
        for gain in (0, 50, 100):
            state = ct.create_string_buffer(size)
            v = []
            for i in range(0, len(x), 8):
                render(x[i:i+8], mode, gain, state=state, process=tap)
                v.append(read(state))
            hold = max(v[1700:1800])
            attack = (1 + np.argmax(np.array(v[:1800]) >= .9*hold))/6
            release = np.flatnonzero(np.array(v[1800:]) < v[1799]/np.e)[0]/6
            reduction = db(37/(2+35*(1-hold)**2))
            assert 0 < hold < 1 and 0 < attack < 10 and 40 < release < 95
            print(name, gain, "t90 ms, decay ms, GR dB", *np.round([attack, release, reduction], 2),
                  file=sys.stderr)


def check_cabinet(freqs):
    # Evaluate the RC network directly on the bilinear frequency axis.
    for f in freqs:
        s = 1j*96000*np.tan(np.pi*f/48000)
        passive = (1+8200*33e-9*s)/(1+92326*33e-9*s)
        a = ((2+1e-4*s)*(2+8.2e-4*s)-1)/(1+1e-4*s*(2+8.2e-4*s))
        b = (2+1.5e-4*s)/(1+8.2e-6*s*(2+1.5e-4*s))
        c = 1/(1+2.08e-5*s+47e-9*1e-9*13000*3900*s*s)
        x = sine(f, -50)
        measured = db(rms(render(x, 1)[-4800:])/rms(render(x, 1, cab=0)[-4800:]))
        assert abs(measured-db(.5*passive*a*b*c)) < .01, (f, measured)


def measure():
    chord = np.array(stimulus()[::2])/FS
    step = np.concatenate([sine(500, d) for d in (-48, -12, -48)])
    freqs = [80, 250, 500, 1000, 1600, 3200, 4000, 8000]
    # Expand the shared core so the cabinet and LED substitutions stay local.
    core = src.with_name("rockman-core.h").read_text().replace("#pragma once\n", "")
    source = src.read_text().replace('#include "rockman-core.h"', core)
    detector(source)
    shelf = "x += s->shelf*(x-low(x,&z->tone,s->pole));"
    assert source.count(shelf) == 1
    flat = compile_host("flat", source.replace(shelf, ""))
    check_cabinet(freqs)
    print("mode,gain,rms,peak,off_rms,fundamental,thd_pct,attack,held,recovery,end",
          *freqs, sep=",")
    for mode, name in enumerate(modes):
        for gain in (0, 50, 100):
            y = render(chord, mode, gain)
            bypass = render(chord, mode, gain, cab=0)
            assert np.array_equal(y, bypass) == (mode == 0)
            assert not render(chord, mode, gain, vol=0).any()
            assert 0 < max(abs(y)) < 1 and 0 < max(abs(bypass)) < 1
            for cab, out in enumerate([bypass, y]):
                assert np.array_equal(out, render(chord, mode, gain, cab=cab, process=flat))
                a = db([rms(render(sine(4000, -60), mode, gain, t, cab)[-4800:])
                        for t in (0, 50, 100)])
                np.testing.assert_allclose(a-a[1], [-4.404, 0, 4.404], atol=.02)
            p = render(sine(500, -18), mode, gain)[-9600:]
            h = np.abs(np.fft.rfft(p))*2/len(p)
            thd = 100*np.linalg.norm(h[200::100])/h[100]
            resp = db([rms(render(sine(f, -80, 9600), mode, gain)[-4800:]) for f in freqs])
            r = render(step, mode, gain)
            dyn = db([rms(r[i:i+480]) for i in [24000, 47520, 48480, 71520]])
            print(name, gain, *np.round([db(rms(y)), db(max(abs(y))), db(rms(bypass)),
                                         db(h[100]), thd, *dyn, *(resp-resp[2])], 2), sep=",")
    state = ct.create_string_buffer(size)
    switched = np.concatenate([render(chord[i:i+8], 0, cab=(i//8)%2, state=state)
                               for i in range(0, len(chord), 8)])
    assert np.array_equal(switched, render(chord, 0))
    # Keep the front end identical and change only the LED integration.
    led = "limit(x,&z->led,1.65f)"
    assert source.count(led) == 1
    direct = compile_host("direct", source.replace(led, "(x>1.65f?1.65f:x< -1.65f?-1.65f:x)"))
    spur = []
    for opts in ({"process": direct}, {}):
        p = render(sine(3700, -18), 3, 100, cab=0, **opts)[-9600:]
        h = np.abs(np.fft.rfft(p))
        fundamental = h[740]
        h[::740] = 0
        spur.append(db(np.linalg.norm(h)/fundamental))
    print("Non-harmonic dBc, direct vs ADAA", *spur, file=sys.stderr)
    assert spur[1] < spur[0]


if __name__ == "__main__":
    measure()
