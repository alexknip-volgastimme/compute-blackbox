"""Dense, independent evaluation. The fit grid is never used for scoring."""
import csv
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

import numpy as np
from scipy.ndimage import gaussian_filter1d

from fit import (FS, N, HZ, OMEGA, HERE, OLD, ap_actual, db, model,
                 originals, reflected, response, split_phase, trim)


def host(folder, src, count, shift=50, fixed=False):
    """Run the actual C cascade, including unpack, gain and float32 recurrence."""
    with TemporaryDirectory() as work:
        tmp = Path(work)
        # Resolve the selected bank next to the temporary copy of the processor.
        (tmp/'bank.h').write_bytes((folder/'bank.h').read_bytes())
        (tmp/'main.c').write_text(src.read_text() + '''
#include <stdio.h>
int main(void) {
    for (unsigned i=0; i<COUNT; ++i) {
        State s={0};
        select_model(&s, &bank, i, 0, SHIFT);
#ifdef FIXED_AP
        if (s.count>AP) section(&s.poles[AP], &bank.models[i], AP, 1.f);
#endif
        float x[FRAMES]={1.f};
        for (unsigned n=0; n<FRAMES; n+=8) cabinet(&s,x+n,8);
        for (unsigned n=0; n<FRAMES; ++n) x[n]*=s.gain;
        if (fwrite(x,sizeof(float),FRAMES,stdout)!=FRAMES) return 1;
    }
}
''')
        subprocess.run(['cc','-O2','-ffp-contract=off','-I',HERE,'-I',HERE.parents[2]/'sdk/llfx',
                        '-DLLFX_HEADROOM=1','-DLLFX_SAMPLE_RATE=48000',f'-DCOUNT={count}',
                        f'-DSHIFT={shift}', *(['-DFIXED_AP'] if fixed else []),
                        f'-DFRAMES={N}',tmp/'main.c','-o',tmp/'host'], check=True)
        data = np.frombuffer(subprocess.check_output([tmp/'host']), np.float32)
    return np.fft.rfft(data.astype(float).reshape(count,N))


def write(path, rows):
    with path.open('w', newline='') as f:
        out = csv.DictWriter(f, fieldnames=rows[0], lineterminator='\n')
        out.writeheader()
        for row in rows:
            out.writerow({k:round(float(v),6) if isinstance(v,(float,np.floating)) else v
                          for k,v in row.items()})


def rms(x, weights=None):
    return np.sqrt(np.average(x*x, weights=weights))


def phase_metrics(h, ref, band):
    power = abs(ref[band])**2
    delta = h*ref.conj()
    phase = rms(np.angle(delta[band], deg=True), power)
    gd = -np.angle(delta[2:]*delta[:-2].conj())/(2*OMEGA[1])
    return phase, rms(gd[band[1:-1]], power)


def temporal(h, ref):
    a, b = np.fft.irfft(h), np.fft.irfft(ref)
    a, b = a/np.linalg.norm(a), b/np.linalg.norm(b)
    return a @ b, np.linalg.norm(a-b)


def variants(d, h, z, actual, baseline):
    if baseline is not None:
        yield 'A', baseline
    base = response(d['B'], z).prod(0)
    yield 'B', base*d['sign']
    yield 'C', actual
    for name, length in [('D',512), ('E',1024)]:
        yield name, np.fft.rfft(h[:length], N)
    for name in ('sixth','twelfth','adaptive'):
        yield name, response(d[name], z).prod(0)*d['sign']
    for name in ('ap1','ap2','double'):
        sign, *codes = d[name]
        yield name, sign*base*np.prod([ap_actual(c, z) for c in codes],axis=0)
    yield 'reflect', list(reflected(base, d['B'], z))[d['reflect']]*d['sign']


def shifts(out, jobs, shipped, spectra):
    rows = []
    for shift in (0,100):
        ratio = 2**((shift-50)/100)
        source_hz = FS/np.pi*np.arctan(np.tan(OMEGA/2)/ratio)
        moved, fixed = (host(out, HERE/'cabinet.c', len(jobs), shift, lock) for lock in (False,True))
        for i, (cab,mic,h) in enumerate(jobs):
            H, _, lag = split_phase(h)
            ref = np.interp(source_hz, HZ, H*np.exp(1j*OMEGA*lag))
            band = (source_hz >= (30 if cab in (7,8) else 80)) & (source_hz<=8000)
            a, _ = phase_metrics(moved[i],ref,band)
            b, _ = phase_metrics(fixed[i],ref,band)
            # Unity direct plus default wet. A negative value means cancellation
            # relative to the incoherent sum of the same two branch powers.
            wet = shipped[i]
            p = spectra[54:]
            mix = 10*np.log10((p @ abs(1+wet)**2)/(1+p @ abs(wet)**2))
            rows.append(dict(index=i,cab=cab,mic=mic,shift=shift,scaled_deg=a,fixed_deg=b,
                             neutral_mix_min_db=mix.min(),neutral_mix_max_db=mix.max()))
    write(out/'shift.csv',rows)


def regressions(out, profiles):
    rows = []
    current = {p['index']:p for p in profiles if p['variant']=='C'}
    for a in (p for p in profiles if p['variant']=='A'):
        c = current[a['index']]
        assert a['index']==c['index']
        for k in list(a)[4:]:
            if k in ('level_db','ref_level_db'):
                continue
            if (a[k]-c[k] if k.startswith('rho') else c[k]-a[k]) > 0:
                rows.append(dict(index=a['index'],cab=a['cab'],mic=a['mic'],metric=k,
                                 v4=a[k],v5=c[k],change=c[k]-a[k]))
    write(out/'regressions.csv',rows)


