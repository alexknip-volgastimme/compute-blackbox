"""Fit the eight cabinet folders offline. The archive is never extracted."""
import argparse
import io
import zipfile
from multiprocessing import Pool
from pathlib import Path

import numpy as np
from scipy.io.wavfile import read
from scipy.ndimage import gaussian_filter1d
from scipy.optimize import least_squares
from scipy.signal import resample_poly, sosfreqz

MICS = ("Balanced", "Bright", "Dark", "Dark 2", "Fat", "Thin")
F = 80 * 2 ** (np.arange(-60, 377) / 48)
TAN = np.tan(np.pi * F / 48000)
BAND = (F >= 80) & (F <= 8000)
WEIGHT = np.where(BAND, 1., .48)
SECTIONS = 12


def load(archive, cab, mic):
    suffix = " " + mic + " Celestion.wav"
    names = [s for s in archive.namelist() if s.startswith(f"{cab}/") and s.endswith(suffix)]
    if len(names) != 1:
        raise ValueError(f"Expected one {mic} measurement in folder {cab}")
    name = names[0]
    rate, h = read(io.BytesIO(archive.read(name)))
    shape = (24000, 2) if mic == "Room Stereo" else (24000,)
    if rate != 48000 or h.dtype != np.int32 or h.shape != shape:
        raise ValueError(f"Unsupported recording {name}")
    return h.astype(float) / 2**31


def db(h):
    return 20 * np.log10(np.maximum(abs(h), 1e-10))


def fft(h):
    return np.interp(F, np.fft.rfftfreq(131072, 1/48000), db(np.fft.rfft(h, 131072)))


def smooth(y):
    return gaussian_filter1d(y, 8 / 2.355)


def error(y):
    return np.std(y[BAND])


def response(v):
    # Bilinear HP + LP followed by variable-bandwidth peaking sections.
    hz, q = np.exp(v[:2]), np.exp(v[2:4])
    w = TAN / np.tan(np.pi * hz[:, None] / 48000)
    t = (1-w*w)**2 + (w/q[:, None])**2
    base = 40*np.log10(w[0]) - 10*np.log10(t).sum(0)
    freq, quality, gain = v[4:].reshape(-1, 3).T
    u = TAN / np.tan(np.pi*np.exp(freq[:, None])/48000)
    k = ((u-1/u)*np.exp(quality[:, None]))**2
    a = 10**(gain[:, None]/20)
    return base + 10*np.log10((k+a)/(k+1/a)).sum(0)


def optimize(y):
    def residual(v):
        x = response(v) - y
        return (x - np.average(x, weights=WEIGHT**2)) * WEIGHT

    v = np.log([75, 5200, 1, .75])
    for j in range(SECTIONS-1):
        if j:
            e = residual(v)
            i = np.argmax(abs(e))
            v = np.r_[v, np.log(F[i]), np.log(min(1+j*.6, 5)), -np.clip(e[i], -15, 15)]
        low = np.r_[np.log([22, 1100, .35, .35]), np.tile([np.log(30), np.log(.3), -22], j)]
        high = np.r_[np.log([300, 15000, 3, 2]), np.tile([np.log(19000), np.log(11), 22], j)]
        v = least_squares(residual, v, bounds=(low, high), max_nfev=60, ftol=1e-6).x
    return v


def quantize(x, bits):
    # Positive binary floats, 5 exponent bits biased from IEEE exponent 99.
    shift = 28-bits
    scaled = int(np.float32(x).view(np.uint32)) - (99 << 23)
    code = max(0, (scaled + (1 << (shift-1))) >> shift)
    assert code < 1 << bits
    return code, float(np.uint32((99 << 23) + (code << shift)).view(np.float32))


def pack(v):
    rows, words = [], []
    peaks = v[4:].reshape(-1, 3)
    for i, (freq, quality, gain) in enumerate([(v[0], v[2], 0), (v[1], v[3], 0), *peaks]):
        w = np.exp(freq) * np.pi / 24000
        a = 10**(gain/40)
        alpha = np.sin(w) / (2*np.exp(quality)*a)
        # Store distances from the unit circle/DC to preserve bass precision.
        c0, c = quantize(2*(1-np.cos(w))/(1+alpha), 11)
        d0, d = quantize(2*alpha/(1+alpha), 10)
        t0, t = quantize(abs(alpha*(a*a-1)/(1+alpha)), 10)
        words.append(c0 | d0 << 11 | t0 << 21 | int(gain < 0) << 31)
        a1, a2 = c+d-2, 1-d
        assert abs(a2) < 1 and abs(a1) < 1+a2
        if i < 2:
            b = c/4 if i else 1-d/2-c/4
            numerator = [b, 2*b if i else -2*b, b]
        else:
            t = -t if gain < 0 else t
            numerator = [1+t, a1, a2-t]
        rows.append([*numerator, 1, a1, a2])
    return words, np.asarray(rows, dtype=np.float32)


