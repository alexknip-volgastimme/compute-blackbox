"""Offline CABINET v5 fitter. Run with OPENBLAS_NUM_THREADS=1, see README.md."""
import argparse
import importlib.util
import io
import re
import zipfile
from multiprocessing import Pool
from pathlib import Path

import numpy as np
from scipy.io.wavfile import read
from scipy.ndimage import gaussian_filter1d
from scipy.optimize import least_squares
from scipy.signal import resample_poly

HERE = Path(__file__).resolve().parent
OLD = HERE.parents[2] / 'archive/llfx/cabinet/v4'
spec = importlib.util.spec_from_file_location('v4', OLD / 'fit.py')
v4 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(v4)

FS, N = 48000, 65536
HZ = np.fft.rfftfreq(N, 1/FS)
OMEGA = 2*np.pi*HZ/FS
FINE = 80 * 2**(np.arange(-208, 769)/96)
F = FINE[::2]
S = 1j*np.tan(np.pi*F/FS)
Z = np.exp(-2j*np.pi*F/FS)
EXTRA = ('Marshall 1960 Vintage', 'Marshall 1960A', 'Modern Custom')
DB = 20/np.log(10)
db = v4.db


def replacement(rooms, cab, mic):
    folder = 'orange' if cab == 3 else 'ann'
    return v4.load(rooms, folder, 'Dark2' if cab == 4 and mic == 'Dark 2' else mic)


def measurements(archive, rooms, extra):
    with zipfile.ZipFile(archive) as z:
        for cab in range(1, 9):
            for mic in v4.MICS:
                yield cab, mic, (replacement(rooms, cab, mic) if cab in (3, 4)
                                 else v4.load(z, cab, mic))
        yield 3, 'Rear', replacement(rooms, 3, 'Rear')
    with zipfile.ZipFile(extra) as z:
        for cab, name in enumerate(EXTRA, 9):
            for i in range(1, 4):
                rate, x = read(io.BytesIO(z.read(f'+cabs/{name}/{name} {i}.wav')))
                assert rate == 96000 and x.ndim == 1 and x.dtype == np.int32
                yield cab, str(i), resample_poly(x.astype(float)/2**31, 1, 2)


def originals():
    rows = []
    for line in (OLD/'bank.h').read_text().splitlines():
        if '0x' in line:
            codes = [int(x, 16) for x in re.findall('0x[0-9a-f]+', line)]
            assert len(codes) == 12 and not any(k >> 21 for k in codes[:2])
            rows.append((codes, float(line.split('}, ')[1].split('f')[0])))
    assert len(rows) == 50
    return rows


