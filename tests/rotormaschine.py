"""ROTORMASCHINE host and optional packaged PI32 regression and profile."""
import ctypes as C
import json
import os
from pathlib import Path
import random
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"modules/pedal-effects/rotormaschine.c"
SPEC=json.loads(SRC.with_suffix(".json").read_text())
P=C.c_uint8*44
FS=1<<23

def params(**kw):
    p=P(1,SPEC['parameters'][1]['default'],100,60,100,50,40,60,100,32,3,0,12)
    fields={"speed":0,"latch":1,"rate":2,"depth":3,"width":4,"balance":5,
            "mix":6,"doppler":7,"inertia":8,"mode":11,"level":12,
            "reset":16,"presses":19,"cancel":21}
    for k,v in kw.items():
        if k=="xover":
            p[9],p[10]=v&255,v>>8
        else:
            p[fields[k]]=v
    return p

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
    assert params()[1] == 1, 'factory LATCH must be on'
    rng=random.Random(4201)
    x=[rng.randrange(-FS,FS) for _ in range(8192)]
    assert render(fn,State(),params(mix=0),x)==x
    assert render(fn,State(),params(),[0]*1024)==[0]*1024
    for mode in (0,1):
        for speed in (0,1,2):
            p=params(mode=mode,speed=speed,rate=200,depth=100,doppler=100,mix=100)
            a,b=State(),State()
            assert render(fn,a,p,x,8)==render(fn,b,p,x,16)
            assert bytes(a)==bytes(b)
        mono=[v for i in range(4096) for v in [rng.randrange(-1000000,1000001)]*2]
        neutral=render(fn,State(),params(mode=mode,depth=0,doppler=0,mix=100),mono)
        assert max(abs(u-v) for u,v in zip(neutral,mono))<=2
        y=render(fn,State(),params(mode=mode,width=0,mix=100),x)
        assert y[256::2]==y[257::2]
        y=render(fn,State(),params(mode=mode,width=100,mix=100),mono)
        assert y[::2]!=y[1::2]
        a=State()
        p=params(mode=mode,mix=100)
        render(fn,a,p,x)
        p[16]=1
        assert call(fn,a,p,[0]*16)==[0]*16
        p[16]=0
        assert render(fn,a,p,[0]*4096)==[0]*4096
    # Compare latch transitions with the same explicit SPEED changes.
    a,b=State(),State()
    p,manual=params(latch=1,presses=253),params(latch=0,presses=253)
    def equivalent():
        for _ in range(100):
            block=[rng.randrange(-1000000,1000001) for _ in range(32)]
            assert call(fn,a,p,block)==call(fn,b,manual,block)
    equivalent()
    p[19]=254;manual[0]=2;equivalent()
    p[1]=0;p[19]=255;equivalent()
    p[1]=1;equivalent()
    p[19]=0;manual[0]=1;equivalent()
    p[21]=1;p[19]=1;equivalent()
    p[19]=2;manual[0]=2;equivalent()
    p[1]=0;equivalent()
    p[0]=manual[0]=0;equivalent()
    # The firmware keeps only the declared prefix and sends RESET on re-enable.
    for block_size in (8,16):
        for start,target in ((1,2),(2,1)):
            a=State()
            p=params(speed=start,latch=1,mix=100,presses=254)
            render(fn,a,p,x,block_size)
            p[19]=255
            render(fn,a,p,x,block_size)
            assert bytes(a)[0]==target
            for binding in (1,0,1,0):
                p[1]=binding
                render(fn,a,p,x,block_size)
                prefix=bytes(a)[:16]
                C.memset(C.addressof(a)+16,0,C.sizeof(a)-16)
                assert bytes(a)[:16]==prefix and not any(bytes(a)[16:])
                p[19]=(p[19]+1)&255
                p[21]=(p[21]+1)&255
                p[16]=1
                assert call(fn,a,p,[0]*(2*block_size))==[0]*(2*block_size)
                assert bytes(a)[0]==target
                p[16]=0
                expected=State()
                q=params(speed=target,mix=100)
                call(fn,expected,q,[0]*(2*block_size))
                assert render(fn,a,p,x,block_size)==render(fn,expected,q,x,block_size)
            # Editing SPEED while bypassed deliberately overrides retained speed.
            C.memset(C.addressof(a)+16,0,C.sizeof(a)-16)
            p[0]=0;p[16]=1
            call(fn,a,p,[0]*(2*block_size))
            assert bytes(a)[0]==0
    # Neutral AM/Doppler isolate the fixed pre-MIX wet gain.
    gain=10**(1.5/20)
    amp=1000000
    for mode in (0,1):
        for mix in (0,40,100):
            for speed,target in ((0,1.),(1,1.),(2,gain)):
                s=State()
                p=params(mode=mode,mix=mix,speed=speed,depth=0,doppler=0)
                y=render(fn,s,p,[amp,amp]*256)
                expected=amp*(1.+mix*.01*(target-1.))
                assert abs(y[-1]-expected)<=3,(speed,mix,y[-1],expected)
        assert render(fn,State(),params(mode=mode,mix=0,speed=2),x)==x
    # Zero motor inertia still slews; reversals start at the current gain.
    traces=[]
    for block_size in (8,16):
        s=State()
        p=params(latch=1,mix=100,inertia=0,depth=0,doppler=0)
        steady=render(fn,s,p,[amp,amp]*256,block_size)
        assert abs(steady[-1]-amp)<=2
        def step(counter,frames):
            p[19]=counter
            return render(fn,s,p,[amp,amp]*frames,block_size)[::2]
        up=step(1,960)
        assert amp<up[0]<amp+1000 and up[-1]<amp*gain
        assert all(b>=a-1 for a,b in zip(up,up[1:]))
        down=step(2,960)
        assert abs(down[0]-up[-1])<1000 and down[-1]>amp
        assert all(b<=a+1 for a,b in zip(down,down[1:]))
        full=step(3,12000)
        assert abs(full[-1]-amp*gain)<=3
        assert all(b>=a-1 for a,b in zip(full,full[1:]))
        slow=step(4,12000)
        assert abs(slow[-1]-amp)<=3
        assert all(b<=a+1 for a,b in zip(slow,slow[1:]))
        traces.append(up+down+full+slow)
        # Start with exactly zero MIX so the existing mix-knob smoother
        # cannot confound the wet-only test with its settling residual.
        dry=State(); q=params(mix=0,latch=1,inertia=0)
        assert render(fn,dry,q,x,block_size)==x
        q[19]=1
        assert render(fn,dry,q,x,block_size)==x
        q[19]=2
        assert render(fn,dry,q,x,block_size)==x
    assert traces[0]==traces[1]
    # At default inertia the compensation moves with the treble rotor.
    s=State(); p=params(mix=100,latch=1,inertia=100,depth=0,doppler=0)
    render(fn,s,p,[amp,amp]*256)
    p[19]=1
    y=render(fn,s,p,[amp,amp]*960)
    assert amp<y[-1]<amp*1.03
    print("ROTORMASCHINE: retained latch, smooth fixed +1.5 dB wet-only FAST gain, reset, dual/full, mono, width and DMA8/16 OK",flush=True)

def profile(fn,State):
    for mode in (0,1):
        p=params(mode=mode,speed=2,rate=200,depth=100,doppler=100,mix=100)
        s=State()
        peaks=[]
        for i in range(160):
            fn.instructions.value=0
            call(fn,s,p,[FS//4,-FS//8]*8)
            peaks.append(fn.instructions.value)
        print("PI32 instructions/8 frames", "FULL" if mode else "DUAL",
              "first",peaks[0],"steady peak",max(peaks[32:]),flush=True)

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
