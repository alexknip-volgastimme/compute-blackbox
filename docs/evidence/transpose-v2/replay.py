# SPDX-License-Identifier: GPL-3.0-or-later
"""Run from the repo root with the Pitschmaschine assets/loops path as argument."""

import csv
import ctypes as c
import subprocess
import sys
from contextlib import contextmanager
from pathlib import Path

import numpy as np
from scipy.io import wavfile
from scipy.signal import find_peaks, resample_poly

baseline = "2784de80803e630cc78d6ebf8614ff7e31a4a05e"
loops = Path(sys.argv[1])
path = Path("build/transpose-v2")
path.mkdir(exist_ok=True, parents=True)


def build(tag):
    source = Path("modules/pedal-effects/transpose.c")
    if tag == "v1":
        (path / "transpose.c").write_bytes(
            subprocess.check_output(["git", "show", f"{baseline}:{source}"])
        )
    include = path if tag == "v1" else source.parent
    so = path / (tag + ".so")
    subprocess.run(
        [
            "clang",
            "-shared",
            "-fPIC",
            "-O3",
            f"-I{include}",
            f"-I{source.parent}",
            "-Isdk/llfx",
            "-DLLFX_SAMPLE_RATE=48000",
            "-DLLFX_HEADROOM=1",
            Path(__file__).with_name("probe.c"),
            "-o",
            so,
        ],
        check=True,
    )
    render = c.CDLL(str(so)).render
    render.restype = None
    return render


def di(name):
    fs, x = wavfile.read(loops / (name + ".wav"))
    assert fs == 44100 and x.ndim == 1
    x = resample_poly(x.astype(float), 160, 147)
    return x * 10 ** (-0.9) / np.mean(x * x) ** 0.5


