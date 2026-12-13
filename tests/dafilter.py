"""DAFILTER host and packaged PI32 tests."""
import ctypes as C
import json
import math
import os
from pathlib import Path
import random
import subprocess
import struct
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"modules/pedal-effects/dafilter.c"
SPEC=json.loads(SRC.with_suffix(".json").read_text())
P=C.c_uint8*44
FS=1<<23
FIELDS=("spacing","decay","yah","smooth","depth","direction","sens","attack","release","level","mix")

def params(**kw):
    p=P()
    offset=0
    for name,desc in zip(FIELDS,SPEC["parameters"]):
        value=kw.get(name,desc["default"])
        p[offset]=value & 255
        if desc["bits"]==16:
            p[offset+1]=value>>8
        offset+=desc["bits"]//8
    p[16]=kw.get("reset",0)
    return p

def call(fn,s,p,x):
    a=(C.c_int32*len(x))(*x)
    fn(s,p,a,len(x)//2)
    return list(a)

def render(fn,s,p,x,n=16):
    out=[]
    for i in range(0,len(x),2*n): out.extend(call(fn,s,p,x[i:i+2*n]))
    return out

def verify(fn,State):
    rng=random.Random(606)
    x=[rng.randrange(-FS//4,FS//4) for _ in range(8192)]
    assert render(fn,State(),params(mix=0),x)==x
    assert render(fn,State(),params(),[0]*8192)==[0]*8192
    assert render(fn,State(),params(),[0,FS//2]*1024)==[0]*2048
    # A live MIX edit must reach the same exact endpoint as a fresh load.
    s=State()
    call(fn,s,params(mix=0),[0,FS-1]*8)
    assert render(fn,s,params(mix=100),[0,FS-1]*2048)[-256:]==[0]*256
    wet=render(fn,State(),params(),x)
    assert wet[::2]==wet[1::2] and max(map(abs,wet))>FS//100
    half=render(fn,State(),params(mix=50),x)
    assert max(abs(a-(b+c)/2) for a,b,c in zip(half,x,wet))<3
    # A bandpass-only wet path rejects DC, including the left input.
    dc=render(fn,State(),params(mix=100,sens=100,depth=78),[FS//4,0]*48000)
    assert max(map(abs,dc[-512:]))<100
    a,b=State(),State()
    for k in range(200):
        p=params(spacing=(k*37)%151,yah=(k*13)%151,decay=(k*73)%1201,
                 depth=150,direction=k&1,sens=100,attack=1,release=10,
                 smooth=1,level=24,mix=k%101)
        segment=x[:256]
        out=render(fn,a,p,segment,8)
        assert out==render(fn,b,p,segment,16)
        assert max(map(abs,out))<FS
    assert bytes(a)==bytes(b)
    p=params(reset=1)
    fresh=State()
    assert call(fn,a,p,x[:16])==call(fn,fresh,p,x[:16])
    assert bytes(a)==bytes(fresh)
    for hz in (82,220,440,760,1550,2200,2500):
        tone=[int((FS-1)*math.sin(2*math.pi*hz*i/48000)) for i in range(12000)]
        out=render(fn,State(),params(),[v for y in tone for v in (y,y)])
        assert max(map(abs,out))<FS,hz
    print("Stereo dry, wet isolation, DC rejection, DMA8/16 edits, reset and full-scale tones OK")

def verify_sweeps(fn,State):
    # A small impulse on an otherwise silent manual setting excites both
    # resonators. Check separate local maxima and the valley between them.
    def response(yah):
        y=render(fn,State(),params(depth=0,yah=yah),[FS//32,0]+[0]*4094)[::2]
        def magnitude(hz):
            phase=math.tau*hz/48000
            re=sum(w*math.cos(phase*i) for i,w in enumerate(y))
            im=sum(w*math.sin(phase*i) for i,w in enumerate(y))
            return math.hypot(re,im)
        low=max(range(150,1060,10),key=magnitude)
        high=max(range(1200,2800,10),key=magnitude)
        assert magnitude((low+high)/2)<.7*min(magnitude(low),magnitude(high))
        return low,high
    closed,opened=response(0),response(150)
    print("Measured formants in Hz",closed,opened)
    assert closed[0]<350 and closed[1]>2100 and opened[0]>850 and opened[1]<1600

def verify_timing(fn,State):
    # Observe the normalized articulation after the envelope and SMOOTH.
    for p in (params(),params(sens=100,depth=78,mix=100)):
        peaks=[]
        for db in (-40,-30,-20,-10,0):
            s=State()
            amp=round((FS-1)*10**(db/20))
            pos=[]
            for block in range(1200):
                level=amp if block<650 or block>=900 else 0
                call(fn,s,p,[level,level]*16)
                pos.append(struct.unpack_from("<f",bytes(s),60)[0])
            peaks.append(max(pos[:300]))
            assert pos[0]<.1 and pos[600]<.8*peaks[-1]
            assert max(pos[900:])>.95*peaks[-1]
        assert all(a<b for a,b in zip(peaks,peaks[1:])),peaks
        print("Articulation peaks at -40 to 0 dBFS",*[round(v,3) for v in peaks])

def profile(fn,State):
    for case in ("wah","manual","spacing edits"):
        s=State()
        p=params(depth=0 if case=="manual" else 92)
        costs=[]
        for block in range(6000):
            if case=="spacing edits" and block%32==0:
                p[0]=20 if p[0]==9 else 9
            mono=[int(.5*FS*math.sin(2*math.pi*220*(block*8+i)/48000)) for i in range(8)]
            fn.instructions.value=0
            call(fn,s,p,[sample for sample in mono for _ in range(2)])
            if block>=300:
                costs.append(fn.instructions.value)
        print(f"DAFILTER PI32 {case}, instructions/DMA8: {sum(costs)/len(costs):.0f} average, {max(costs)} peak",flush=True)

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp); lib=work/"host.so"
        subprocess.run([os.environ.get("CC","cc"),"-std=c11","-O2","-Wall","-Wextra","-Werror",
                        "-ffp-contract=off","-shared","-fPIC","-DLLFX_HEADROOM=1","-DLLFX_SAMPLE_RATE=48000",
                        "-I"+str(ROOT/"sdk/llfx"),str(SRC),"-o",str(lib)],check=True)
        host=C.CDLL(str(lib)).llfx_process
        host_state=C.c_uint32*(SPEC["state_bytes"]//4)
        verify(host,host_state)
        verify_sweeps(host,host_state)
        verify_timing(host,host_state)
        if len(sys.argv)>1:
            # The generic latency_modules loader only forwards host controls
            # for port 3; DAFILTER uses port 2 and also needs RESET at byte 16.
            from pi32_model import translate
            blob=Path(sys.argv[1]).read_bytes()
            assert blob[6]==4 and blob[33]==2
            size,code,entry=struct.unpack_from("<HHH",blob,26)
            size|=int.from_bytes(blob[38:40],"little")<<16
            capacity=(max(size,512)+15)&~15
            offset=(68+24*blob[32]+int.from_bytes(blob[64:68],"little")+15)&~15
            native=work/"native"
            native.mkdir()
            model=translate(blob[offset:offset+code],entry,native,capacity,44,count_instructions=True)
            proc=model.process
            proc.instructions=C.c_uint.in_dll(model,"instruction_count")
            State=C.c_uint8*capacity
            verify(proc,State)
            verify_sweeps(proc,State)
            verify_timing(proc,State)
            profile(proc,State)