def fit(job):
    cab, mic, h = job
    y = smooth(fft(h))
    words, sos = pack(optimize(y))
    actual = db(sosfreqz(sos, worN=F, fs=48000)[1])
    return words, sos, error(smooth(actual)-y), error(smooth(fft(h[:512]))-y)


def profiles(archive):
    for cab in range(1, 9):
        for mic in MICS:
            yield cab, mic, load(archive, cab, mic)
    for cab in (3, 4):
        yield cab, "Rear", load(archive, cab, "Rear")


def room(h):
    # Keep one arrival per window. Stereo power differences steer the taps.
    # Limit the latest arrival to 32 ms so all taps have room for predelay.
    boundaries = [2, 4, 6, 9, 12, 16, 21, 26, 32]
    taps = []
    for lo, hi in zip(boundaries, boundaries[1:]):
        start = lo*48
        power = h[start:hi*48].reshape(-1, 12, 2)**2
        k = np.argmax(power.sum(axis=(1, 2)))
        left, right = power[k].sum(axis=0)
        pan = np.clip(1.5*(left-right)/(left+right), -.95, .95)
        t = start + 12*k
        sign = np.sign(h[t:t+12].ravel()[np.argmax(abs(h[t:t+12]))])
        mid = sign*np.sqrt(left+right)
        taps.append([t//2, mid, mid*pan])
    taps = np.asarray(taps)
    taps[:, 1:] *= 32768 * .52 / np.linalg.norm(taps[:, 1])
    return np.rint(taps).astype(int)


def calibration(loops):
    # Median -2 dB on five guitar DIs, four channels, Stomp off/on.
    import ctypes as ct
    import subprocess
    from tempfile import TemporaryDirectory

    with TemporaryDirectory() as tmp:
        lib = Path(tmp)/"amp.so"
        subprocess.run(["cc", "-O2", "-shared", "-fPIC", "-Isdk/llfx", "-DLLFX_HEADROOM=1",
                        "-DLLFX_SAMPLE_RATE=48000", "modules/pedal-effects/ritmik-amp/amp.c",
                        "-o", lib], check=True)
        run = ct.CDLL(str(lib)).llfx_process
        run.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_void_p, ct.c_uint]
        run.restype = None
    spectra = []
    for name in ("chug", "chords", "lead", "arpeggio", "riff"):
        fs, x = read(loops/(name+".wav"))
        assert x.ndim == 1 and fs == 44100
        x = resample_poly(x.astype(float), 160, 147)[:48000]
        assert len(x) == 48000
        for channel in range(4):
            for stomp in (0, 1):
                p = bytes([channel, 45, 50, 50, 50, 50, 70, 35, stomp])
                pcm = np.repeat(x*256, 2).astype(np.int32)
                state = ct.create_string_buffer(272)
                for frame in range(0, len(x), 16):
                    run(state, p, pcm.ctypes.data + frame*8, 16)
                energy = abs(np.fft.rfft(pcm[::2], 65536))**2
                spectra.append(energy / energy.sum())
    return np.array(spectra)


def emit(archive, loops, words, filters):
    spectra = calibration(loops)
    lines = ["// Generated by fit.py from the supplied 8cabs archive. No PCM.",
             "static const Bank bank BANK_DATA = {", "    .models = {"]
    for codes, sos in zip(words, filters):
        _, h = sosfreqz(sos, worN=np.linspace(0, np.pi, 32769))
        gain = 10**(-2/20) / np.sqrt(np.median(spectra @ abs(h)**2))
        lines.append("        {{" + ", ".join(f"0x{v:08x}" for v in codes)
                     + f"}}, {gain:.9e}f}},")
    lines.extend(["    },", "    .rooms = {"])
    for cab in range(1, 9):
        taps = room(load(archive, cab, "Room Stereo"))
        lines.append("        {" + ", ".join(f"{{{t}, {m}, {s}}}" for t, m, s in taps) + "},")
    lines.extend(["    },", "};", ""])
    Path(__file__).with_name("bank.h").write_text("\n".join(lines))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("loops", type=Path)
    args = parser.parse_args()
    with zipfile.ZipFile(args.archive) as archive, Pool(3) as pool:
        jobs = list(profiles(archive))
        results = pool.map(fit, jobs, chunksize=1)
        words, filters, fitted, short = zip(*results)
        print("Cabinet / MIC / model error (dB) / first 512 samples error (dB)")
        for (cab, mic, _), model, reference in zip(jobs, fitted, short):
            print(f"{cab} {mic:10} {model:.3f} {reference:.3f}")
        print(f"Mean {np.mean(fitted):.3f} {np.mean(short):.3f}")
        emit(archive, args.loops, words, filters)
