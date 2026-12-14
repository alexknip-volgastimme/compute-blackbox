"""POLY24 host and native smoke tests: release, modulation, DMA parity."""
import ctypes as C,hashlib,json,math,os,struct,subprocess,sys,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"modules/pedal-effects/poly24.c"
SPEC=json.loads(SRC.with_suffix(".json").read_text())
FS=1<<23
CAP=SPEC["state_bytes"]
P=C.c_uint8*80
S=C.c_uint8*CAP
def params(**kw):
    p=P()
    n=0
    for field in SPEC["parameters"]:
        name=field["name"].lower().replace(" ","_")
        value=kw.get(name,field["default"])
        for j in range(field["bits"]):
            if (value>>j)&1:p[44+(n+j)//8]|=1<<((n+j)%8)
        n+=field["bits"]
    if kw.get("sync_hz"):struct.pack_into("<f",p,28,kw["sync_hz"])
    return p
def run(fn,p,x,block=16,s=None):
    if s is None:s=S()
    out=[]
    for i in range(0,len(x),block*2):
        a=(C.c_int32*len(x[i:i+block*2]))(*x[i:i+block*2])
        fn(s,p,a,len(a)//2);out.extend(a)
    return out
def tone(n):
    return [int(FS*.065*(math.sin(2*math.pi*220*i/48000)+.6*math.sin(2*math.pi*329.63*i/48000))) for i in range(n) for _ in range(2)]
def amp(x):return max(map(abs,x),default=0)
def energy(x):
    return sum(v*v for v in x[-2048:])
def verify_env(fn):
    # -30 dBFS single-tone input, like a lightly played guitar.
    x=[int(FS*.0316227766*math.sin(2*math.pi*220*i/48000)) for i in range(4800) for _ in range(2)]
    # At zero amount, the detector sensitivity must not affect audio gain.
    for pos in (0,1):
        neutral=run(fn,params(filter=2,position=pos,cutoff=20,env_amount=100,env_sens=0),x)
        assert neutral==run(fn,params(filter=2,position=pos,cutoff=20,env_amount=100,env_sens=36),x)
    # Positive sweep opens a low-pass filter on a quiet note.
    low=run(fn,params(filter=2,cutoff=20,env_amount=200,env_sens=0,env_attack=5),x)
    high=run(fn,params(filter=2,cutoff=20,env_amount=200,env_sens=24,env_attack=5),x)
    assert energy(high)>4*energy(low),(energy(high),energy(low))
    # Negative sweep closes a filter starting at a higher cutoff.
    low=run(fn,params(filter=2,cutoff=50,env_amount=0,env_sens=0,env_attack=5),x)
    high=run(fn,params(filter=2,cutoff=50,env_amount=0,env_sens=24,env_attack=5),x)
    assert 4*energy(high)<energy(low),(energy(high),energy(low))
    p=params(filter=2,env_amount=200,env_sens=36,env_attack=1,env_decay=5)
    assert run(fn,p,x,8)==run(fn,p,x,16)
    # Full positive sweep opens to the 12 kHz maximum from ~74 Hz.
    x=[int(FS*.12*math.sin(2*math.pi*880*i/48000)) for i in range(12000) for _ in range(2)]
    full=run(fn,params(filter=2,cutoff=100,env_amount=100),x)
    opened=run(fn,params(filter=2,cutoff=15,env_amount=300,env_sens=36,env_attack=1),x)
    assert sum((a-b)**2 for a,b in zip(full[-2048:],opened[-2048:])) < max(1,energy(full)*1e-5)
    print("POLY24 ENV: positive/negative sweeps, 12 kHz opening, neutral unity, DMA8/16 OK",flush=True)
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
        p=params(filter=3,position=1,cutoff=33,resonance=resonance)
        a=energy(run(fn,p,quiet))
        b=energy(run(fn,p,loud))
        assert a>0 and b>0
        ratios.append(b/(256*a))
    assert ratios[1]<.8*ratios[0],ratios
    p=params(filter=2,position=1,resonance=100,cutoff=33,lfo_depth=75)
    assert run(fn,p,loud,8)==run(fn,p,loud,16)
    assert run(fn,p,[0]*512)==[0]*512
    if full:
        for mode in (1,2,3,4):
            for position in (0,1):
                p=params(filter=mode,position=position,resonance=100,cutoff=33)
                out=run(fn,p,loud+[0]*48000)
                assert amp(out[-2048:])<500,(mode,position,amp(out[-2048:]))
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
    assert neutral==run(fn,params(**base,transdelay=1000,transtime=10000),x)
    assert run(fn,params(transrelease=24,transdelay=250,transtime=200),source)==run(fn,params(),source)
    for shift,target in ((0,f/2),(24,2*f)):
        shifted=run(fn,params(**base,transrelease=shift),x)
        dominates(shifted,target,f,7200,12000)
    p=params(**base,transrelease=24,transdelay=250,transtime=200)
    glide=run(fn,p,x,8)
    dominates(glide,f,2*f,4800,9600)
    dominates(glide,2*f,f,28800,33600)
    if full:
        assert glide==run(fn,p,x,16)
    print("POLY24 transpose: neutral, up/down octave, delay and glide"+(", DMA8/16" if full else ""),flush=True)

def verify_v8(fn):
    # An unshaped fundamental branch should add predominantly the lower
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
    assert run(fn,params(fundamental=100),[0]*512)==[0]*512
    assert run(fn,params(fundamental=100),x,8)==run(fn,params(fundamental=100),x,16)
    # Early takeover changes the steady sound without requiring note-off.
    x=[int(FS*.065*math.sin(2*math.pi*220*i/48000)) for i in range(n) for _ in range(2)]
    live=run(fn,params(drive=30,release=4000,takeover=0),x)
    early=run(fn,params(drive=30,release=4000,takeover=100),x)
    assert sum((a-b)**2 for a,b in zip(live[-4096:],early[-4096:]))>1e8
    assert run(fn,params(takeover=100),x)==run(fn,params(),x)
    # Transpose timer starts with decay, not during early sustain takeover.
    p=params(drive=30,release=4000,takeover=100,transrelease=24)
    shifted=run(fn,p,x)
    steady=shifted[-16384::2]
    assert power(steady,220)>5*max(1,power(steady,440)), "early sustain transposed before decay"
    assert run(fn,p,x+[0]*12000,8)==run(fn,p,x+[0]*12000,16)
    # Drift and chaos are inaudible with DRIFT disabled; all waves are
    # bounded, distinct and deterministic across supported DMA blocks.
    x=tone(12000)
    assert run(fn,params(chaos=100,drift_wave=3),x)==run(fn,params(),x)
    a=run(fn,params(drift=100,drift_rate=100,chaos=0),x)
    b=run(fn,params(drift=100,drift_rate=100,chaos=100),x)
    assert a!=b
    for wave in range(4):
        p=params(drift=100,drift_rate=100,chaos=75,drift_wave=wave)
        y=run(fn,p,x,8)
        assert y==run(fn,p,x,16) and amp(y)<=8*FS
    print("POLY24 v8: fundamental, takeover, chaos, noise, DMA8/16 OK",flush=True)

def verify(fn,full=True):
    assert run(fn,params(),[0]*512)==[0]*512
    verify_env(fn)
    verify_resonance(fn,full)
    verify_transpose(fn,full)
    if full:verify_v8(fn)
    x=tone(4800 if full else 1024)
    assert run(fn,params(dry=61,wet=0),x)==x
    p=params(drift=80,filter=2,lfo_depth=75,release=1000,flatten=40,attack=50)
    assert run(fn,p,x,8)==run(fn,p,x,16)
    assert amp(run(fn,params(),x))>0
    assert run(fn,params(drift=80),x)!=run(fn,params(),x)
    assert run(fn,params(filter=2,cutoff=35),x)!=run(fn,params(),x)
    assert run(fn,params(filter=2,lfo_depth=100,lfo_sync=3,sync_hz=4),x)!=run(fn,params(filter=2),x)
    if full:
        x=tone(24000)+[0]*48000
        a=run(fn,params(release=2000),x)
        b=run(fn,params(),x)
        assert amp(a[-4800:])>max(50,amp(b[-4800:])*2),(amp(a[-4800:]),amp(b[-4800:]))
        # Release eventually expires; silence must not create self-oscillation.
        tail=run(fn,params(release=100),tone(12000)+[0]*96000)
        assert amp(tail[-4800:])<100
        for f in range(5):
            for pos in (0,1):
                y=run(fn,params(filter=f,position=pos,resonance=100,drift=100,
                    lfo_wave=f,lfo_depth=100,env_amount=200,release=1000),tone(2400))
                assert max(y)<=8*FS and min(y)>=-8*FS
    print("POLY24: silence, dry unity, DMA8/16, filter, drift, sync"+(", release" if full else ""),flush=True)
# Excite the complete bank with the new controls at high load.
FULL_BANK=dict(release=10000,takeover=100,fundamental=100,sub=100,oct_up=100,q=40,attack=2000,drive=100,
               flatten=100,drift=100,drift_rate=100,chaos=100,drift_wave=3,
               filter=2,position=1,cutoff=70,resonance=100,env_amount=300,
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

GLIDE_BANK=dict(FULL_BANK,transrelease=24,transdelay=10,transtime=2000)

def compare_pcm(fn,count=None,references=None):
    signal=bank_excitation()
    # Also guard the v6 release glide and the state carried across changes
    # between the single-pass bank and the tracked/articulated bank.
    transitions=(GLIDE_BANK,{},dict(drift=90,drift_wave=2),
                 dict(GLIDE_BANK,transrelease=0,oct_up=0),dict(sub=60,oct_up=50),
                 {},dict(GLIDE_BANK,transrelease=0),dict(drift=100,drift_wave=1))
    # v8 intentionally changes modulated and release PCM. Keep the v7
    # default sound fixture and require native and DMA parity against the
    # independently rendered host output for all changed cases.
    cases=("glide","switch","default","tails","edit")
    measured={}
    neutral="555b7ee5fd936b79223f20199b226d6253728f8aea09dee3004c825d8e05be67"
    for dma in (8,16):
        Block=C.c_int32*(dma*2)
        for case in cases:
            state=S()
            settings={'default':{},'glide':GLIDE_BANK}.get(case,FULL_BANK)
            p=params(**settings)
            digest=hashlib.sha256()
            total=peak=0
            for i in range(0,len(signal)//2,dma):
                if case=='switch' and i%4096==0:
                    p=params(**transitions[(i//4096)%len(transitions)])
                if case=='edit' and i%256==0:
                    k=i//256
                    p=params(**{**FULL_BANK,'q':4+k%37,'release':10000 if k%4 else 0,
                        'filter':k%5,'drift_wave':k%4,'position':k%2,'lfo_wave':k%6,
                        'takeover':k%101,'fundamental':100 if k%3 else 0,'chaos':k%101,
                        'drift':100 if k%5 else 0,'attack':0 if k%3 else 122,
                        'flatten':100 if k%2 else 0,'cutoff':k%101,'sync_hz':3.5 if k%2 else 0})
                p[16]=int(case=='edit' and i==8192)
                block=Block(*signal[2*i:2*(i+dma)])
                if count is not None:count.value=0
                fn(state,p,block,dma)
                digest.update(struct.pack('<'+'i'*(dma*2),*block))
                if count is not None:
                    total+=count.value
                    peak=max(peak,count.value)
            actual=digest.hexdigest()
            expected=references.get(case) if references is not None else measured.get(case)
            if expected is not None:assert actual==expected,(dma,case,actual,expected)
            if case=="default":assert actual==neutral,(dma,case,actual)
            measured[case]=actual
            if count is not None:
                print(f"PCM parity, DMA{dma} {case}: {total*dma/65536:.1f} avg / {peak} peak instructions")
    return measured

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp);lib=work/"host.so"
        subprocess.run([os.environ.get("CC","cc"),"-std=c11","-O2","-Wall","-Wextra","-Werror",
            "-ffp-contract=off","-shared","-fPIC","-DLLFX_HEADROOM=1","-DLLFX_SAMPLE_RATE=48000",
            "-DLLFX_SNAPSHOT_BYTES=32","-DLLFX_NATIVE_CLOCK=1","-I"+str(ROOT/"sdk/llfx"),str(SRC),"-o",str(lib)],check=True)
        host=C.CDLL(str(lib)).llfx_process
        verify(host)
        host_references=compare_pcm(host)
        if len(sys.argv)>1:
            from pi32_model import translate
            blob=Path(sys.argv[1]).read_bytes()
            assert blob[6]==4 and blob[33]==3 and blob[4]&64
            size,code,entry=struct.unpack_from("<HHH",blob,26)
            size|=int.from_bytes(blob[38:40],"little")<<16
            offset=(68+24*blob[32]+int.from_bytes(blob[64:68],"little")+15)&~15
            native=work/"native";native.mkdir()
            model=translate(blob[offset:offset+code],entry,native,CAP,80,count_instructions=True)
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
