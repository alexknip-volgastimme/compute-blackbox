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
    # Coincident taps are normalized, including feedback.
    p=params(depth=0,tone=100,mix=100,voices=1,width=0)
    impulse=[FS//4]*2+[0]*4094
    a=render(fn,State(),p,impulse)
    assert abs(a[2*576]-FS//4)<=2
    p[2]=6
    b=render(fn,State(),p,impulse)
    assert max(abs(u-v) for u,v in zip(a,b))<=4
    # Decoupled voices change the sound without independent LFOs.
    a=render(fn,State(),params(decouple=0,voices=6),x)
    b=render(fn,State(),params(decouple=100,voices=6),x)
    assert a!=b
    # Bass is preserved as original stereo low band even at 100% wet.
    bass=[FS//8,-FS//16]*4096
    y=render(fn,State(),params(mix=100,low_cut=77),bass)
    assert max(abs(a-b) for a,b in zip(y[-512:],bass[-512:]))<64
    hi=signal(10000)
    dark=render(fn,State(),params(tone=0,depth=0,mix=100),hi)
    bright=render(fn,State(),params(tone=100,depth=0,mix=100),hi)
    assert rms(dark[-4096:])<.3*rms(bright[-4096:])
    # Stable feedback at either extreme; no self-oscillation.
    for fb in (0,200):
        seed=[FS//8]*2+[0]*47998
        p=params(feedback=fb,depth=0,tone=100,mix=100,voices=6)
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
    s=State()
    p=params(mode=1,feedback=200,mix=100)
    render(fn,s,p,x)
    p[16]=1
    assert call(fn,s,p,[0]*16)==[0]*16
    p[16]=0
    assert render(fn,s,p,[0]*4096)==[0]*4096
    print("CHORUS ENSEMBLE: dry unity, normalized voices, fractional delay, width, stereo isolation, bass preservation, tone, feedback, sync, live edits and reset OK",flush=True)

def profile(fn,State):
    for mode in (0,1):
        for voices in (1,2,6):
            peak=0
            s=State()
            p=params(mode=mode,voices=voices,feedback=160,rate=100)
            for i in range(300):
                fn.instructions.value=0
                call(fn,s,p,[FS//4,-FS//8]*8)
                if i>=256:peak=max(peak,fn.instructions.value)
            print("PI32 peak instructions/8 frames",mode,voices,peak,flush=True)

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp);lib=work/"host.so"
        subprocess.run([os.environ.get("CC","cc"),"-std=c11","-O2","-Wall","-Wextra","-Werror",
                        "-ffp-contract=off","-shared","-fPIC","-DLLFX_HEADROOM=1","-DLLFX_SAMPLE_RATE=48000",
                        "-I"+str(ROOT/"sdk/llfx"),str(SRC),"-o",str(lib)],check=True)
        host=C.CDLL(str(lib)).llfx_process
        verify(host,C.c_uint32*(SPEC["state_bytes"]//4))
        if len(sys.argv)>1:
            from latency_modules import module
            proc,State=module(sys.argv[1],work/"native",count_instructions=True)
            verify(proc,State)
            profile(proc,State)
