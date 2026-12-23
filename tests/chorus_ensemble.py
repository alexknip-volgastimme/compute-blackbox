"""CHORUS ENSEMBLE: host and native PI32 regressions."""
import ctypes as C
import json
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"modules/pedal-effects/chorus-ensemble.c"
SPEC=json.loads(SRC.with_suffix(".json").read_text())
P=C.c_uint8*44
FS=1<<23
WET_GAIN=10**(6/20)
FIELDS={p["name"].lower().replace(" ","_"):i for i,p in enumerate(SPEC["parameters"])}
def params(**kw):
    p=[v["default"] for v in SPEC["parameters"]]
    for k,v in kw.items():p[FIELDS[k]]=v
    return P(*p)

def call(fn,s,p,x):
    a=(C.c_int32*len(x))(*x)
    fn(s,p,a,len(x)//2)
    return list(a)

def render(fn,s,p,x,n=16):
    out=[]
    for i in range(0,len(x),2*n):out.extend(call(fn,s,p,x[i:i+2*n]))
    return out

def signal(hz,n=8192,stereo=False):
    return [v for i in range(n) for v in (int(.15*FS*math.sin(2*math.pi*hz*i/48000)),0 if stereo else int(.15*FS*math.sin(2*math.pi*hz*i/48000)))]

def rms(a):return math.sqrt(sum(x*x for x in a)/len(a))

def verify(fn,State):
    rng=random.Random(921)
    x=[rng.randrange(-FS//2,FS//2) for _ in range(8192)]
    assert render(fn,State(),params(mix=0),x)==x
    assert render(fn,State(),params(),[0]*1024)==[0]*1024
    one=signal(440,stereo=True)
    y=render(fn,State(),params(mode=1,mix=100),one)
    assert max(map(abs,y[1::2]))==0 and max(map(abs,y[::2]))>1000
    y=render(fn,State(),params(width=0,mix=100),one)
    assert y[::2]==y[1::2]
    y=render(fn,State(),params(width=100,mix=100,decouple=100),one)
    assert y[::2]!=y[1::2]
    y=render(fn,State(),params(width=100,mix=100,voices=1),one)
    assert y[::2]==y[1::2]
    # Coincident taps retain normalized feedback; output compensation
    # follows sqrt(N/2) with unity at 1 and 2 voices.
    p=params(depth=0,tone=100,mix=100,voices=1,width=0,decouple=0)
    impulse=[FS//4]*2+[0]*4094
    a=render(fn,State(),p,impulse)
    assert abs(a[2*576]-FS//4*WET_GAIN)<=3
    for n in (2,3,6):
        p[2]=n
        b=render(fn,State(),p,impulse)
        g=math.sqrt(n/2)
        assert max(abs(u*g-v) for u,v in zip(a,b))<=16
    # Feedback echoes retain the same relative gain as the single voice.
    p=params(depth=0,tone=100,mix=100,voices=1,width=0,feedback=180,decouple=0)
    a=render(fn,State(),p,impulse)
    for n in (2,3,6):
        p[2]=n
        b=render(fn,State(),p,impulse)
        assert max(abs(u*math.sqrt(n/2)-v) for u,v in zip(a,b))<=32
    # DECOUPLE is inert at one voice, also when the control changes live.
    for mode in (0,1):
        p=params(mode=mode,voices=1,decouple=0)
        q=params(mode=mode,voices=1,decouple=100)
        assert render(fn,State(),p,x)==render(fn,State(),q,x)
        s,t=State(),State()
        for i in range(0,len(x),32):
            q[3]=(i//32)%101
            assert call(fn,s,p,x[i:i+32])==call(fn,t,q,x[i:i+32])
    # At zero depth, DECOUPLE alone separates the base delays.
    for n in (2,3,6):
        for spread in (50,100):
            p=params(depth=0,tone=100,mix=100,voices=n,width=0,decouple=spread)
            y=render(fn,State(),p,impulse)[::2]
            nz=[i for i,v in enumerate(y) if abs(v)>8]
            first=576-144*spread//100
            last=576+1008*spread//100
            assert abs(nz[0]-first)<=1 and abs(nz[-1]-last)<=1,(n,spread,nz)
            assert abs(sum(y)-FS//4*math.sqrt(n/2)*WET_GAIN)<128
    # Old snapshots may contain 7-12 voices or a nonzero retired CHOIR
    # byte. Clamp voice count and ignore the byte without shifting controls.
    for mode in (0,1):
        p=params(mode=mode,voices=6,decouple=100)
        q=P(*p)
        q[2]=12
        q[12]=99
        assert render(fn,State(),p,x)==render(fn,State(),q,x)
    # Decoupled voices change the sound without independent LFOs.
    a=render(fn,State(),params(decouple=0,voices=6),x)
    # Each WAVE has a distinct trajectory and streams across host block sizes.
    shapes=[]
    for wave in range(5):
        p=params(wave=wave,rate=100,mode=1,voices=6,decouple=100,depth=100,mix=100)
        shapes.append(render(fn,State(),p,x+x,8))
        assert shapes[-1]==render(fn,State(),p,x+x,16)
    assert all(shapes[i]!=shapes[j] for i in range(5) for j in range(i))
    b=render(fn,State(),params(decouple=100,voices=6),x)
    assert a!=b
    # Bass is preserved as original stereo low band even at 100% wet.
    bass=[FS//8,-FS//16]*4096
    for n in (1,2,6):
        y=render(fn,State(),params(mix=100,low_cut=77,voices=n,decouple=100),bass)
        assert max(abs(a-b) for a,b in zip(y[-512:],bass[-512:]))<64
    # Uncorrelated delayed taps retain the v4 wet gain compensation.
    noise=[v for _ in range(24000) for v in [rng.randrange(-FS//8,FS//8)]*2]
    wet_rms=[]
    for n in (2,3,6):
        y=render(fn,State(),params(voices=n,decouple=100,depth=0,width=0,mix=100,tone=100),noise)
        wet_rms.append(rms(y[8192:]))
    assert min(wet_rms)/max(wet_rms)>.75,wet_rms
    print("DECOUPLE 100 broadband wet RMS (2,3,6 voices):",wet_rms,flush=True)
    hi=signal(10000)
    dark=render(fn,State(),params(tone=0,depth=0,mix=100),hi)
    bright=render(fn,State(),params(tone=100,depth=0,mix=100),hi)
    assert rms(dark[-4096:])<.3*rms(bright[-4096:])
    # Stable feedback at either extreme; no self-oscillation.
    for fb in (0,200):
        seed=[FS//8]*2+[0]*47998
        p=params(feedback=fb,depth=100,tone=100,mix=100,voices=6,decouple=100)
        y=render(fn,State(),p,seed)
        assert max(map(abs,y))<FS
        assert rms(y[-4096:])<FS*.01
    # Block partition invariance with live control edits and sync.
    a,b=State(),State()
    for i in range(0,len(x),32):
        p=params(rate=100,depth=(i//32)%101,voices=1+(i//64)%6,
                 decouple=(i//16)%101,feedback=(i//32)%201,
                 low_cut=(i//32)%78,tone=(i//32)%101,mode=(i//256)&1,
                 width=(i//32)%101,sync=8)
        struct.pack_into("<f",p,28,5.25)
        assert render(fn,a,p,x[i:i+32],8)==render(fn,b,p,x[i:i+32],16)
    assert bytes(a)==bytes(b)
    # Repeated expansion/contraction across 6 voices, including edits
    # within an LFO tick: no stale inactive state or bad delay reads.
    for mode in (0,1):
        s,t=State(),State()
        for i in range(0,len(x),32):
            p=params(mode=mode,voices=(6,1,5,2)[(i//32)%4],
                     decouple=100,depth=100,feedback=200)
            a=render(fn,s,p,x[i:i+32],8)
            b=render(fn,t,p,x[i:i+32],16)
            assert a==b and max(map(abs,a))<8*FS
        assert bytes(s)==bytes(t)
    s=State()
    p=params(mode=1,feedback=200,mix=100,voices=6,decouple=100)
    render(fn,s,p,x)
    p[16]=1
    assert call(fn,s,p,[0]*16)==[0]*16
    p[16]=0
    assert render(fn,s,p,[0]*4096)==[0]*4096
    print("CHORUS ENSEMBLE: dry unity, normalized voices, fractional delay, width, DECOUPLE spread, 6 voices, stereo isolation, bass preservation, tone, feedback, sync, live edits and reset OK",flush=True)

def profile(fn,State):
    for mode in (0,1):
        for voices in (1,2,6):
            counts=[]
            for spread in (0,100):
                peak=0
                s=State()
                p=params(mode=mode,voices=voices,feedback=160,rate=100,decouple=spread)
                for i in range(300):
                    fn.instructions.value=0
                    call(fn,s,p,[FS//4,-FS//8]*8)
                    if i>=256:peak=max(peak,fn.instructions.value)
                counts.append(peak)
                print("PI32 peak instructions/8 frames",mode,voices,spread,peak,flush=True)
            assert abs(counts[0]-counts[1])<=128,(mode,voices,counts)

def compare_v6(fn,State,old,OldState):
    rng=random.Random(222)
    x=[rng.randrange(-FS//2,FS//2) for _ in range(8192)]
    # At unity LEVEL with LOW CUT off, dry stays exactly as in v6,
    # and only the old processed contribution receives the +6 dB trim.
    def check(u,v,inp,mix):
        dry=(1-mix/100)
        expected=[dry*w+WET_GAIN*(z-dry*w) for z,w in zip(v,inp)]
        assert max(abs(m-n) for m,n in zip(u,expected))<=32,(mix,max(abs(m-n) for m,n in zip(u,expected)))
    for mode in (0,1):
        for voices in (1,2,3,6):
            for mix in (0,50,100):
                p=params(mode=mode,voices=voices,mix=mix)
                a,b=State(),OldState()
                check(render(fn,a,p,x),render(old,b,p,x),x,mix)
                # Compare live edits without changing the mix or clean low band.
                for i in range(0,len(x),32):
                    p=params(mode=mode,voices=voices,rate=(i//32)%101,
                             depth=(i//16)%101,decouple=(i//32)%101,
                             feedback=2*((i//32)%101),tone=(i//32)%101,
                             mix=mix,width=(i//32)%101)
                    inp=x[i:i+32]
                    check(call(fn,a,p,inp),call(old,b,p,inp),inp,mix)
    print("v6 comparison: +6 dB processed voices, unchanged dry at MIX 0/50/100, mono/stereo and live controls",flush=True)

def compile_host(src,lib):
    subprocess.run([os.environ.get("CC","cc"),"-std=c11","-O2","-Wall","-Wextra","-Werror",
                    "-ffp-contract=off","-shared","-fPIC","-DLLFX_HEADROOM=1","-DLLFX_SAMPLE_RATE=48000",
                    "-I"+str(ROOT/"sdk/llfx"),"-I"+str(SRC.parent),str(src),"-o",str(lib)],check=True)
    return C.CDLL(str(lib)).llfx_process

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp)
        host=compile_host(SRC,work/"host.so")
        HostState=C.c_uint32*(SPEC["state_bytes"]//4)
        verify(host,HostState)
        reference=os.environ.get("CHORUS_V6_REFERENCE")
        if reference:
            oldsrc=Path(reference)/"chorus-ensemble.c"
            oldhost=compile_host(oldsrc,work/"old.so")
            compare_v6(host,HostState,oldhost,C.c_uint32*(16740//4))
        if len(sys.argv)>1:
            from latency_modules import module
            proc,State=module(sys.argv[1],work/"native",count_instructions=True)
            verify(proc,State)
            if reference:
                old,OldState=module(Path(reference)/"chorus-ensemble.llfx",work/"old-native")
                compare_v6(proc,State,old,OldState)
            profile(proc,State)
