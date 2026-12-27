"""Measure standalone pitch, octave folding and repeated shifts in the stereo tail."""
import ctypes as ct
from pathlib import Path
import subprocess
import numpy as np

probe = """
#include "schimverb.c"
void run(float *x, unsigned n, int semitones)
{
    Reverb r = {0};
    float ratio = exp2_control(semitones / 12.f);
    r.s.amount = 1;
    r.s.ratio = r.s.shift.ratio = ratio;
    for (unsigned i = 0; i < n; ++i) {
#ifdef SCHIMVERB_F3
        write_tap(&r, F3, x[i]);
        x[i] = transpose(&r, 0);
        --r.s.cursor;
        ++r.s.age;
#else
        x[i] = transpose(&r.s.shift, r.history, x[i], ratio, 1.f);
#endif
    }
}
"""


def shift(lib, hz, interval):
    x = np.sin(np.arange(60000) * 2 * np.pi * hz / 24000).astype("f")
    lib.run(ct.c_void_p(x.ctypes.data), len(x), interval)
    return x[12000:].astype(float)


def pitch(lib, hz, interval):
    y = shift(lib, hz, interval)
    f = np.argmax(abs(np.fft.rfft(y * np.hanning(len(y)), 192000))) / 8
    return 1200 * np.log2(f / hz) - 100 * interval


def tail(lib, size, interval):
    hz = 440 if interval < 0 else 220
    p = (ct.c_uint8 * 44)(90, 65, 75, interval + 12, 100, 61, 0, 0, 40, 30, 1)
    x = np.zeros((72000, 2), dtype="i")
    x[:14400] = (1e6 * np.sin(np.arange(14400)*2*np.pi*hz/48000))[:, None]
    state = ct.create_string_buffer(size)
    lib.llfx_process(state, p, ct.c_void_p(x.ctypes.data), len(x))
    y = x[18000:].astype(float)
    spectrum = (abs(np.fft.rfft(y * np.hanning(len(y))[:, None], axis=0))**2).sum(axis=1)
    freq = np.fft.rfftfreq(len(y), 1/48000)
    targets = hz * 2**(np.arange(4) * interval / 12)
    return [10*np.log10(spectrum[abs(freq-f) < max(6, .02*f)].sum()/spectrum.sum()) for f in targets]


for mode, size in (("sola", 56936), ("f3", 51508)):
    work = Path("build/schimverb") / mode
    work.mkdir(parents=True, exist_ok=True)
    subprocess.run(["cc", "-O2", "-shared", "-fPIC", "-ffp-contract=off", "-Isdk/llfx",
                    "-Imodules/pedal-effects", "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1",
                    *(["-DSCHIMVERB_F3"] if mode == "f3" else []),
                    "-x", "c", "-", "-o", work / "probe.so"], input=probe, text=True, check=True)
    lib = ct.CDLL(str(work / "probe.so"))
    notes = 110 * 2**(np.arange(-5, 25, 2)/12)
    errors = [abs(pitch(lib, f, i)) for f in notes for i in range(-12, 13) if i]
    print(mode, "absolute cents, median/p95/max", np.percentile(errors, [50, 95, 100]))
    assert np.percentile(errors, 95) < 2 and max(errors) < 10
    base = np.linalg.norm(shift(lib, 1000, 12))
    alias = [20*np.log10(np.linalg.norm(shift(lib, f, 12))/base)
             for f in (6001, 6500, 7000, 8000, 9000, 10000)]
    print("octave stopband, dB", np.round(alias, 1))
    assert max(alias) < -28
    for interval in (-12, -5, 7, 12):
        levels = tail(lib, size, interval)
        print(interval, "source and first three shifted bands, dB", np.round(levels, 1))
        assert min(levels[1:]) > -22
