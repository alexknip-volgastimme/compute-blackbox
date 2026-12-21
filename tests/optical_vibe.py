"""UNI-VIBE circuit and optical checks. Run with Python 3, NumPy and a host C compiler."""
import ctypes as ct
import json
import os
from pathlib import Path
import subprocess
import tempfile
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
SPEC = json.loads((ROOT / "modules/pedal-effects/optical-vibe.json").read_text())
P = {p["name"]: i for i, p in enumerate(SPEC["parameters"])}
CP = np.array([15e-9, 220e-9, 470e-12, 4.7e-9])
ALPHA = np.array([1.01, .98, .97, .95])
BETA = np.array([1.11, 1.09, 1.10, 1.09])
DARK = np.array([2.79e6, 2.59e6, 3.32e6, 4.16e6])
NOMINAL = np.array([405e3, 233e3, 290e3, 240e3])
BRIGHT = np.array([12700, 6860, 7690, 6220])
CEQ = 1 / (1 / CP + 1e6)
FS = 48000


def compile_probe(tmp, tick):
    path = Path(tmp) / f"probe-{tick}.so"
    subprocess.run([os.environ.get("CC", "cc"), "-O2", "-shared", "-fPIC",
                    "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1", f"-DVIBE_TICK={tick}",
                    "-I", ROOT / "sdk/llfx", ROOT / "tests/optical_vibe_probe.c",
                    "-o", path], check=True)
    lib = ct.CDLL(str(path))
    lib.llfx_process.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_void_p, ct.c_uint]
    lib.observe.argtypes = [ct.c_void_p, ct.c_void_p]
    lib.stage_impulse.argtypes = [ct.c_uint, ct.c_float, ct.c_void_p, ct.c_uint]
    lib.research_frequency.argtypes = [ct.c_void_p,ct.c_float]
    return lib


class Processor:
    def __init__(self, lib, **params):
        self.lib = lib
        self.s = ct.create_string_buffer(SPEC["state_bytes"])
        self.p = (ct.c_uint8 * 44)()
        for i, x in enumerate(SPEC["parameters"]):
            self.p[i] = x["default"]
        self.p[17] = 120
        self.set(**params)

    def set(self, **params):
        for k, v in params.items():
            self.p[P[k]] = v

    def observe(self):
        y = np.empty(9, np.float32)
        self.lib.observe(self.s, y.ctypes.data)
        return y

    def process(self, data, block=0):
        out = np.array(data, dtype=np.int32, order="C", copy=True)
        for i in range(0, len(out), block or len(out)):
            self.lib.llfx_process(self.s, self.p, out[i:].ctypes.data, min(block or len(out), len(out)-i))
            self.p[16] = 0
        return out

    def advance(self, frames):
        self.process(np.zeros((frames, 2), np.int32))
        return self.observe()


