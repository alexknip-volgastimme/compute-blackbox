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
RAW_PTR=68+C.sizeof(C.c_void_p)
P=C.c_uint8*(RAW_PTR+C.sizeof(C.c_void_p))
State=C.c_uint32*(SPEC["state_bytes"]//4)

def params(sens=50,dist=0,res=50,level=12,reset=0,decay=0,source=1):
    p=P(sens,dist,res,level,decay,source)
    p[16]=reset
    return p

def call(fn,s,p,x,raw=None):
    a=(C.c_int32*len(x))(*x)
    rx=(C.c_int32*len(raw))(*raw) if raw is not None else None
    C.c_void_p.from_buffer(p,RAW_PTR).value=C.addressof(rx) if rx is not None else None
    fn(s,p,a,len(x)//2)
    C.c_void_p.from_buffer(p,RAW_PTR).value=None
    return list(a)

def render(fn,s,p,x,block=8,raw=None):
    out=[]
    for i in range(0,len(x),block*2):
        out.extend(call(fn,s,p,x[i:i+2*block],None if raw is None else raw[i:i+2*block]))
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
    # Reconstruct the untrimmed output from live TPT state with zero
    # input and known integrator states. Both modes use identical filter
    # input here; fuzz must be exactly 12 dB lower at steady mode.
    levels=[]
    for mode in (0,1):
        state=S()
        struct.pack_into("<f",state,4,.2)
        struct.pack_into("<f",state,24,.2)
        result=call(fn,state,params(dist=mode),[0,0])[0]
        levels.append(result)
    assert levels[0]!=0
    assert abs(levels[1]/levels[0]-10**(-12/20))<.00002,levels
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

def env_value(s):
    return struct.unpack_from("<f",bytes(s),48)[0]

def measured_peaks(s):
    # Recover the two TPT pole frequencies and damping from live state.
    # Convert the analog response peak back through bilinear prewarping.
    values=struct.unpack_from("<10f",bytes(s))
    peaks=[]
    for off in (0,5):
        g,k=values[off+2],values[off+4]
        ratio=math.sqrt(2/(1+math.sqrt(1+2*k*k)))
        peaks.append(48000/math.pi*math.atan(g*ratio))
    return peaks

def sweep_and_release(fn,S):
    results=[]
    for e,expected in ((0,(45,211)),(1.5,(49,220)),(1.75,(106,390)),
                       (2,(200,800)),(2.5,(340,1463)),(3,(444,1950)),
                       (4,(605,2692)),(6.88,(929,4174))):
        s=S()
        struct.pack_into("<f",s,48,e)
        call(fn,s,params(),[0]*16)
        actual=measured_peaks(s)
        assert all(abs(x-y)<max(3,y*.025) for x,y in zip(actual,expected)),(e,actual,expected)
        results.append(tuple(round(x) for x in actual))
    assert results[4][0]>6*results[1][0] and results[4][1]>6*results[1][1]
    # Check the real state trajectory, not the nominal RC constant alone.
    s=S()
    struct.pack_into("<f",s,48,3.)
    render(fn,s,params(),[0]*96000)
    e=env_value(s)
    assert 1.49<e<1.54,e
    # Keep input scaling unchanged; demonstrate level-dependent sweep on bass.
    low,high=S(),S()
    render(fn,low,params(),tone(82,.10,4096))
    render(fn,high,params(),tone(82,.25,4096))
    lo,hi=measured_peaks(low),measured_peaks(high)
    assert hi[0]>2*lo[0] and hi[1]>2*lo[1],(lo,hi)
    print("DOPPELFILTER live sweep peaks",results,
          "3V after 1s",round(e,4),"82Hz low/high",lo,hi,flush=True)

def sidechain_and_funk(fn,S):
    assert next(p for p in SPEC["parameters"] if p["name"]=="ENV SOURCE")["default"]==1
    # The 84k resistor speeds discharge without changing the attack.
    normal,funk=S(),S()
    for state,decay in ((normal,0),(funk,1)):
        struct.pack_into("<f",state,48,3.)
        render(fn,state,params(decay=decay),[0]*96000)
    assert 1.49<env_value(normal)<1.54
    assert .21<env_value(funk)<.24,env_value(funk)
    # With a silent chain a raw sidechain may move the filters, but must
    # never leak the raw waveform, even in DISTORTION mode.
    x=tone(180,.3,4096)
    silence=[0]*len(x)
    for dist in (0,1):
        a,b,c=S(),S(),S()
        assert render(fn,a,params(dist=dist,source=1),silence,raw=x)==silence
        assert env_value(a)>2.
        assert render(fn,b,params(dist=dist,source=0),silence,raw=x)==silence
        assert env_value(b)==0.
        assert max(map(abs,render(fn,c,params(dist=dist,source=1),x,raw=silence)))>100
        assert env_value(c)==0.
        # Missing raw slice gracefully falls back to local signal.
        assert render(fn,S(),params(dist=dist,source=1),x)==render(fn,S(),params(dist=dist,source=0),x)
        # Raw PCM24 upper bits are unspecified. Matching raw and local
        # input should produce the same result, across both DMA sizes.
        noisy=[C.c_int32((v&0xffffff)|0xa5000000).value for v in x]
        ref=render(fn,S(),params(dist=dist,source=0),x)
        assert ref==render(fn,S(),params(dist=dist,source=1),x,8,raw=noisy)
        assert ref==render(fn,S(),params(dist=dist,source=1),x,16,raw=noisy)
    print("DOPPELFILTER: FUNK release, RAW sidechain isolation, PCM24, null fallback, DMA8/16 OK",flush=True)

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp)
        lib=work/"host.so"
        subprocess.run([os.environ.get("CC","cc"),"-std=c11","-O2","-Wall","-Wextra","-Werror",
                        "-ffp-contract=off","-shared","-fPIC","-DLLFX_HEADROOM=1","-DLLFX_SAMPLE_RATE=48000",
                        "-I"+str(ROOT/"sdk/llfx"),str(SRC),"-o",str(lib)],check=True)
        host=C.CDLL(str(lib)).llfx_process
        verify(host,State)
        sweep_and_release(host,State)
        sidechain_and_funk(host,State)
        if len(sys.argv)>1:
            from pi32_model import translate
            blob=Path(sys.argv[1]).read_bytes()
            assert blob[6]==4 and blob[33]==2
            size,code,entry=struct.unpack_from("<HHH",blob,26)
            size|=int.from_bytes(blob[38:40],"little")<<16
            capacity=(max(size,512)+15)&~15
            offset=(68+24*blob[32]+int.from_bytes(blob[64:68],"little")+15)&~15
            native=work/"native"; native.mkdir()
            model=translate(blob[offset:offset+code],entry,native,capacity,C.sizeof(P),count_instructions=True,raw_input=True,raw_input_offset=68)
            fn=model.process
            S=C.c_uint8*capacity
            verify(fn,S)
            sweep_and_release(fn,S)
            sidechain_and_funk(fn,S)
            counter=C.c_uint.in_dll(model,"instruction_count")
            s=S(); p=params(); costs=[]
            for i in range(256):
                counter.value=0
                call(fn,s,p,tone(220,.2,8))
                costs.append(counter.value)
            print("PI32 instructions/DMA8: average",sum(costs)/len(costs),"peak",max(costs),flush=True)
            s=S(); p=params(dist=1,decay=1,source=1); costs=[]
            for i in range(256):
                counter.value=0
                x=tone(220,.2,8)
                call(fn,s,p,x,raw=x)
                costs.append(counter.value)
            print("PI32 RAW/FUNK instructions/DMA8: average",sum(costs)/len(costs),"peak",max(costs),flush=True)