def run(lib, x, s=-2, a=0, m=0, lat=False):
    x = np.ascontiguousarray(x[: len(x) // 8 * 8] * 2**23, dtype="i")
    y = x.copy()
    lag = np.zeros(len(range(4800, len(x) - 3840, 960)), dtype="i")
    lib(
        s,
        a,
        m,
        c.c_void_p(x.ctypes.data),
        c.c_void_p(y.ctypes.data),
        len(x),
        c.c_void_p(lag.ctypes.data if lat else 0),
    )
    return y / 2**23, lag / 48


freq = [30.87, 41.2, 61.74, 73.42, 82.41, 110, 220, 440]
t = np.arange(96000) / 48000


def spect(y, f, s):
    z = y[12000:]
    tt = t[12000:]
    w = np.hanning(len(z))
    q = f * 2 ** (s / 12)
    proj = lambda p: abs(np.dot(z * w, np.exp(-2j * np.pi * p * tt))) * 2 / w.sum()
    db = lambda x: 20 * np.log10(max(x, 1e-10))
    a = proj(q)
    orig = proj(f)
    sp = abs(np.fft.rfft(w * z, 262144))
    k = sp.argmax()
    left, b, r = np.log(sp[k - 1 : k + 2])
    hz = (k + 0.5 * (left - r) / (left + r - 2 * b)) * 48000 / 262144
    sp[max(0, k - 8) : k + 9] = 0
    return [
        1200 * np.log2(hz / q),
        db(a / 0.18),
        db(orig / a),
        db(sp.max() * 2 / w.sum() / a),
    ]


def chord(y, fs, s):
    z = y[12000:]
    w = np.hanning(len(z))
    a = abs(np.fft.rfft(w * z, 131072)) ** 2
    f = np.arange(len(a)) * 48000 / 131072
    mask = np.min(abs(f[None, :] - np.array(fs)[:, None] * 2 ** (s / 12)), axis=0) < 2
    return 10 * np.log10(a[mask].sum() / a.sum())


@contextmanager
def table(name, header):
    with (path / (name + ".csv")).open("w", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(header.split())
        yield writer


v1 = build("v1")
v2 = build("v2")
modes = [("v1", v1, 0), ("guitar", v2, 0), ("bass", v2, 1)]
shifts = [-1, -2, -3, -4, -5, -6, -7, -12]


def data(w, *fields):
    w.writerow(
        [
            round(float(f), 3) if isinstance(f, (float, np.floating)) else f
            for f in fields
        ]
    )


def env(x):
    z = x[: len(x) // 48 * 48].reshape(-1, 48)
    return np.sqrt(np.convolve(np.mean(z**2, axis=1), np.ones(4) / 4, "same"))


def hits(x):
    z = env(x)
    rise = z[4:] - z[:-4]
    return find_peaks(rise, height=0.06, distance=30, prominence=0.045)[0] + 2


def matching(x, y):
    a = hits(x)
    b = hits(y)
    a = a[(a >= 80) & (a < len(x) // 48 - 80)]
    a = np.array([i for i in a if not any((a > i) & (a <= i + 60))])
    d = []
    extra = 0
    for i in a:
        sel = b[(b >= i - 2) & (b <= i + 60)]
        if len(sel):
            d.append(sel[0] - i)
            extra += len(sel) - 1
    e, f = env(x), env(y)
    c = np.array(
        [np.corrcoef(e[80:-80], f[80 + j : len(e) - 80 + j])[0, 1] for j in range(61)]
    )
    return [
        c.argmax(),
        c.max(),
        len(a),
        len(a) - len(d),
        extra,
        *([np.median(d), np.percentile(d, 90)] if d else ["", ""]),
    ]


with table(
    "di",
    "loop mode shift attack n median_ms p90_ms worst_ms censored80 envelope_lag_ms envelope_r isolated_rises unmatched extra rise_median_ms rise_p90_ms peak_fs",
) as w:
    for name in ["chug", "riff", "chords", "arpeggio", "lead"]:
        x = di(name)
        for s in shifts:
            for a in [0, 50, 100] if s in (-2, -5, -12) else [0]:
                for mode, lib, m in modes:
                    y, lag = run(lib, x, s, a, m, lat=True)
                    if mode == "v1":
                        ref = y.copy()
                        lags = lag.copy()
                    if mode == "bass":
                        assert np.array_equal(ref, y) and np.array_equal(lags, lag)
                    data(
                        w,
                        name,
                        mode,
                        s,
                        a,
                        len(lag),
                        *np.percentile(lag, [50, 90, 100]),
                        sum(lag >= 80),
                        *matching(x, y),
                        abs(y).max(),
                    )
        print(name, flush=True)

with table(
    "tones", "mode hz shift cents target_db original_dbc spur_dbc residual_dbc"
) as w:
    for mode, lib, m in modes:
        for f in freq:
            x = 0.18 * np.sin(t * 2 * np.pi * f)
            for s in shifts + [1, 2, 7, 12]:
                y, _ = run(lib, x, s, 0, m)
                err, amp, orig, spur = spect(y, f, s)
                z = y[12000:]
                tt = t[12000:]
                h = np.hanning(len(z))
                rot = np.exp(2j * np.pi * f * 2 ** (s / 12 + err / 1200) * tt)
                a = 2 * np.dot(h * z, rot.conj()) / h.sum()
                res = 10 * np.log10(
                    np.sum(h * (z - (a * rot).real) ** 2) / np.sum(h * z * z)
                )
                data(w, mode, f, s, err, amp, orig, spur, res)
        print(mode, flush=True)

with table("chords", "mode chord shift energy_in_target_bands_db") as w:
    for mode, lib, m in modes:
        for title, fs in [
            ("E5", [82.41, 123.47, 164.81]),
            ("E", [82.41, 123.47, 164.81, 207.65, 246.94, 329.63]),
            ("A", [110, 164.81, 220, 277.18, 329.63]),
        ]:
            x = 0.06 * sum(np.sin(2 * np.pi * f * t) for f in fs)
            for s in shifts:
                data(w, mode, title, s, chord(run(lib, x, s, 0, m)[0], fs, s))

with table("active", "loop mode shift n median_ms p90_ms worst_ms censored80") as w:
    for name in ["chug", "riff", "chords", "arpeggio", "lead"]:
        x = di(name)
        sel = np.array(
            [
                max(abs(x[i : i + 240])) > 0.04
                for i in range(4800, len(x) // 8 * 8 - 3840, 960)
            ]
        )
        for mode, lib, m in modes[:2]:
            for s in shifts:
                lag = run(lib, x, s, 0, m, lat=True)[1][sel]
                data(
                    w,
                    name,
                    mode,
                    s,
                    len(lag),
                    *np.percentile(lag, [50, 90, 100]),
                    sum(lag >= 80),
                )

with table(
    "gestures",
    "mode gesture shift attack peak_fs rms_fs max_step_fs first_frame final_20ms_peak",
) as w:
    for gesture in ["bend", "vibrato", "legato", "decay"]:
        hz = {
            "bend": 110 * 2 ** (np.clip(t - 0.35, 0, 1) / 6),
            "vibrato": 220 * 2 ** (0.03 * np.sin(2 * np.pi * 6 * t)),
            "legato": np.array([82.41, 110, 146.83, 98, 123.47, 87.31, 110, 98])[
                (t * 4).astype(int)
            ],
            "decay": 110 + 0 * t,
        }[gesture]
        ph = np.cumsum(hz) * 2 * np.pi / 48000
        x = (0.17 * np.sin(ph) + 0.05 * np.sin(2 * ph)) * (
            np.exp(-5 * t) if gesture == "decay" else np.minimum(1, (2 - t) * 5)
        )
        x = np.r_[np.zeros(4800), x, np.zeros(4800)]
        for mode, lib, m in modes:
            for s in [-1, -2, -5, -7, -12, 1, 2, 7, 12]:
                for a in [0, 50, 100]:
                    y = run(lib, x, s, a, m)[0]
                    if mode == "bass" or (mode == "guitar" and s > 0):
                        assert np.array_equal(run(v1, x, s, a)[0], y)
                    data(
                        w,
                        mode,
                        gesture,
                        s,
                        a,
                        max(abs(y)),
                        np.std(y),
                        max(abs(np.diff(y))),
                        np.where(abs(y[4800:]) > 0.001)[0][0],
                        max(abs(y[-960:])),
                    )
    print("gestures", flush=True)

# Use the trailing 8 ms detector for counts. The shorter centered detector
# also responds to cycles of low notes, particularly on octave drops.
for key, pre, low, high in [("strikes", 0, 0.04, 0.085), ("picks", 3, 0.064, 0.105)]:
    centered = pre > 0
    with table(
        key,
        "mode shift attack gap_ms first_frame repeat_median_ms repeat_p90_ms repeat_max_ms missed extra",
    ) as w:
        rng = np.random.default_rng(42)
        for gap in [0, 10, 15, 20, 30]:
            seq = [np.zeros(4800)]
            for i in range(40):
                u = t[: 3600 - gap * 48]
                f = [82.41, 110, 98, 123.47][i % 4]
                seq += [
                    0.27 * np.cos(2 * np.pi * f * u) * np.exp(-u * 51)
                    + 0.12 * rng.normal(size=len(u)) * np.exp(-u * 800),
                    np.zeros(gap * 48),
                ]
            x = np.concatenate(seq + [np.zeros(4800)])
            for mode, lib, m in modes:
                for s in [-1, -2, -5, -7, -12]:
                    for a in [0, 50, 100]:
                        y = run(lib, x, s, a, m)[0]
                        e = (
                            env(y)
                            if centered
                            else np.sqrt(
                                np.convolve(
                                    np.mean(y.reshape(-1, 48) ** 2, axis=1),
                                    np.ones(8) / 8,
                                    "full",
                                )
                            )
                        )
                        d = []
                        extra = 0
                        for i in range(1, 40):
                            j = 100 + i * 75
                            # Count RMS upcrossings, rearm below a lower threshold.
                            armed = e[j - pre - 1] < low
                            peaks = []
                            for k in range(j - pre, j + 70 - (1 if centered else 0)):
                                if e[k] < low:
                                    armed = True
                                if armed and e[k] > high:
                                    peaks.append(k - j)
                                    armed = False
                            if peaks:
                                d.append(peaks[0])
                                extra += len(peaks) - 1
                        data(
                            w,
                            mode,
                            s,
                            a,
                            gap,
                            np.where(abs(y[4800:]) > 0.001)[0][0],
                            *np.percentile(d, [50, 90, 100]),
                            39 - len(d),
                            extra,
                        )
        print("picks", flush=True)

wavfile.write(
    path / "input.wav",
    48000,
    (np.r_[np.zeros(4800), di("chug")[:24000]] * 32768).astype("<i2"),
)