def circuit(lib):
    # Independent complex divider, evaluated at the full BLT frequency mapping.
    length = 262144
    bins = np.unique(np.geomspace(2, length//2-1, 180).astype(int))
    jw = 2j*FS*np.tan(np.pi*bins/length)
    for drive, resistance in [(0, DARK), (.5, NOMINAL), (1, BRIGHT)]:
        for i, cp in enumerate(CP):
            a = np.empty(length, np.float32)
            lib.stage_impulse(i, drive, a.ctypes.data, length)
            ze = resistance[i]+4700+1/(jw*1e-6)
            zc = 1/(jw*cp)
            ref = (ALPHA[i]*zc-BETA[i]*ze)/(ze+zc)
            actual = np.fft.rfft(a)[bins]
            np.testing.assert_allclose(actual, ref, rtol=2e-4, atol=8e-5)


def optics(lib, hz, depth):
    q = Processor(lib, INTENSITY=depth)
    q.advance(8)
    lib.research_frequency(q.s, hz)
    q.advance(FS*2)
    hz = q.observe()[1]
    poles = np.array([q.advance(64)[5:] for _ in range(round(FS/hz/64))])
    resist = (1/poles-1)/(2*FS*CEQ)-4700
    assert np.all(resist > BRIGHT*.997) and np.all(resist < DARK*1.003)
    assert np.all(np.ptp(resist, axis=0) > 40000)
    print(f"{hz:.3f} Hz/{depth}% LDR min/max kOhm",
          (np.array([resist.min(0),resist.max(0)])/1000).round().astype(int).tolist())
    # Instantaneous extrema from the analog bridge under each observed set of four resistances.
    f = np.geomspace(.1,22000,1800)
    jw = 2j*FS*np.tan(np.pi*f[:,None]/FS)
    freqs=[]
    for r in resist:
        ze=r+4700+1/(jw*1e-6)
        zc=1/(jw*CP)
        gain=np.abs(1+np.prod((ALPHA*zc-BETA*ze)/(zc+ze),axis=1))
        minima=np.where((gain[1:-1]<gain[:-2]) & (gain[1:-1]<gain[2:]))[0]+1
        if len(minima)==2: freqs.append(f[minima])
    assert len(freqs)>.98*len(resist)
    print("  notch excursions Hz",np.round(np.array([np.min(freqs,0),np.max(freqs,0)]),1).tolist())
    return resist


def gestures(lib):
    q = Processor(lib, LATCH=1)
    assert abs(q.advance(7)[1]-.9)<1e-5
    q.p[19] = 1
    mid = q.advance(19200)
    assert mid[2] == 1 and abs(mid[1]-3.2)<.004
    q.p[19] = 2
    assert abs(q.advance(1)[1]-mid[1])<.001
    assert abs(q.advance(38399)[1]-.9)<1e-5
    q.set(RAMP=0,SYNC=1)
    phase = q.observe()[0]
    assert abs(q.advance(1)[0]-phase)<.0001 and q.observe()[1]==1
    q.p[19] = 3
    assert q.advance(1)[1]==6
    q.p[16] = 1
    ct.memset(ct.addressof(q.s)+16, 0, SPEC["state_bytes"]-16)
    q.p[19] = 20
    assert q.advance(8)[1]==6
    q.set(LATCH=0)
    q.p[19]+=1
    assert q.advance(8)[1]==6
    q.set(LATCH=1)
    q.p[19]+=1
    assert q.advance(8)[1]==6
    q.p[21]+=1
    q.p[19]+=1
    assert q.advance(8)[1]==6
    q.set(**{"DIV B":11}); q.p[17]=250
    assert q.advance(8)[1]==50
    q.set(SYNC=0)
    assert abs(q.advance(1)[1]-5.5)<1e-5
    q=Processor(lib, LATCH=1, **{"SPEED A":131, "SPEED B":130,"RAMP":100})
    assert q.advance(8)[1]==10
    q.p[19]=1
    assert abs(q.advance(120000)[1]-9.95)<.00001
    assert abs(q.advance(120000)[1]-9.9)<.00001


def noise_sweep(lib):
    # Phase-locked short-time spectra from independent white-noise periods (Fig. 9).
    q=Processor(lib, INTENSITY=70)
    q.advance(8)
    lib.research_frequency(q.s,2.)
    q.advance(2*FS)
    period=FS//2
    rng=np.random.default_rng(1970)
    size=1536
    centers=np.arange(0,period,period//32)
    bins=np.fft.rfftfreq(size,1/FS)
    indices=(centers[:,None]+np.arange(size)-size//2)%period
    taper=np.hanning(size)
    xy=np.zeros((len(centers),len(bins)),complex)
    xx=np.zeros_like(xy.real)
    for _ in range(64):
        x=rng.normal(0,2**19,period).astype(np.int32)
        y=q.process(np.column_stack((x,x)))[:,0]
        a=np.fft.rfft(taper*x[indices],axis=1)
        b=np.fft.rfft(taper*y[indices],axis=1)
        xy+=a.conj()*b
        xx+=abs(a)**2
    magnitude=abs(xy/xx)
    # Track the upper notch through the measured Fig. 9 band. At the bright
    # peak the lower notch is simultaneously resolved in the guitar's low register.
    # Follow the upper valley from the bright phase; restricting the next search to
    # a factor of two prevents switching to the often deeper bass notch.
    peak_band=(bins>3000) & (bins<12000)
    seed=int(np.argmin(magnitude[:,peak_band])//peak_band.sum())
    previous=bins[peak_band][magnitude[seed,peak_band].argmin()]
    tracks=np.empty(len(centers))
    for k in range(len(centers)):
        phase=(seed+k)%len(centers)
        band=(bins>=max(62,previous*.48)) & (bins<=min(15000,previous*2.1))
        previous=tracks[phase]=bins[band][magnitude[phase,band].argmin()]
    peak=np.argmax(tracks)
    bass=(bins>=45)&(bins<=350)
    low=bins[bass][np.argmin(magnitude[peak,bass])]
    assert tracks.max()>6000 and tracks.min()<320, tracks
    assert 60<=low<=220 and magnitude[peak,bass].min()<.42
    print(f"white noise, 2 Hz/70%: upper notch {tracks.min():.0f}..{tracks.max():.0f} Hz,"
          f" lower at bright peak {low:.0f} Hz")


def levels_and_transitions(lib):
    n=np.arange(4*FS)
    rng=np.random.default_rng(42)
    tones=sum(np.cos(2*np.pi*f*n/FS+i*.61)/(1+i*.36) for i,f in
              enumerate((82.41,110.,146.83,196.,246.94,329.63,659.26,988.9,1318.5,1977.8)))
    for label,signal in [("guitar-register multitone",tones),("white noise",rng.normal(size=len(n)))]:
        x=(signal/np.std(signal)*2**23*10**(-18/20)).astype(np.int32)
        data=np.column_stack((x,x))
        db=[]
        for mode in (0,1):
            y=Processor(lib,MODE=mode).process(data)[:,0]
            db.append(20*np.log10(np.std(y[FS:])/np.std(x[FS:])))
        assert abs(db[0]-db[1])<1.5
        print(f"{label} at -18 dBFS RMS, chorus/vibrato gain {db[0]:+.2f}/{db[1]:+.2f} dB")
    # Any discontinuity on this asymmetric DC stimulus is caused by the transition.
    q=Processor(lib,INTENSITY=0)
    dc=np.tile([1600000,-800000],(FS,1))
    settled=q.process(dc)[-1]
    q.set(STEREO=100)
    opening=q.process(dc[:512])
    q.set(STEREO=0)
    closing=q.process(dc[:1024])
    joined=np.vstack((settled,opening,closing))
    assert np.abs(np.diff(joined,axis=0)).max()<40000
    np.testing.assert_array_equal(closing[256:,0],closing[256:,1])
    assert not q.observe()[3]
    c=q.advance(2*FS)
    np.testing.assert_array_equal(c[5:],q.advance(FS)[5:])
    # Two hot amplitudes followed by attenuation must null in the linear signal path.
    hot=np.tile(np.round(2**24*np.sin(2*np.pi*211*n[:FS]/FS)).astype(np.int32)[:,None],(1,2))
    def render(data): return Processor(lib,MODE=1).process(data).astype(np.int64)
    assert np.max(abs(render(hot)-2*render(hot//2)))<100


def main():
    with tempfile.TemporaryDirectory() as tmp:
        lib = compile_probe(tmp,16)
        circuit(lib)
        gestures(lib)
        noise_sweep(lib)
        levels_and_transitions(lib)
        for value, depth in [(.99,100),(1.89,70),(4.85,50),(4.,100),(2.,70)]:
            optics(lib,value,depth)
        rng = np.random.default_rng(42)
        signal = rng.integers(-2**22,2**22,(48000,2),dtype=np.int32)
        for width in (0,100):
            for mode in (0,1):
                q = Processor(lib, STEREO=width, MODE=mode)
                a = q.process(signal,8)
                b = Processor(lib, STEREO=width, MODE=mode).process(signal,16)
                np.testing.assert_array_equal(a,b)
                assert np.array_equal(a[:,0],a[:,1]) == (width==0)
                assert np.max(np.abs(a))<2**23
        q = Processor(lib)
        q.process(signal[:1000])
        q.set(STEREO=100)
        assert q.advance(256)[4]==1
        q.set(STEREO=0)
        assert q.advance(256)[3]==0
        for drive in (0,100):
            q.set(BIAS=drive, INTENSITY=100, VOLUME=24)
            y=q.process(np.full((48000,2),3*2**23,np.int32))
            assert np.all(np.abs(y.astype(np.int64))<=8*2**23)
            assert np.max(abs(q.process(np.zeros_like(y))[-100:]))<2
        ref = Processor(compile_probe(tmp,1), **{"SPEED A":81}).process(signal)
        for tick in (8,16,32,64):
            y=Processor(compile_probe(tmp,tick), **{"SPEED A":81}).process(signal)
            error=10*np.log10(np.mean((y.astype(float)-ref)**2)/np.mean(ref.astype(float)**2))
            if tick==16: assert error < -44
            print(f"control {FS/tick:g} Hz vs audio-rate optical integration: {error:.1f} dBr")


if __name__ == "__main__":
    main()
