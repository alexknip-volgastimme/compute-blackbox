"""FLANGER: host and native PI32 regressions."""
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
SRC=ROOT/"modules/pedal-effects/flanger.c"
SPEC=json.loads(SRC.with_suffix(".json").read_text())
P=C.c_uint8*44
FS=1<<23
D=[35,80,30,135,20,50,0,0,0,180,0,12,0,100]

def params(**kw):
    p=D.copy()
    fields={"rate":0,"depth":1,"manual":2,"feedback":3,"damp":4,
            "mix":5,"polarity":6,"wave":7,"stereo":8,"phase":9,
            "drift":10,"level":11,"sync":12,"width":13}
    for k,v in kw.items(): p[fields[k]]=v
    return P(*p)

def call(fn,s,p,x):
    a=(C.c_int32*len(x))(*x)
    fn(s,p,a,len(x)//2)
    return list(a)

def render(fn,s,p,x,n=16):
    out=[]
    for i in range(0,len(x),2*n):
        out.extend(call(fn,s,p,x[i:i+2*n]))
    return out

def verify(fn,State):
    rng=random.Random(921)
    x=[rng.randrange(-FS,FS) for _ in range(8192)]
    assert render(fn,State(),params(mix=0),x)==x
    assert render(fn,State(),params(),[0]*1024)==[0]*1024
    # True stereo dry/wet isolation versus a shared mono wet chain.
    one=[v for i in range(4096) for v in (int(FS*.2*math.sin(i*.071)),0)]
    y=render(fn,State(),params(stereo=1,mix=100),one)
    assert max(map(abs,y[1::2]))==0 and max(map(abs,y[::2]))>1000
    y=render(fn,State(),params(stereo=0,mix=100,width=0),one)
    assert y[::2]==y[1::2]
    # One shared mono wet history, stereo from the second modulated tap.
    p=params(stereo=0,mix=100,width=100,phase=180)
    w=render(fn,State(),p,one)
    assert w[::2]==y[::2] and w[::2]!=w[1::2]
    swapped=[v for i in range(0,len(one),2) for v in (one[i+1],one[i])]
    assert w==render(fn,State(),p,swapped)
    m=render(fn,State(),params(stereo=0,mix=100,width=50,phase=180),one)
    assert m[::2]==w[::2] and m[1::2]!=w[1::2] and m[1::2]!=y[1::2]
    assert render(fn,State(),params(stereo=1,mix=100,width=0),one)==render(
        fn,State(),params(stereo=1,mix=100,width=100),one)
    # Fractional delay, 3 ms exactly 144 samples, and the static comb.
    impulse=[FS//4]*2+[0]*2046
    p=params(depth=0,manual=30,feedback=100,damp=0,mix=100)
    y=render(fn,State(),p,impulse)[::2]
    assert abs(y[144]-FS//4)<=2 and sum(abs(v) for i,v in enumerate(y) if i!=144)<=4
    p[2]=1
    y=render(fn,State(),p,impulse)[::2]
    assert abs(y[4]-.2*(FS//4))<4 and abs(y[5]-.8*(FS//4))<4
    p[2]=30;p[5]=50
    y=render(fn,State(),p,impulse)
    p[6]=1
    z=render(fn,State(),p,impulse)
    assert y[0]==z[0]==FS//8 and abs(y[288]+z[288])<=2
    # All LFOs are different, with independent left/right timing.
    shapes=[]
    for wave in range(4):
        p=params(wave=wave,rate=100,stereo=1,phase=180,drift=10,feedback=185)
        a,b=State(),State()
        u=render(fn,a,p,x,8)
        assert u==render(fn,b,p,x,16) and bytes(a)==bytes(b)
        shapes.append(u)
    assert all(shapes[i]!=shapes[j] for i in range(4) for j in range(i))
    paired=[v for i in range(4096) for v in [int(.1*FS*math.sin(i*.1))]*2]
    y=render(fn,State(),params(stereo=1,phase=0,drift=0),paired)
    assert y[::2]==y[1::2]
    y=render(fn,State(),params(stereo=1,phase=180,drift=10),paired)
    assert y[::2]!=y[1::2]
    # Sync and edits across block sizes, including repeated mode switches.
    s,t=State(),State()
    for i in range(0,len(x),32):
        p=params(rate=100,manual=1+(i//32)%100,depth=(i//32)%101,
                 feedback=(i//32)%201,damp=(i//32)%101,polarity=(i//64)&1,
                 wave=(i//128)%4,stereo=(i//256)&1,drift=10,sync=8,width=(i//32)%101)
        struct.pack_into("<f",p,28,5.25)
        assert render(fn,s,p,x[i:i+32],8)==render(fn,t,p,x[i:i+32],16)
    assert bytes(s)==bytes(t)
    s=State()
    p=params(stereo=0,width=0,feedback=135)
    render(fn,s,p,paired)
    p[13]=100
    wide=render(fn,s,p,paired)
    assert wide[::2]!=wide[1::2]
    p[13]=0
    mono=render(fn,s,p,paired)
    assert mono[-512::2]==mono[-511::2]
    # Both maximum feedback polarities oscillate but remain bounded.
    for feedback in (0,200):
        p=params(depth=0,manual=30,feedback=feedback,damp=0,mix=100)
        seed=[FS//8]*2+[0]*95998
        y=render(fn,State(),p,seed)[::2]
        rms=math.sqrt(sum((a/FS)**2 for a in y[-4096:])/4096)
        assert .05<rms<2,(feedback,rms)
        assert max(map(abs,y))<2*FS
    # Damping reduces high-frequency loop content compared to DAMP=0.
    def tail(damp):
        p=params(depth=0,manual=20,feedback=180,damp=damp,mix=100)
        a=render(fn,State(),p,[FS//4]*2+[0]*8190)[::2]
        return sum((a[i]-a[i-1])**2 for i in range(500,len(a)))
    assert tail(100)<tail(0)*.5
    # Reset discards prior ring contents without a large synchronous memset.
    s=State()
    p=params(stereo=1,feedback=200,damp=0,mix=100)
    render(fn,s,p,x)
    p[16]=1
    assert call(fn,s,p,[0]*16)==[0]*16
    p[16]=0
    assert render(fn,s,p,[0]*4096)==[0]*4096
    print("FLANGER: fractional delay, dry unity, four waves, mono width, true stereo, sync, damping, oscillation, live edits and reset OK",flush=True)

def profile(fn,State):
    for stereo,width in ((0,0),(0,100),(1,100)):
        for fb in (100,200):
            peak=0
            s=State()
            p=params(stereo=stereo,feedback=fb,rate=100,drift=10,width=width)
            for i in range(160):
                fn.instructions.value=0
                call(fn,s,p,[FS//4,-FS//8]*8)
                if i>=128: peak=max(peak,fn.instructions.value)
            print("PI32 peak instructions/8 frames",stereo,width,fb-100,peak,flush=True)

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp); lib=work/"host.so"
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
