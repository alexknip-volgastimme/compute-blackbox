"""Host and PI32 regression for DOPPELFILTER (EC-4250 reduced model)."""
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
SRC=ROOT/"modules/pedal-effects/doppelfilter.c"
SPEC=json.loads(SRC.with_suffix(".json").read_text())
FS=1<<23
P=C.c_uint8*44
State=C.c_uint32*(SPEC["state_bytes"]//4)

def params(sens=50,dist=0,res=50,level=12,reset=0):
    p=P(sens,dist,res,level)
    p[16]=reset
    return p

def call(fn,s,p,x):
    a=(C.c_int32*len(x))(*x)
    fn(s,p,a,len(x)//2)
    return list(a)

def render(fn,s,p,x,block=8):
    out=[]
    for i in range(0,len(x),block*2):
        out.extend(call(fn,s,p,x[i:i+2*block]))
    return out

def tone(hz,amp=.10,n=4096):
    return [v for i in range(n) for v in (int(FS*amp*math.sin(math.tau*hz*i/48000)),)*2]

def energy(x):
    return sum(v*v for v in x)/len(x)

def verify(fn,S):
    assert render(fn,S(),params(),[0]*1024)==[0]*1024
    x=tone(180)+tone(720)
    a=render(fn,S(),params(),x)
    assert a[::2]==a[1::2] and max(map(abs,a))>FS//100
    assert a==render(fn,S(),params(),x,16)
    assert a!=render(fn,S(),params(dist=1),x)
    assert a!=render(fn,S(),params(sens=0),x)
    assert a!=render(fn,S(),params(res=100),x)
    y=render(fn,S(),params(level=6),x)
    assert abs(math.sqrt(energy(y)/energy(a))-10**(-6/20))<.002
    rng=random.Random(4250)
    x=[rng.randrange(-FS*7,FS*7) for _ in range(256)]
    sa,sb=S(),S()
    for i in range(64):
        p=params(i*13%101,i%2,i*17%101,i%25)
        a=render(fn,sa,p,x,8)
        b=render(fn,sb,p,x,16)
        assert a==b
        assert max(map(abs,a))<=8*FS
    assert call(fn,sa,params(reset=1),x[:16])==call(fn,S(),params(reset=1),x[:16])
    # After input ceases, the output settles; no self-oscillating resonance.
    s=S()
    render(fn,s,params(res=100),tone(800,.5,2048))
    tail=render(fn,s,params(res=100),[0]*48000)
    assert max(map(abs,tail[-256:]))<FS//1000
    print("DOPPELFILTER: silence, sensitivity, fuzz, resonance, level, DMA8/16, reset and decay OK",flush=True)

def calibration():
    for rest,m,target in ((48.674286,17.078883,200),(227.837085,12.522949,800)):
        k=.632455532/math.sqrt(m)
        f0=rest*math.sqrt(m)
        peak=f0*math.sqrt(2/(1+math.sqrt(1+2*k*k)))
        assert abs(peak-target)<.1,(peak,target)
    print("Analog reduced-model calibration: 200 Hz / 800 Hz at 3 V, resonance 50",flush=True)

if __name__=="__main__":
    calibration()
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp)
        lib=work/"host.so"
        subprocess.run([os.environ.get("CC","cc"),"-std=c11","-O2","-Wall","-Wextra","-Werror",
                        "-ffp-contract=off","-shared","-fPIC","-DLLFX_HEADROOM=1","-DLLFX_SAMPLE_RATE=48000",
                        "-I"+str(ROOT/"sdk/llfx"),str(SRC),"-o",str(lib)],check=True)
        verify(C.CDLL(str(lib)).llfx_process,State)
        if len(sys.argv)>1:
            from pi32_model import translate
            blob=Path(sys.argv[1]).read_bytes()
            assert blob[6]==4 and blob[33]==2
            size,code,entry=struct.unpack_from("<HHH",blob,26)
            size|=int.from_bytes(blob[38:40],"little")<<16
            capacity=(max(size,512)+15)&~15
            offset=(68+24*blob[32]+int.from_bytes(blob[64:68],"little")+15)&~15
            native=work/"native"; native.mkdir()
            model=translate(blob[offset:offset+code],entry,native,capacity,44,count_instructions=True)
            fn=model.process
            S=C.c_uint8*capacity
            verify(fn,S)
            counter=C.c_uint.in_dll(model,"instruction_count")
            s=S(); p=params(); costs=[]
            for i in range(256):
                counter.value=0
                call(fn,s,p,tone(220,.2,8))
                costs.append(counter.value)
            print("PI32 instructions/DMA8: average",sum(costs)/len(costs),"peak",max(costs),flush=True)