def report(out, jobs, results, spectra, x):
    original = host(OLD, OLD/'cabinet.c', 50)
    shipped = host(out, HERE/'cabinet.c', len(jobs))
    z = np.exp(-1j*OMEGA)
    profiles, levels, bass, phases = [], [], [], []
    grid = 80 * 2**(np.arange(-208, 769)/96)
    old = originals()
    for i, ((cab, mic, h), d) in enumerate(zip(jobs, results)):
        ref, minimum, lag = split_phase(h)
        aligned = ref*np.exp(1j*OMEGA*lag)
        low = 30 if cab in (7,8) else 80
        band = (HZ>=low) & (HZ<=8000)
        points = np.geomspace(low,8000,1600)
        core = (points>=1500) & (points<=6000)
        base = original[i] if i<48 and cab not in (3,4) else None
        sign, (c, a) = d['phase']
        key = dict(index=i, cab=cab, mic=mic)
        excess, delay = phase_metrics(minimum*d['sign'], aligned, band)
        exact = model(d,z)
        ref_gain = response(old[i][0],z).prod(0)*old[i][1] if i<48 and cab not in (3,4) else None
        gain, _ = trim(exact, ref_gain, spectra)
        delta = np.linalg.norm(shipped[i]-exact*gain)/np.linalg.norm(shipped[i])
        assert delta < .005, (i,delta)
        phases.append(dict(**key,lag=lag,excess_deg=excess,excess_gd_samples=delay,
                           ap_c=c,ap_d=a,sign=sign,host_relative_error=delta))
        for name, H in variants(d, h, z, shipped[i], base):
            # FIR truncations retain the source's leading delay.
            target = ref if name in ('D','E') else aligned
            raw = db(H)-db(ref)
            e = np.interp(points,HZ,raw)
            offset = e.mean()
            e -= offset
            smooth = gaussian_filter1d(np.interp(grid,HZ,raw),16/2.355)
            ph, gd = phase_metrics(H,target,band)
            rho, ne = temporal(H,target)
            ph0, gd0 = phase_metrics(H,ref,band)
            rho0, ne0 = temporal(H,ref)
            if name in ('A','C'):
                cal = 1.
            else:
                cal, _ = trim(H,base,spectra)
            power = spectra @ abs(H*cal)**2
            target_power = spectra @ abs(base)**2 if base is not None else 10**(-2/10)
            level = 10*np.log10(power/target_power)
            ir_level = 10*np.log10(power/(spectra @ abs(ref*10**(offset/20)*cal)**2))
            profiles.append(dict(**key,variant=name,raw_db=rms(e),p95_db=np.percentile(abs(e),95),
                max_db=max(abs(e)),core_db=rms(e[core]),sixth_db=np.std(smooth[(grid>=low)&(grid<=8000)]),
                phase_deg=ph,gd_samples=gd,rho=rho,nrmse=ne,phase0_deg=ph0,gd0_samples=gd0,
                rho0=rho0,nrmse0=ne0,level_db=np.median(level[54:]),ref_level_db=np.median(ir_level[54:])))
            if name not in 'ABCDE':
                continue
            y = np.fft.irfft(x[54:]*H*cal)
            peaks = db(np.max(abs(y),axis=1)/2**23)
            val = level[54:]
            direct = np.arange(len(val))%9==0
            direct[-3:] = False
            levels.append(dict(**key,variant=name,gain=cal if name!='C' else gain,
                direct_db=np.median(val[direct]),reamp_db=np.median(val[:-3][~direct[:-3]]),
                amp_db=np.median(val[-3:]),peak_dbfs=max(peaks),max_abs_delta_db=max(abs(val))))
            if low == 30:
                for lo,hi in ((30,80),(80,250)):
                    window = (HZ>=lo) & (HZ<=hi)
                    f, g = phase_metrics(H,target,window)
                    def peak(v):
                        b = (HZ>=30)&(HZ<=250)
                        return HZ[b][abs(v[b]).argmax()]
                    bass.append(dict(**key,variant=name,low=lo,high=hi,db=rms(raw[window]-offset),
                                     phase_deg=f,gd_samples=g,source_hz=peak(ref),model_hz=peak(H)))
    write(out/'profiles.csv', profiles)
    write(out/'phase.csv', phases)
    write(out/'levels.csv', levels)
    write(out/'bass.csv', bass)
    summary = []
    for group, cabs in [('shared', (1,2,5,6,7,8)), ('replacement', (3,4)), ('added', (9,10,11))]:
        for name in sorted({p['variant'] for p in profiles}):
            rows = [p for p in profiles if p['variant']==name and p['cab'] in cabs]
            if not rows:
                continue
            for key in list(rows[0])[4:]:
                v = np.array([p[key] for p in rows])
                worst = np.argmin(v) if key.startswith('rho') else np.argmax(abs(v))
                summary.append(dict(group=group,variant=name,metric=key,mean=v.mean(),median=np.median(v),
                                    worst=v[worst],index=rows[worst]['index']))
    write(out/'summary.csv', summary)
    regressions(out,profiles)
    shifts(out,jobs,shipped,spectra)
