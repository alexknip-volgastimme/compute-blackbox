"""POLY24 host and native smoke tests: release, modulation, DMA parity."""
import ctypes as C,hashlib,json,math,os,struct,subprocess,sys,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"modules/pedal-effects/poly24.c"
SPEC=json.loads(SRC.with_suffix(".json").read_text())
FS=1<<23
CAP=SPEC["state_bytes"]
RAW_OFFSET=76+C.sizeof(C.c_void_p)
PORT_BYTES=RAW_OFFSET+C.sizeof(C.c_void_p)
P=C.c_uint8*PORT_BYTES
RAW_DEFAULT=object()
S=C.c_uint8*CAP
# Freeze earlier PCM regression settings independently of the factory preset.
BASELINE_DEFAULTS=dict(fundamental=0,lower=0,upper=0,q=14,flatten=0,transrelease=12,width=100,env_mode=0)
FACTORY_DEFAULTS=dict(drive=60,fundamental=80,lower=70,upper=70,q=40,flatten=80,
    attack=0,release=0,takeover=0,resynth_gain=24,transrelease=24,transtime=0,
    spread=0,drift=0,drift_rate=42,unstable=0,drift_wave=0,filter=0,width=0,dry=0,wet=49,env_mode=1)
def params(factory=False,**kw):
    p=P()
    n=0
    for field in SPEC["parameters"]:
        name=field["name"].lower().replace(" ","_")
        value=kw.get(name,field["default"] if factory else BASELINE_DEFAULTS.get(name,field["default"]))
        for j in range(field["bits"]):
            if (value>>j)&1:p[44+(n+j)//8]|=1<<((n+j)%8)
        n+=field["bits"]
    p[17]=kw.get("bpm",120)
    return p
def raw_port(p,raw):
    C.c_void_p.from_buffer(p,RAW_OFFSET).value=C.addressof(raw) if raw is not None else None
def run(fn,p,x,block=16,s=None,raw=RAW_DEFAULT):
    if s is None:s=S()
    if raw is RAW_DEFAULT:raw=x
    assert raw is None or len(raw)==len(x)
    out=[]
    for i in range(0,len(x),block*2):
        a=(C.c_int32*len(x[i:i+block*2]))(*x[i:i+block*2])
        physical=None if raw is None else (C.c_int32*len(a))(*raw[i:i+len(a)])
        raw_port(p,physical)
        fn(s,p,a,len(a)//2);out.extend(a)
    raw_port(p,None)
    return out
def tone(n):
    return [int(FS*.065*(math.sin(2*math.pi*220*i/48000)+.6*math.sin(2*math.pi*329.63*i/48000))) for i in range(n) for _ in range(2)]
def amp(x):return max(map(abs,x),default=0)
def energy(x):
    return sum(v*v for v in x[-2048:])
def verify_env(fn):
    # Independent RAW input controls a constant graph signal. The held
    # chord has substantial beating after the identical initial attack.
    n=30000
    def signal(f,amplitude):
        return [int(FS*amplitude*math.sin(2*math.pi*f*i/48000)) for i in range(n) for _ in range(2)]
    graph=signal(880,.025)
    raw=[]
    for i in range(n):
        a=.10 if i<1440 else .035+.025*math.sin(2*math.pi*9*i/48000)
        v=int(FS*a*(.60*math.sin(2*math.pi*82.4*i/48000)+.40*math.sin(2*math.pi*110*i/48000)))
        raw.extend((v,v))
    short=raw[:2880]+[0]*(2*n-2880)
    base=dict(filter=2,cutoff=33,env_attack=1,env_decay=150,env_sens=36)
    p=params(**base,env_amount=200)
    held=run(fn,p,graph,8,raw=raw)
    single=run(fn,p,graph,8,raw=short)
    assert held==single,"held/changing raw signal retriggered the AD"
    assert held==run(fn,p,graph,16,raw=raw)
    no_raw=run(fn,p,graph,raw=None)
    neutral=run(fn,params(**base,env_amount=100),graph,raw=raw)
    assert no_raw==neutral,"graph input falsely drives ENV"
    assert run(fn,params(filter=2,cutoff=33,env_amount=100,env_sens=0),graph,raw=raw)==neutral
    def window(y,begin,end):
        return sum(v*v for v in y[2*begin:2*end])
    assert window(held,480,1440)>2*window(neutral,480,1440),"no sharp attack"
    assert window(held,4800,5760)>window(held,12000,12960)>window(held,24000,24960)
    retrig=raw[:30000]+signal(82.4,.24)[30000:]
    second=run(fn,p,graph,raw=retrig)
    assert window(second,15840,16800)>2*window(held,15840,16800),"missed true retrigger"
    # Sensitivity and signs still control velocity and modulation depth.
    quiet=signal(220,.0316227766)
    graph=signal(220,.0316227766)
    low=run(fn,params(filter=2,cutoff=20,env_amount=200,env_sens=0,env_attack=5,env_decay=2000),graph,raw=quiet)
    high=run(fn,params(filter=2,cutoff=20,env_amount=200,env_sens=24,env_attack=5,env_decay=2000),graph,raw=quiet)
    assert window(high,2400,4800)>4*window(low,2400,4800)
    low=run(fn,params(filter=2,cutoff=50,env_amount=0,env_sens=0,env_attack=5,env_decay=2000),graph,raw=quiet)
    high=run(fn,params(filter=2,cutoff=50,env_amount=0,env_sens=24,env_attack=5,env_decay=2000),graph,raw=quiet)
    assert 4*window(high,2400,4800)<window(low,2400,4800)
    # Extended range still reaches 12 kHz at a low base cutoff.
    graph=signal(880,.12)
    full=run(fn,params(filter=2,cutoff=100,env_amount=100),graph)
    opened=run(fn,params(filter=2,cutoff=15,env_amount=300,env_sens=36,env_attack=1,env_decay=2000),graph)
    assert sum((a-b)**2 for a,b in zip(full[2400:4800],opened[2400:4800]))<max(1,window(full,1200,2400)*1e-5)
    print("POLY24 AD: RAW routing, fast attack, held chord no retrigger, real retrigger, polarity, full opening, DMA8/16 OK",flush=True)
def verify_follow(fn):
    n=24000
    graph=[int(FS*.025*math.sin(2*math.pi*880*i/48000)) for i in range(n) for _ in range(2)]
    # Independent RAW input, steady signal and silence, with the
    # graph signal unchanged throughout the test.
    raw=[int(FS*.04*math.sin(2*math.pi*220*i/48000)) for i in range(n) for _ in range(2)]
    opts=dict(filter=2,cutoff=33,env_amount=200,env_sens=24,env_attack=5,env_decay=100)
    follow=params(**opts,env_mode=1)
    ad=params(**opts,env_mode=0)
    y=run(fn,follow,graph,8,raw=raw)
    assert y==run(fn,follow,graph,16,raw=raw)
    a=run(fn,ad,graph,raw=raw)
    neutral=run(fn,params(**{**opts,"env_amount":100},env_mode=1),graph,raw=raw)
    assert run(fn,follow,graph,raw=None)==neutral
    assert energy(y)>4*energy(a), "FOLLOW did not sustain cutoff"
    assert energy(y)>4*energy(neutral)
    silent=raw[:n]+[0]*n
    z=run(fn,follow,graph,raw=silent)
    assert energy(z)<energy(y)/4, "FOLLOW did not close when RAW became silent"
    assert z[:n]==y[:n]
    neg=run(fn,params(**{**opts,"cutoff":65,"env_amount":0},env_mode=1),graph,raw=raw)
    neg_base=run(fn,params(**{**opts,"cutoff":65,"env_amount":100},env_mode=1),graph,raw=raw)
    assert energy(neg)<energy(neg_base)/2
    # Change mode during a held note, without resetting the running VCF.
    # Check the immediate continuation and the eventual AD decay.
    split=12016
    def switched(before,after):
        state=S()
        first=run(fn,before,graph[:2*split],8,state,raw=raw[:2*split])
        second=run(fn,after,graph[2*split:],8,state,raw=raw[2*split:])
        return first+second
    f_to_a=switched(follow,ad)
    a_to_f=switched(ad,follow)
    assert f_to_a[:2*split]==y[:2*split]
    assert a_to_f[:2*split]==a[:2*split]
    # The switch occurs midway through a control interval; neither
    # the envelope nor the filter history may be reset at that boundary.
    assert f_to_a[2*split:2*(split+16)]==y[2*split:2*(split+16)]
    assert a_to_f[2*split:2*(split+16)]==a[2*split:2*(split+16)]
    assert energy(f_to_a)<energy(y)/2
    assert energy(a_to_f)>energy(a)*4
    print("POLY24 FOLLOW: RAW sidechain, sustained tracking, decay, negative sweep, smooth live mode switching, DMA8/16 OK",flush=True)

def verify_resonance(fn,full):
    # Near the VCF center (cutoff control 33 = ~217 Hz).
    f=30*400**.33
    def signal(level,n):
        return [int(FS*level*math.sin(2*math.pi*f*i/48000)) for i in range(n) for _ in range(2)]
    quiet=signal(.01,4800)
    loud=[v*16 for v in quiet]
    # Compare level scaling through the entire mono wet path. Higher
    # resonance should introduce compression beyond the bank's own shaping.
    ratios=[]
    for resonance in (60,100):
        p=params(filter=3,cutoff=33,resonance=resonance)
        a=energy(run(fn,p,quiet))
        b=energy(run(fn,p,loud))
        assert a>0 and b>0
        ratios.append(b/(256*a))
    assert ratios[1]<.8*ratios[0],ratios
    # Deliberately stronger high-Q response at low levels; bounded by
    # the resonant loop saturation at high levels.
    tiny=signal(.0004,24000)
    e90=energy(run(fn,params(filter=3,cutoff=33,resonance=90),tiny))
    e100=energy(run(fn,params(filter=3,cutoff=33,resonance=100),tiny))
    assert e100>1.5*e90,(e100,e90)
    p=params(filter=2,resonance=100,cutoff=33,lfo_depth=75)
    assert run(fn,p,loud,8)==run(fn,p,loud,16)
    assert run(fn,p,[0]*512)==[0]*512
    if full:
        for mode in (1,2,3,4):
            for stereo in (0,100):
                p=params(filter=mode,decouple=stereo,spread=stereo,resonance=100,cutoff=33)
                out=run(fn,p,loud+[0]*48000)
                assert amp(out[-2048:])<500,(mode,stereo,amp(out[-2048:]))
    print("POLY24 resonance: level-dependent saturation, scaling ratios",ratios,"and DMA8/16 OK",flush=True)
def verify_transpose(fn,full=True):
    # A sustained single tone close to a bank center, followed by silence.
    # Measure after the tracked oscillator has crossed over from the input.
    f=220.0
    n=12000
    source=[int(FS*.065*math.sin(2*math.pi*f*i/48000)) for i in range(n) for _ in range(2)]
    x=source+[0]*(2*36000)
    base=dict(release=4000,drive=30)
    def power(y,hz,start,end):
        z=y[2*(n+start):2*(n+end):2]
        # Hann-windowed projection, normalized by neither length nor gain;
        # comparisons use identical windows.
        re=im=0.
        for i,v in enumerate(z):
            v*=.5-.5*math.cos(2*math.pi*i/(len(z)-1))
            p=2*math.pi*hz*i/48000
            re+=v*math.cos(p);im+=v*math.sin(p)
        return re*re+im*im
    def dominates(y,hz,other,start,end):
        # Allow small tracker errors without accepting the unshifted tone.
        peak=lambda q:max(power(y,q*k,start,end) for k in (.97,.985,1.,1.015,1.03))
        a,b=peak(hz),peak(other)
        assert a>2*b and a>1e8,(hz,other,start,end,a,b)
    neutral=run(fn,params(**base),x)
    assert neutral==run(fn,params(**base,transtime=10000),x)
    assert run(fn,params(transrelease=24,transtime=200),source)==run(fn,params(),source)
    for shift,target in ((0,f/2),(24,2*f)):
        shifted=run(fn,params(**base,transrelease=shift),x)
        dominates(shifted,target,f,7200,12000)
    p=params(**base,transrelease=24,transtime=200)
    glide=run(fn,p,x,8)
    dominates(glide,2*f,f,14400,24000)
    if full:
        assert glide==run(fn,p,x,16)
    print("POLY24 transpose: neutral, up/down octave and zero-delay glide"+(", DMA8/16" if full else ""),flush=True)

def verify_v10(fn):
    # The shaped fundamental gain should add predominantly the lower
    # note, not alter the octave controls or become an independent tone.
    n=24000
    x=[int(FS*(.06*math.sin(2*math.pi*82.4*i/48000)+.06*math.sin(2*math.pi*330*i/48000))) for i in range(n) for _ in range(2)]
    base=run(fn,params(drive=30),x)
    fund=run(fn,params(drive=30,fundamental=100),x)
    diff=[a-b for a,b in zip(fund[-16384::2],base[-16384::2])]
    def power(z,hz):
        re=im=0.
        for i,v in enumerate(z):
            w=.5-.5*math.cos(2*math.pi*i/(len(z)-1))
            p=2*math.pi*hz*i/48000
            re+=v*w*math.cos(p);im+=v*w*math.sin(p)
        return re*re+im*im
    assert power(diff,82.4)>10*max(1,power(diff,330)), "fundamental branch is not bass selective"
    half=run(fn,params(drive=30,fundamental=50),x)
    assert power(fund[-16384::2],82.4)>power(half[-16384::2],82.4)
    assert abs(power(fund[-16384::2],330)/power(base[-16384::2],330)-1)<.15
    assert run(fn,params(fundamental=100),[0]*512)==[0]*512
    assert run(fn,params(fundamental=100),x,8)==run(fn,params(fundamental=100),x,16)
    oct0=run(fn,params(drive=30,lower=40,upper=30),x)
    oct1=run(fn,params(drive=30,lower=40,upper=30,fundamental=100),x)
    assert max(abs((a-b)-(c-d)) for a,b,c,d in zip(oct1[-4096:],oct0[-4096:],fund[-4096:],base[-4096:]))<64
    # Early takeover changes the steady sound without requiring note-off.
    x=[int(FS*.065*math.sin(2*math.pi*220*i/48000)) for i in range(n) for _ in range(2)]
    live=run(fn,params(drive=30,release=4000,takeover=0),x)
    early=run(fn,params(drive=30,release=4000,takeover=1),x)
    assert sum((a-b)**2 for a,b in zip(live[-4096:],early[-4096:]))>1e8
    assert live==run(fn,params(drive=30,release=4000,takeover=201),x)
    assert run(fn,params(takeover=1),x)==run(fn,params(),x)
    assert run(fn,params(resynth_gain=36),x)==run(fn,params(),x)
    # Gain on the existing shaped oscillator only, on both held and
    # released notes. Default is unity and the endpoints are monotone.
    xs=x+[0]*24000
    opts=dict(drive=30,release=4000,takeover=1)
    a=run(fn,params(**opts,resynth_gain=0),xs)
    b=run(fn,params(**opts,resynth_gain=24),xs)
    g=run(fn,params(**opts,resynth_gain=36),xs)
    assert energy(g)>4*energy(b)>16*energy(a)
    assert sum(v*v for v in g[18000:22000])>sum(v*v for v in b[18000:22000])
    assert g==run(fn,params(**opts,resynth_gain=36),xs,8)
    assert run(fn,params(**opts,resynth_gain=36),[0]*512)==[0]*512
    # Transpose timer starts with decay, not during early sustain takeover.
    p=params(drive=30,release=4000,takeover=1,transrelease=24)
    shifted=run(fn,p,x)
    steady=shifted[-16384::2]
    assert power(steady,220)>5*max(1,power(steady,440)), "early sustain transposed before decay"
    assert run(fn,p,x+[0]*12000,8)==run(fn,p,x+[0]*12000,16)
    # Drift and unstable are inaudible with DRIFT disabled; all waves are
    # bounded, distinct and deterministic across supported DMA blocks.
    x=tone(12000)
    assert run(fn,params(unstable=100,drift_wave=3),x)==run(fn,params(),x)
    a=run(fn,params(drift=100,drift_rate=100,unstable=0),x)
    b=run(fn,params(drift=100,drift_rate=100,unstable=100),x)
    assert a!=b
    for wave in range(4):
        p=params(drift=100,drift_rate=100,unstable=75,drift_wave=wave)
        y=run(fn,p,x,8)
        assert y==run(fn,p,x,16) and amp(y)<=8*FS
    # Stereo bank and post-filter decoupling are independent.
    x=tone(12000)
    mono=run(fn,params(),x)
    assert mono[::2]==mono[1::2]
    for spread in (25,50,100):
        p=params(spread=spread)
        y=run(fn,p,x,8)
        assert y[::2]!=y[1::2] and y==run(fn,p,x,16)
    for spread in (0,100):
        p=params(filter=2,cutoff=33,resonance=20,decouple=100,spread=spread)
        y=run(fn,p,x,8)
        assert y[::2]!=y[1::2] and y==run(fn,p,x,16)
        assert amp(y)<=8*FS
    # WIDTH is a wet-only mid/side law, with bit-identical full width
    # and matching channels when collapsed, including with FILTER off.
    for opts in (dict(spread=100),dict(filter=2,spread=100,decouple=50,cutoff=33),
                 dict(filter=2,spread=0,decouple=50,cutoff=33)):
        wide=run(fn,params(**opts),x)
        narrow=run(fn,params(**opts,width=0),x)
        assert narrow[::2]==narrow[1::2]
        assert max(abs(2*m-l-r) for m,l,r in zip(narrow[::2],wide[::2],wide[1::2]))<=3
        assert wide==run(fn,params(**opts,width=100),x,8)
        assert narrow==run(fn,params(**opts,width=0),x,8)
    # A always uses the base cutoff; B alone moves with DECOUPLE.
    # WIDTH collapses the two processed paths, not the bank or dry path.
    for mode in (1,2,3,4):
        for spread in (0,100):
            opts=dict(filter=mode,cutoff=33,resonance=20,spread=spread)
            base=run(fn,params(**opts),x)
            wide=run(fn,params(**opts,decouple=50),x)
            assert wide==run(fn,params(**opts,decouple=50),x,8)
            assert wide[::2]==base[::2], "DECOUPLE changed the primary filter"
            assert wide[1::2]!=base[1::2]
            if spread==0:assert base[::2]==base[1::2]
            narrow=run(fn,params(**opts,decouple=50,width=0),x)
            assert narrow[::2]==narrow[1::2]
            assert max(abs(2*m-l-r) for m,l,r in zip(narrow[::2],wide[::2],wide[1::2]))<=3
    assert run(fn,params(dry=61,wet=0,width=0,spread=100),x)==x
    print("POLY24: fundamental, resynth gain, LOWER/UPPER, two VCFs, DECOUPLE, WIDTH, DMA8/16 OK",flush=True)

def verify(fn,full=True):
    assert run(fn,params(),[0]*512)==[0]*512
    verify_env(fn)
    verify_follow(fn)
    verify_resonance(fn,full)
    verify_transpose(fn,full)
    if full:verify_v10(fn)
    x=tone(4800 if full else 1024)
    assert run(fn,params(dry=61,wet=0),x)==x
    p=params(drift=80,filter=2,lfo_depth=75,release=1000,flatten=40,attack=50)
    assert run(fn,p,x,8)==run(fn,p,x,16)
    assert amp(run(fn,params(),x))>0
    assert run(fn,params(drift=80),x)!=run(fn,params(),x)
    assert run(fn,params(filter=2,cutoff=35),x)!=run(fn,params(),x)
    synced=dict(filter=2,lfo_depth=100,lfo_sync=1,lfo_rate_div=4)
    assert run(fn,params(**synced),x)!=run(fn,params(**synced,bpm=180),x)
    if full:
        x=tone(24000)+[0]*48000
        a=run(fn,params(release=2000),x)
        b=run(fn,params(),x)
        assert amp(a[-4800:])>max(50,amp(b[-4800:])*2),(amp(a[-4800:]),amp(b[-4800:]))
        # Release eventually expires; silence must not create self-oscillation.
        tail=run(fn,params(release=100),tone(12000)+[0]*96000)
        assert amp(tail[-4800:])<100
        for f in range(5):
            for stereo in (0,100):
                y=run(fn,params(filter=f,spread=stereo,decouple=stereo,resonance=100,drift=100,
                    lfo_wave=f,lfo_depth=100,env_amount=200,release=1000),tone(2400))
                assert max(y)<=8*FS and min(y)>=-8*FS
    print("POLY24: silence, dry unity, DMA8/16, filter, drift, sync"+(", release" if full else ""),flush=True)
# Excite the complete bank with the new controls at high load.
FULL_BANK=dict(release=10000,takeover=1,fundamental=100,lower=100,upper=100,q=40,attack=2000,drive=100,
               flatten=100,drift=100,drift_rate=100,unstable=100,drift_wave=3,
               filter=2,cutoff=70,resonance=100,decouple=100,spread=100,resynth_gain=36,env_amount=300,
               env_sens=36,env_attack=1,env_decay=5,lfo_depth=100,lfo_rate=100,lfo_wave=5)

def bank_excitation():
    signal=[]
    for i in range(65536):
        phase=i%32768
        amp=1 if phase<18000 else max(0,1-(phase-18000)/3500)
        chord=sum(math.sin(2*math.pi*i*80*2**(j/6)/48000+j*.73) for j in range(24))
        sample=round(.035*FS*amp*chord)
        signal.extend((sample,sample))
    return signal

GLIDE_BANK=dict(FULL_BANK,transrelease=24,transtime=2000)
SPREAD_BANK=dict(spread=70,upper=35,lower=25)

def compare_pcm(fn,count=None,references=None):
    signal=bank_excitation()
    # Also guard the v6 release glide and the state carried across changes
    # between the single-pass bank and the tracked/articulated bank.
    transitions=(GLIDE_BANK,{},dict(drift=90,drift_wave=2),
                 dict(GLIDE_BANK,transrelease=0,upper=0),dict(lower=60,upper=50),
                 {},dict(GLIDE_BANK,transrelease=0),dict(drift=100,drift_wave=1))
    # Retain exact v11/v12 fingerprints for unchanged SPLIT paths.
    # Cases formerly using the removed four-VCF topology now use SPLIT
    # and are compared across host/native and DMA block sizes.
    baseline={
        "default": "555b7ee5fd936b79223f20199b226d6253728f8aea09dee3004c825d8e05be67",
        "split": "41ec65a0acf98a96d1482c1d3669ca9f97c6cc0d82e5c7516953668213619d33",
        "spread": "d3c44485958011a6d3e54d7593036874e891ae304f49d1d0620dbeed5f4ef4e4"
    }
    cases=("glide","switch","default","factory","split","decoupled_mono","follow","edit","spread")
    measured={}
    for dma in (8,16):
        Block=C.c_int32*(dma*2)
        for case in cases:
            state=S()
            settings={'default':{},'glide':GLIDE_BANK,'spread':SPREAD_BANK,
                      'decoupled_mono':dict(FULL_BANK,spread=0),'follow':dict(FULL_BANK,env_mode=1)}.get(case,FULL_BANK)
            p=params(factory=case=="factory",**settings)
            digest=hashlib.sha256()
            total=peak=0
            for i in range(0,len(signal)//2,dma):
                if case=='switch' and i%4096==0:
                    p=params(**transitions[(i//4096)%len(transitions)])
                if case=='edit' and i%256==0:
                    k=i//256
                    p=params(**{**FULL_BANK,'q':4+k%37,'release':10000 if k%4 else 0,
                        'filter':k%5,'drift_wave':k%4,'lfo_wave':k%6,
                        'spread':k%101,'decouple':k%101,'env_mode':(k//3)%2,'width':k%101,'resynth_gain':k%37,'takeover':k%202,'fundamental':100 if k%3 else 0,'unstable':k%101,
                        'drift':100 if k%5 else 0,'attack':0 if k%3 else 122,
                        'flatten':100 if k%2 else 0,'cutoff':k%101,
                        'lfo_sync':k%2,'lfo_rate_div':4,'bpm':105})
                p[16]=int(case=='edit' and i==8192)
                block=Block(*signal[2*i:2*(i+dma)])
                physical=Block(*signal[2*i:2*(i+dma)])
                raw_port(p,physical)
                if count is not None:count.value=0
                fn(state,p,block,dma)
                digest.update(struct.pack('<'+'i'*(dma*2),*block))
                if count is not None:
                    total+=count.value
                    peak=max(peak,count.value)
            actual=digest.hexdigest()
            expected=references.get(case) if references is not None else measured.get(case)
            if expected is not None:assert actual==expected,(dma,case,actual,expected)
            if case in baseline:assert actual==baseline[case],(dma,case,actual,baseline[case])
            measured[case]=actual
            if count is not None:
                print(f"PCM parity, DMA{dma} {case}: {total*dma/65536:.1f} avg / {peak} peak instructions")
    return measured

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp);lib=work/"host.so"
        subprocess.run([os.environ.get("CC","cc"),"-std=c11","-O2","-Wall","-Wextra","-Werror",
            "-ffp-contract=off","-shared","-fPIC","-DLLFX_HEADROOM=1","-DLLFX_SAMPLE_RATE=48000",
            "-DLLFX_SNAPSHOT_BYTES=32","-I"+str(ROOT/"sdk/llfx"),str(SRC),"-o",str(lib)],check=True)
        host=C.CDLL(str(lib)).llfx_process
        verify(host)
        defaults={p["name"].lower().replace(" ","_"):p["default"] for p in SPEC["parameters"]}
        assert all(defaults[k]==v for k,v in FACTORY_DEFAULTS.items()),defaults
        factory=run(host,params(factory=True),tone(8192),8)
        assert amp(factory)>0 and factory==run(host,params(factory=True),tone(8192),16)
        host_references=compare_pcm(host)
        if len(sys.argv)>1:
            from pi32_model import translate
            blob=Path(sys.argv[1]).read_bytes()
            assert blob[6]==4 and blob[33]==2 and blob[4]&64
            size,code,entry=struct.unpack_from("<HHH",blob,26)
            size|=int.from_bytes(blob[38:40],"little")<<16
            assert size==CAP
            offset=(68+24*blob[32]+int.from_bytes(blob[64:68],"little")+15)&~15
            native=work/"native";native.mkdir()
            model=translate(blob[offset:offset+code],entry,native,CAP,PORT_BYTES,count_instructions=True,raw_input=True)
            fn=model.process
            verify(fn,False)
            count=C.c_uint.in_dll(model,"instruction_count")
            s=S();p=params(drift=100,release=2000,filter=2,resonance=100,lfo_depth=100,flatten=100,attack=100)
            compare_pcm(fn,count,host_references)
            worst=0
            x=tone(2048)
            for i in range(0,len(x),16):
                count.value=0;run(fn,p,x[i:i+16],8,s);worst=max(worst,count.value)
            print("POLY24 PI32 peak instructions/8 frames",worst,flush=True)
