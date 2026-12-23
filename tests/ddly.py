"""DDLY host regressions and packaged pi32v2 checks."""
import ctypes as ct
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
SRC=ROOT/"modules/pedal-effects/ddly.c"
SPEC=json.loads(SRC.with_suffix(".json").read_text())
P=ct.c_uint8*44
FS=1<<23

def params(**kw):
    d=dict(time=400,div=2,feedback=35,wet=49,dry=61,spread=0,sync=0,hi=20000,
           lo=20,depth=0,rate=74,wave=0,tails=1,bpm=120,reset=0)
    d.update(kw)
    p=P()
    struct.pack_into("<H6BHH4B",p,0,d["time"],d["div"],d["feedback"],d["wet"],d["dry"],
                     d["spread"],d["sync"],d["hi"],d["lo"],d["depth"]|((d["rate"]&1)<<7),d["rate"]>>1,d["wave"],d["tails"])
    p[16],p[17]=d["reset"],d["bpm"]
    return p

def call(proc,s,p,x):
    a=(ct.c_int32*len(x))(*x)
    proc(s,p,a,len(x)//2)
    return list(a)

def render(proc,State,p,x,block=16):
    s=State()
    out=[]
    for i in range(0,len(x),block*2):
        out.extend(call(proc,s,p,x[i:i+block*2]))
    return out

def impulse(n):
    return [FS//4]*2+[0]*(2*n-2)

def verify(proc,State,full):
    if full:
        fields={p["name"]:p for p in SPEC["parameters"]}
        assert fields["MOD RATE"]["max"]==160 and fields["MOD RATE"]["default"]==74
        assert len(set(fields["MOD RATE"]["choices"]))==161
        ui=json.loads(SRC.with_suffix(".ui.json").read_text())
        assert ui["primary"][5]["fields"][-1]=="SPREAD" and ui["setup"]["sync"]=="SYNC"
        assert SPEC["host_tails"]["default"] and "TAILS" not in fields
        for depth in (0,1,60):
            for old in range(81):
                p=params(depth=depth,rate=2*old)
                assert p[12]==depth and p[13]==old
                p=params(depth=depth,rate=2*old+1) if old<80 else p
                if old<80: assert p[12]==depth|128 and p[13]==old
    # The new odd detents must produce distinct modulation.
    x0=impulse(1000)
    assert render(proc,State,params(time=5,wet=61,dry=0,depth=60,rate=158),x0)!=render(proc,State,params(time=5,wet=61,dry=0,depth=60,rate=159),x0)
    rng=random.Random(44)
    x=[rng.randrange(-FS//2,FS//2) for _ in range(4096)]
    assert render(proc,State,params(wet=0),x)==x
    assert not any(render(proc,State,params(wet=0,dry=0),x))
    dry = render(proc,State,params(wet=0,dry=67),x)
    boost = 10**(6/20)
    assert max(abs(y-boost*v) for y,v in zip(dry,x)) < 3
    source = impulse(64)
    wet = render(proc,State,params(time=1,feedback=0,wet=67,dry=0),source)
    both = render(proc,State,params(time=1,feedback=0,wet=67,dry=67),source)
    assert abs(wet[96]-boost*FS/4) < 3 and both[96:] == wet[96:]
    assert abs(both[0]-boost*FS/4) < 3 and both[0] == both[1]
    for ms in ((1,400,799,800) if full else (1,50)):
        n=ms*48
        y=render(proc,State,params(time=ms,wet=61,dry=0,feedback=0),impulse(n+8))
        assert y[::2]==y[1::2]
        assert [i for i,v in enumerate(y[::2]) if v]==[n],ms
        assert abs(y[2*n]-FS//4)<=512
    y=render(proc,State,params(time=1,wet=61,dry=0,feedback=0,spread=100),impulse(1500))
    assert y[96]==FS//4 and y[97]==0
    assert y[(48+1440)*2+1]==FS//4
    y=render(proc,State,params(time=1,wet=61,dry=0,feedback=50),impulse(250))[::2]
    for i in range(1,5):
        assert abs(y[48*i]-(FS//4)*.5**(i-1))<=512
    # The first echo crosses HI CUT once, the second crosses it twice.
    lag=50*48
    def echoes(hi,feedback=90,spread=0,lo=20):
        return render(proc,State,params(time=50,wet=61,dry=0,feedback=feedback,
                      hi=hi,spread=spread,lo=lo),impulse(3*lag))
    def relative_amplitude(echo,hz):
        phase=2*math.pi*hz/48000
        response=sum(v*complex(math.cos(i*phase),math.sin(i*phase))
                     for i,v in enumerate(echo))
        return abs(response)/sum(echo)
    left=echoes(450)[::2]
    lowest=left[lag:2*lag]
    assert left==echoes(0)[::2]
    assert .69<relative_amplitude(lowest,450)<.73
    assert relative_amplitude(lowest,4000)<.13
    assert .47<relative_amplitude(left[2*lag:],450)<.54
    assert relative_amplitude(echoes(1000)[2*lag:4*lag:2],450)>.89
    assert echoes(450,lo=1000)[2*lag:4*lag:2]==lowest
    for spread in (0,100):
        single=echoes(450,feedback=0,spread=spread)
        offset=lag+spread*1440//100
        assert single[2*lag:4*lag:2]==single[2*offset+1:2*(offset+lag):2]==lowest
        assert not any(single[4*lag::2])
    # Straight 1/32 at 250 BPM is exactly 30 ms, overriding free TIME.
    y=render(proc,State,params(time=1,div=5,sync=1,bpm=250,wet=61,dry=0,feedback=0),impulse(1456))[::2]
    assert [i for i,v in enumerate(y) if v]==[1440]
    # Spread does not alter the recirculated left tap.
    p=params(time=5,feedback=70,wet=61,dry=0,spread=100)
    assert render(proc,State,p,x)[::2]==render(proc,State,params(time=5,feedback=70,wet=61,dry=0),x)[::2]
    # Invalidation must suppress old history without a realtime ring clear.
    s=State(); p=params(time=1,wet=61,dry=0,feedback=80)
    call(proc,s,p,impulse(16))
    p[16]=1; assert call(proc,s,p,[0]*16)==[0]*16; p[16]=0
    for _ in range(16): assert call(proc,s,p,[0]*16)==[0]*16
    shapes=[]
    for wave in range(5):
        p=params(time=20,wet=61,dry=0,feedback=80,spread=100,depth=60,rate=160,wave=wave)
        shapes.append(render(proc,State,p,x+x,8))
        assert shapes[-1]==render(proc,State,p,x+x,16)
    assert all(shapes[i]!=shapes[j] for i in range(5) for j in range(i))
    if full:
        # Long repeats use a filtered 24 kHz history with linear reconstruction.
        for ms in (801,802,1000,1200,2000):
            n=min(ms,1200)*48
            trace=render(proc,State,params(time=ms,wet=61,dry=0,feedback=0),impulse(n+512))[::2]
            assert not any(trace[:n-1]) and max(trace[n-1:])>FS//16,ms
            assert abs(sum(trace)/(FS//4)-1)<.025,ms
        clipped=render(proc,State,params(sync=1,div=0,bpm=60,wet=61,dry=0,feedback=0),impulse(58112))
        assert clipped[::2]==trace
        def tone(ms,hz):
            n=ms*48
            source=[v for j in range(4800) for v in [round(.25*FS*math.sin(2*math.pi*j*hz/48000))]*2]
            wet=render(proc,State,params(time=ms,wet=61,dry=0,feedback=0),source+[0]*(2*n))
            window=wet[2*(n+256):2*(n+4352):2]
            return math.sqrt(sum(v*v for v in window)/len(window))/(.25*FS/math.sqrt(2))
        assert tone(800,18000)>.99
        assert tone(801,1000)>.98
        for hz in (13500,16000,18000,21000,23000):
            assert tone(801,hz)<.005,hz
        # A continuous bass tone exposes discontinuities when the read head
        # crosses a page boundary. Exercise both directions and BPM changes.
        state=State()
        previous=0
        frame=0
        for ms,sync,bpm in ((800,0,120),(801,0,120),(799,0,120),
                            (800,1,75),(800,1,74),(800,1,76)):
            cp=params(time=ms,wet=61,dry=0,feedback=0,sync=sync,bpm=bpm)
            for block in range(512):
                signal=[v for j in range(128) for v in
                        [round(.25*FS*math.sin(2*math.pi*(frame+j)/960))]*2]
                for sample in call(proc,state,cp,signal)[::2]:
                    if frame>48000:
                        assert abs(sample-previous)<.012*FS,(frame,ms,sync,bpm)
                    previous=sample
                    frame+=1
        # The old recording survives repeated page-rate changes. A constant
        # input reveals holes/level jumps even with maximum moving tap offsets.
        for block in (8,16,32,64,128):
            state=State(); frame=0
            for ms,length in ((799,72064),(1200,72192),(1,72192),(802,72192),
                              (800,24576),(801,24576),(799,24576)):
                cp=params(time=ms,wet=61,dry=0,feedback=110,spread=100,depth=60,rate=160)
                for pos in range(0,length,block):
                    buf=call(proc,state,cp,[FS//8]*(2*block))
                    if frame>70000: assert min(buf)>FS//16 and max(buf)<2*FS
                    frame+=block
        stimulus=x*8
        ys=[render(proc,State,params(time=20,wet=61,dry=0,feedback=80,depth=40,rate=160,wave=w),stimulus) for w in range(4)]
        assert all(ys[i]!=ys[j] for i in range(4) for j in range(i))
        # Filter corners in the recirculating loop and 110% bounded oscillation.
        dry=render(proc,State,params(time=1,wet=61,dry=0,feedback=90),impulse(1024))
        cut=render(proc,State,params(time=1,wet=61,dry=0,feedback=90,hi=1000,lo=1000),impulse(1024))
        assert dry!=cut
        y=render(proc,State,params(time=1,wet=61,dry=0,feedback=110),impulse(12000))[::2]
        assert max(abs(v) for v in y)<2*FS and max(abs(v) for v in y[-1000:])>FS//4
        # Both TIME and BPM edits preserve history and have identical results at DMA8/16.
        s,t=State(),State()
        p=params(time=10,wet=61,dry=0,feedback=80)
        for k in range(1000):
            if k==100: struct.pack_into("<H",p,0,15)
            if k==500: p[7]=1; p[2]=5; p[17]=250
            b=x[(k%128)*32:(k%128+1)*32]
            assert call(proc,s,p,b)==call(proc,t,p,b[:16])+call(proc,t,p,b[16:])
    print("DDLY: impulse, feedback, stereo spread, sync, reset, modulation and DMA8/16 OK",flush=True)

def native(path,work):
    from pi32_model import translate
    blob=Path(path).read_bytes()
    size,code,entry=struct.unpack_from("<HHH",blob,26)
    size|=int.from_bytes(blob[38:40],"little")<<16
    offset=(68+24*blob[32]+int.from_bytes(blob[64:68],"little")+15)&~15
    assert blob[33]==2
    work.mkdir()
    capacity=(size+15)&~15
    model=translate(blob[offset:offset+code],entry,work,capacity,44,count_instructions=True)
    proc=model.process
    State=ct.c_uint32*(capacity//4)
    verify(proc,State,False)
    count=ct.c_uint.in_dll(model,"instruction_count")
    for spread,depth in ((0,0),(100,0),(100,60)):
        p=params(time=1,spread=spread,depth=depth,rate=160,hi=5000,lo=150,feedback=100)
        s=State(); peaks=[]
        for _ in range(64):
            count.value=0; call(proc,s,p,[FS//4,-FS//8]*8); peaks.append(count.value)
        print("DDLY PI32 instructions/8 frames",spread,depth,"init",peaks[0],"steady peak",max(peaks[1:]))

    if "--profile" in sys.argv:
        # Count decoded target instructions separately from COMPUMULATOR IRQ time.
        for dma in (8,16):
            for name,start,end,options in (
                ("short",400,400,{}),("long",1000,1000,{}),
                ("filters",400,400,dict(hi=5000,lo=150)),
                ("mod",400,400,dict(depth=60,rate=160)),
                ("spread",400,400,dict(spread=100)),
                ("all",1000,1000,dict(spread=100,depth=60,rate=160,hi=5000,lo=150,feedback=110)),
                ("up",799,1200,dict(spread=100,depth=60,rate=160,feedback=110)),
                ("down",1200,799,dict(spread=100,depth=60,rate=160,feedback=110)),
            ):
                state=State()
                initial=params(time=start,**options)
                target=params(time=end,**options)
                Block=ct.c_int32*(dma*2)
                signal=[Block(*[((k*85937+j*3417)%1800001)-900000 for j in range(2*dma)])
                        for k in range(113)]
                for k in range(65024//dma):
                    proc(state,initial,Block.from_buffer_copy(signal[k%113]),dma)
                costs=[]
                for k in range((65024 if start!=end else 8192)//dma):
                    count.value=0
                    proc(state,target,Block.from_buffer_copy(signal[k%113]),dma)
                    costs.append(count.value)
                print(f"{name} DMA{dma}: {sum(costs)/len(costs):.1f} avg, {max(costs)} peak")

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp); lib=work/"host.so"
        subprocess.run([os.environ.get("CC","cc"),"-std=c11","-O2","-Wall","-Wextra","-Werror",
                        "-ffp-contract=off","-shared","-fPIC","-DLLFX_HEADROOM=1","-DLLFX_SAMPLE_RATE=48000",
                        "-I"+str(ROOT/"sdk/llfx"),str(SRC),"-o",str(lib)],check=True)
        host=ct.CDLL(str(lib)).llfx_process
        verify(host,ct.c_uint32*(SPEC["state_bytes"]//4),True)
        if len(sys.argv)>1: native(sys.argv[1],work/"native")