def split_phase(h):
    # A finite IR cannot identify physical distance. Cap the dominant
    # minimum-phase correlation lag by the low end of the excess group delay.
    H = np.fft.rfft(h, N)
    cep = np.fft.irfft(np.log(np.maximum(abs(H), 1e-8)))
    cep[1:N//2] *= 2
    cep[N//2+1:] = 0
    M = np.exp(np.fft.rfft(cep))
    correlation = np.fft.irfft(H*M.conj())
    peak = np.argmax(abs(correlation[:len(h)]))
    phase = np.unwrap(np.angle(H/M))
    slope = -np.diff(phase[::400])[1:19]/OMEGA[400]
    lag = int(max(0, np.floor(min(peak, np.percentile(slope, 5)))))
    return H, M, lag


def warp(hz):
    return np.tan(np.pi*hz/FS)


def unpack(code, width):
    return float(np.uint32((99 << 23) + (int(code) << (28-width))).view(np.float32))


def decode(word):
    c = unpack(word & 2047, 11)
    d = unpack((word >> 11) & 1023, 10)
    t = unpack((word >> 21) & 1023, 10)
    return c, d, -t if word >> 31 else t


def from_words(words):
    rows = []
    for j, word in enumerate(words):
        c, d, t = decode(word)
        a = np.sqrt(1+2*t/d) if j >= 2 else 1.
        w = np.sqrt(c/(4-c-2*d))
        rows.append([np.log(w), np.log(c/(2*w*d*a)), 2*DB*np.log(a)])
    return np.array(rows).ravel()


def pack(v):
    # Use the same binary floats and peaking numerator as v4.
    peaks = v.reshape(-1, 3).copy()
    peaks[:, 0] = np.log(np.arctan(np.exp(peaks[:, 0]))*FS/np.pi)
    return v4.pack(np.r_[peaks[:2, 0], peaks[:2, 1], peaks[2:].ravel()])[0]


def response(words, z=Z):
    rows = []
    for j, word in enumerate(words):
        c, d, t = decode(word)
        a1 = float(np.float32(c+d)-np.float32(2))
        a2 = float(np.float32(1-d))
        assert abs(a2) < 1 and abs(a1) < 1+a2
        den = 1 + a1*z + a2*z*z
        if j == 0:
            rows.append(float(np.float32(1-.5*d-.25*c))*(1-z)**2/den)
        elif j == 1:
            rows.append(.25*c*(1+z)**2/den)
        else:
            rows.append(1+t*(1-z*z)/den)
    return np.array(rows)


def cascade(v):
    """Complex response and log derivatives in log prewarped frequency, log Q, gain dB."""
    w, q, g = v.reshape(-1, 3).T
    x = S/np.exp(w[:, None])
    xx = x*x
    a = np.exp(g[:, None]/(2*DB))
    y = x/np.exp(q[:, None])
    b, d = y*a, y/a
    num, den = 1+xx+b, 1+xx+d
    num[0], num[1] = xx[0], 1
    dw = (2*xx+d)/den
    dw[0] -= 2
    dw[2:] -= ((2*xx+b)/num)[2:]
    dq = d/den
    b[:2] = 0
    dg = (dq+b/num)/(2*DB)
    dg[:2] = 0
    dq -= b/num
    jac = np.stack((dw, dq, dg), axis=1).reshape(len(v), -1)
    return (num/den).prod(0), jac


def ap_response(v, s=S):
    if not len(v):
        return np.ones(len(s), complex)
    x = s/np.exp(v[0])
    den = 1+x if len(v)==1 else 1+x*x+x/np.exp(v[1])
    return den.conj()/den


def ap_codes(v):
    if not len(v):
        return (0, 0)
    w = np.exp(v[0])
    if len(v)==1:
        return 0, v4.quantize(2*w/(1+w), 10)[0]
    b = w/np.exp(v[1])
    norm = 1+w*w+b
    return v4.quantize(4*w*w/norm, 11)[0], v4.quantize(2*b/norm, 10)[0]


def ap_actual(codes, z=Z):
    i, j = codes
    if not j:
        return np.ones(len(z), complex)
    d = unpack(j, 10)
    a2 = float(np.float32(1-d))
    assert abs(a2) < 1
    if not i:
        return (z-a2)/(1-a2*z)
    a1 = float(np.float32(unpack(i, 11)+d)-np.float32(2))
    assert abs(a1) < 1+a2
    return 1-d*(1-z*z)/(1+a1*z+a2*z*z)


class Target:
    def __init__(self, cab, h):
        H, M, self.lag = split_phase(h)
        aligned = H*np.exp(1j*OMEGA*self.lag)
        self.ref = np.interp(F, HZ, aligned)
        self.band = (F >= (30 if cab in (7, 8) else 80)) & (F <= 8000)
        self.weight = np.where(self.band, 1., np.where(F < 13500, .34, .13))
        self.weight[(F >= 1500) & (F <= 6000)] *= 1.22
        if cab in (7, 8):
            self.weight[(F >= 30) & (F <= 250)] *= 1.4
        self.weight /= np.linalg.norm(self.weight)
        raw = np.interp(FINE, HZ, db(H))
        self.raw = raw[::2]
        sixth, twelfth, narrow = (gaussian_filter1d(raw, k/2.355)[::2] for k in (16, 8, 3))
        self.targets = [sixth, twelfth, np.where((F>=1500)&(F<=6000), narrow,
                                               np.where(F<250, twelfth, .5*(twelfth+narrow)))]
        # Linear-frequency quadrature gives the Parseval time error.
        # Blend with energy per octave to retain LF phase sensitivity.
        self.energy = np.sqrt(.55*F/1500 + .45)*np.where(self.band, 1., .48)
        self.energy /= np.linalg.norm(self.energy*self.ref)
        self.polarity = 1 if np.vdot(self.ref*F, np.interp(F, HZ, M)).real>0 else -1

    def residual(self, H, y, ap, jac=None):
        e = db(H)-y
        e -= e @ (self.weight**2)
        r = e*self.weight
        if jac is not None:
            mag = jac.real*DB
            J = (mag-(mag @ (self.weight**2))[:, None])*self.weight
        if ap is not None:
            f = ap*H*self.energy
            norm = np.linalg.norm(f)
            f /= norm
            diff = (f-self.ref*self.energy)*4.5
            r = np.r_[r, diff.real, diff.imag]
            if jac is not None:
                grad = 4.5*f*(jac-(jac.real @ abs(f)**2)[:, None])
                J = np.hstack((J, grad.real, grad.imag))
        if jac is None:
            return r
        return r, J.T

    def optimize(self, v, y, ap=None, steps=32):
        low = np.log([[warp(22), .32, 1], [warp(1200), .32, 1]]).ravel()
        high = np.log([[warp(350), 4, 2], [warp(16000), 3, 2]]).ravel()
        n = len(v)//3-2
        lo = np.r_[low, np.tile([np.log(warp(25)), np.log(.25), -21], n)]
        hi = np.r_[high, np.tile([np.log(warp(18000)), np.log(17), 21], n)]
        free = np.delete(np.arange(len(v)), [2, 5])
        cache = {}

        def fun(values):
            trial = v.copy()
            trial[free] = values
            H, jac = cascade(trial)
            r, J = self.residual(H, y, ap, jac)
            cache['jac'] = J[:, free]
            return r

        result = v.copy()
        result[free] = least_squares(fun, np.clip(v, lo, hi)[free], jac=lambda _: cache['jac'],
                                     bounds=(lo[free], hi[free]), max_nfev=steps, ftol=2e-6).x
        return result

    def seed(self, y, start):
        hp, lp, q = [(75, 5200, 1), (100, 4300, .6), (50, 6500, 1.5)][start]
        v = np.log([warp(hp), q, 1, warp(lp), .75, 1])
        for k in range(11):
            v = self.optimize(v, y, steps=20 if k<10 else 45)
            if k == 10:
                return v
            e = self.residual(cascade(v)[0], y, None)
            i = np.argmax(abs(e))
            v = np.r_[v, np.log(warp(F[i])), np.log(min(1+k*.8+start, 8)),
                      -np.clip(e[i]/self.weight[i], -17, 17)]

    def score(self, H, ap):
        r = self.residual(H, self.raw, ap)
        return r @ r

    def refine(self, words, ap):
        # Discrete coordinate descent on the actual C/D/T fields.
        words = words.copy()
        rows = response(words)
        cost = self.score(rows.prod(0), ap)
        for sweep in range(3):
            previous = cost
            for j in range(12):
                rest = np.delete(rows, j, axis=0).prod(0)
                for bit in ([0, 11] if j < 2 else [0, 11, 21]):
                    for step in (1, -1):
                        trial = words.copy()
                        trial[j] += step << bit
                        c, d, _ = decode(trial[j])
                        if c+2*d >= 3.995:
                            continue
                        row = response(trial[:j+1])[-1]
                        # Never let a deep cut turn into a non-minimum-phase zero.
                        if j>=2:
                            _, d, t = decode(trial[j])
                            if d+2*t <= 0:
                                continue
                        value = self.score(rest*row, ap)
                        if value < cost:
                            words, rows[j], cost = trial, row, value
                            break
            if previous == cost:
                break
        return words, cost


def fit_phase(target, H, order):
    """Fit either sign. Rank starts by complex correlation before nonlinear search."""
    lo, hi = np.log([warp(18), .035][:order]), np.log([warp(20400), 18][:order])
    grid = [[np.log(warp(hz)), np.log(q)][:order]
            for q in ([1] if order==1 else [.08, .35, 1, 4, 12])
            for hz in np.geomspace(20, 20000, 46)]
    a = H * target.energy / np.linalg.norm(H*target.energy)
    b = target.ref * target.energy
    best = None
    for sign in (-1, 1):
        def error(v):
            e = sign*a*ap_response(v)-b
            return np.r_[e.real, e.imag]
        start = min(grid, key=lambda x: -sign*np.vdot(b, a*ap_response(x)).real)
        v = least_squares(error, start, bounds=(lo, hi), max_nfev=32).x
        i, j = ap_codes(v)
        for c in ([0] if not i else range(i-2, i+3)):
            for d in range(j-2, j+3):
                if not 0 <= c < 2048 or not 0 < d < 1024:
                    continue
                try:
                    ap = sign*ap_actual((c, d))
                except AssertionError:
                    continue
                value = target.score(H, ap)
                if best is None or value < best[0]:
                    best = value, sign, (c, d), ap
    return best


def reflected(H, words, z):
    # Reversing the peaking numerator preserves its magnitude. In the
    # delta form this is exactly t' = -d-t, with unchanged poles.
    for j in range(2, 12):
        c, d, t = decode(words[j])
        a = 1+(c+d-2)*z+(1-d)*z*z
        yield H*(a-(d+t)*(1-z*z))/(a+t*(1-z*z))


def fit(job):
    idx, cab, mic, h = job
    t = Target(cab, h)
    scores = {}
    seeds = []
    for i, y in enumerate(t.targets):
        v = t.seed(y, i)
        # Compare smoothing on identical initial HP, LP, Q and peak schedule.
        scores[['sixth', 'twelfth', 'adaptive'][i]] = pack(v if i==0 else t.seed(y, 0))
        seeds.append(v)
    if idx<48 and cab not in (3, 4):
        seeds.append(from_words(originals()[idx][0]))
    y = .65*t.raw + .35*t.targets[-1]
    starts = [t.optimize(v, y, steps=48) for v in seeds]
    starts = sorted(starts, key=lambda v: t.score(cascade(v)[0], None))
    # Keep a close magnitude-only alternative for the joint objective.
    trials = []
    for v in starts[:3]:
        trials.extend([v, t.optimize(v, y, t.polarity, steps=44)])
    ceiling = t.score(cascade(starts[0])[0], None) + .25
    v = min((x for x in trials if t.score(cascade(x)[0], None) <= ceiling),
            key=lambda x: t.score(cascade(x)[0], t.polarity))
    base, cost = t.refine(pack(v), t.polarity)
    H = response(base).prod(0)
    scores['B'] = base
    scores['sign'] = t.polarity
    scores['reflect'] = int(np.argmin([t.score(r, t.polarity) for r in reflected(H, base, Z)]))
    for k in (1, 2):
        _, sign, ap, phase = fit_phase(t, H, k)
        scores[f'ap{k}'] = (sign, ap)
        if k==2:
            _, s2, p2, _ = fit_phase(t, H*phase, k)
            scores['double'] = (sign*s2, ap, p2)
    # Alternating joint refinement. Refit the cascade against complex data
    # with AP fixed, then re-fit AP against the new quantized cascade.
    best = cost, base, t.polarity, (0, 0)
    for start in [v, starts[0]]:
        w = start
        for step in range(2):
            _, sign, ap, phase = fit_phase(t, cascade(w)[0], 2)
            w = t.optimize(w, y, phase, steps=32)
            words, _ = t.refine(pack(w), phase)
            R = response(words).prod(0)
            value, sign, ap, phase = fit_phase(t, R, 2)
            # D >= 2^-10. Reject weak improvements and slow AP tails.
            if (ap[1] >= 576 and value < best[0] and value < t.score(R, t.polarity)-.04
                    and t.score(R, None) <= t.score(H, None)+.12
                    and t.score(R, phase)-t.score(R, None) < cost-t.score(H, None)-.012):
                best = value, words, sign, ap
    _, words, sign, ap = best
    scores['C'] = words
    scores['phase'] = (sign, ap)
    print(idx, cab, mic, t.lag, sign, ap, round(cost, 3), round(best[0], 3), flush=True)
    return scores


def calibration(folder):
    """K-weighted energy spectra of DI and RITMIK AMP. Third take held out."""
    import ctypes as ct
    import subprocess
    from tempfile import TemporaryDirectory
    from scipy.signal import freqz_sos

    with TemporaryDirectory() as work:
        lib = Path(work)/'amp.so'
        subprocess.run(['cc', '-shared', '-fPIC', '-O2', '-ffp-contract=off',
                        '-DLLFX_SAMPLE_RATE=48000', '-DLLFX_HEADROOM=1', '-Isdk/llfx',
                        HERE.parent/'ritmik-amp/amp.c', '-o', lib], cwd=HERE.parents[2], check=True)
        run = ct.CDLL(str(lib)).llfx_process
        run.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_void_p, ct.c_uint]
        run.restype = None

    spectra = []
    for name in ('DI-1.wav', 'DI-2.wav', 'DI-3.wav', 'amp sample.wav'):
        rate, x = read(folder/name)
        assert rate==96000 and x.dtype==np.int32 and x.ndim==1
        x = resample_poly(x.astype(float)/2**31, 1, 2)
        for start in (2, 11, 20):
            excerpt = np.rint(x[start*FS:(start+1)*FS]*2**23).astype(np.int32)
            spectra.append(excerpt)
            if name.startswith('amp'):
                continue
            for channel in range(4):
                for stomp in (0, 1):
                    p = bytes([channel, 45, 50, 50, 50, 50, 70, 35, stomp])
                    pcm = np.repeat(excerpt, 2)
                    state = ct.create_string_buffer(272)
                    for i in range(0, FS, 16):
                        run(state, p, pcm.ctypes.data+i*8, 16)
                    spectra.append(pcm[::2])
    x = np.fft.rfft(spectra, N)
    k = freqz_sos([[1.53512485958697, -2.69169618940638, 1.19839281085285, 1, -1.69065929318241, .73248077421585],
                   [1, -2, 1, 1, -1.99004745483398, .99007225036621]], worN=OMEGA)[1]
    power = abs(x*k)**2
    return power/power.sum(1, keepdims=True), x


def model(data, z):
    sign, codes = data['phase']
    return response(data['C'], z).prod(0)*sign*ap_actual(codes, z)


def trim(H, reference, spectra):
    # The first two DIs (2 x 3 pickup positions x 9 paths) set the trim.
    baseline = spectra @ abs(reference)**2 if reference is not None else np.full(len(spectra), 10**(-2/10))
    difference = 10*np.log10((spectra @ abs(H)**2)/baseline)
    gain = np.float32(10**(-np.median(difference[:54])/20))
    return gain, difference+db(gain)


def emit(results, spectra, replacements):
    z = np.exp(-1j*OMEGA)
    old = originals()
    lines = ['// Generated by fit.py. Coefficients only, no source PCM.',
             'static const Bank bank BANK_DATA = {', '    .models = {']
    for i, data in enumerate(results):
        ref = None
        if i<48 and not 12<=i<24:
            words, level = old[i]
            ref = response(words, z).prod(0)*level
        gain, _ = trim(model(data, z), ref, spectra)
        codes = data['C'].copy()
        sign, (c, d) = data['phase']
        assert 0 <= c < 2048 and 0 <= d < 1024 and not any(k >> 21 for k in codes[:2])
        codes[0] |= c << 21
        codes[1] |= d << 21 | int(sign<0) << 31
        lines.append('        {{' + ', '.join(f'0x{k:08x}' for k in codes) + f'}}, {gain:.9e}f}},')
    rooms = (OLD/'bank.h').read_text().split('    .rooms = {')[1]
    rows = rooms.splitlines()
    for cab in (3, 4):
        taps = v4.room(replacement(replacements, cab, 'Room Stereo'))
        rows[cab] = "        {" + ", ".join(f"{{{t}, {m}, {side}}}" for t, m, side in taps) + "},"
    return '\n'.join(lines+['    },', '    .rooms = {'+'\n'.join(rows)])+'\n'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    parser.add_argument('extra', type=Path)
    parser.add_argument('replacements', type=Path)
    parser.add_argument('calibration', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--jobs', type=int, default=3)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.replacements) as rooms:
        jobs = list(measurements(args.archive, rooms, args.extra))
    assert len(jobs)==58
    with Pool(args.jobs) as pool:
        results = pool.map(fit, [(i, *job) for i, job in enumerate(jobs)], chunksize=1)
    spectra, x = calibration(args.calibration)
    with zipfile.ZipFile(args.replacements) as rooms:
        (args.out/'bank.h').write_text(emit(results, spectra, rooms))
    from measure import report
    report(args.out, jobs, results, spectra, x)
