"""PHASER host regressions and optional packaged PI32 instruction profile."""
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
SRC=ROOT/"modules/pedal-effects/phaser.c"
SPEC=json.loads(SRC.with_suffix(".json").read_text())
P=ct.c_uint8*44
FS=1<<23
D=[50,100,4,100,28,2,50,0,0,180,0,12,0]  # 540 Hz

def params(**kw):
    p=D.copy()
    fields={"rate":0,"depth":1,"stages":2,"feedback":3,"mix":6,"wave":7,
            "stereo":8,"phase":9,"drift":10,"level":11,"sync":12}
    for key,value in kw.items():
        if key=="center":
            p[4],p[5]=value&255,value>>8
        else:
            p[fields[key]]=value
    return P(*p)

def call(proc,state,p,x):
    a=(ct.c_int32*len(x))(*x)
    proc(state,p,a,len(x)//2)
    return list(a)

def render(proc,State,p,x,block=16):
    s=State()
    out=[]
    for i in range(0,len(x),block*2):
        out.extend(call(proc,s,p,x[i:i+block*2]))
    return out

def verify(proc,State):
    rng=random.Random(632)
    x=[rng.randrange(-FS,FS) for _ in range(2048)]
    assert render(proc,State,params(mix=0),x)==x
    # Mono wet is shared, but the dry stereo channels remain separate.
    mono=render(proc,State,params(mix=100),x)
    assert mono[::2]==mono[1::2]
    stereo=render(proc,State,params(stereo=1,mix=100,phase=0),[a for a in x for _ in range(2)])
    assert stereo[::2]==stereo[1::2]
    wide=render(proc,State,params(stereo=1,phase=180,drift=10),[a for a in x for _ in range(2)])
    assert wide[::2]!=wide[1::2]
    for stages in (4,8,12,24):
        # Static all-pass has unit impulse energy, independent of stages.
        impulse=[FS//8]*2+[0]*8190
        y=render(proc,State,params(depth=0,stages=stages,mix=100),impulse)[::2]
        energy=sum((v/(FS//8))**2 for v in y)
        assert abs(energy-1)<.003,(stages,energy)
        for stereo in (0,1):
            for feedback in (0,100,200):
                p=params(stages=stages,stereo=stereo,feedback=feedback,rate=100,drift=10)
                assert render(proc,State,p,x,8)==render(proc,State,p,x,16)
    # At quarter/three-quarter cycle the four LFOs have distinct, ordered
    # coefficient targets; inverse saw must actually run in reverse.
    coefficients=[]
    for wave in range(4):
        s=State()
        p=params(rate=100,wave=wave)
        for _ in range(25):
            call(proc,s,p,[0,0]*16)
        q1=struct.unpack_from("<f",bytes(s),108)[0]
        for _ in range(50):
            call(proc,s,p,[0,0]*16)
        q3=struct.unpack_from("<f",bytes(s),108)[0]
        coefficients.append((q1,q3))
    tri,sine,saw,inv=coefficients
    assert sine[0]<inv[0]<tri[0]<saw[0],coefficients
    assert saw[1]<tri[1]<inv[1]<sine[1],coefficients
    for wave in range(4):
        for stereo in (0,1):
            p=params(rate=100,wave=wave,stereo=stereo,phase=180,drift=10,feedback=180)
            assert render(proc,State,p,x*3,8)==render(proc,State,p,x*3,16)
    print("PHASER: all four LFO shapes, both saw directions and wrap at DMA8/16 OK",flush=True)
    # Structural edits with accumulated drift must remain finite and deterministic.
    s,t=State(),State()
    p=params(rate=100,stereo=1,drift=10,phase=180)
    for _ in range(1200):
        call(proc,s,p,[10000,10000]*16)
        call(proc,t,p,[10000,10000]*8)
        call(proc,t,p,[10000,10000]*8)
    p[2]=24
    for _ in range(16):
        block=[10000,-20000]*16
        assert call(proc,s,p,block)==call(proc,t,p,block[:16])+call(proc,t,p,block[16:])
    # Tempo sync, independent of DMA size.
    p=params(sync=1,stereo=1,drift=5)
    p[13],p[17]=4,105  # 1/8
    assert render(proc,State,p,x,8)==render(proc,State,p,x,16)
    # Keep the displayed +/-100% range and saturate the DSP at the old +/-86% settings.
    seed=[FS//10]*2+[0]*(2*24000-2)
    for endpoint,limit,inner in ((0,14,16),(200,186,184)):
        def response(fb):
            return render(proc,State,params(depth=0,feedback=fb,mix=100),seed)
        assert response(endpoint)==response(limit)
        assert response(inner)!=response(limit)
    print("PHASER: dry, mono/stereo, all-pass energy, sync, DMA8/16 and feedback limits OK",flush=True)

def profile(proc,State):
    for stages in (4,8,12,24):
        for stereo in (0,1):
            for fb in (100,200):
                p=params(stages=stages,stereo=stereo,feedback=fb,rate=100,drift=10)
                s=State()
                peaks=[]
                for i in range(18):
                    proc.instructions.value=0
                    call(proc,s,p,[FS//4,-FS//8]*8)
                    peaks.append(proc.instructions.value)
                print("PI32 instructions/8 frames",stages, "stereo",stereo,
                      "feedback",fb-100,"first",peaks[0],"steady peak",max(peaks[1:]))

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp)
        lib=work/"host.so"
        subprocess.run([os.environ.get("CC","cc"),"-std=c11","-O2","-Wall","-Wextra","-Werror",
                        "-ffp-contract=off","-shared","-fPIC","-DLLFX_HEADROOM=1","-DLLFX_SAMPLE_RATE=48000",
                        "-I"+str(ROOT/"sdk/llfx"),str(SRC),"-o",str(lib)],check=True)
        host=ct.CDLL(str(lib)).llfx_process
        verify(host,ct.c_uint32*(SPEC["state_bytes"]//4))
        if len(sys.argv)>1:
            from latency_modules import module
            proc,State=module(sys.argv[1],work/"native",count_instructions=True)
            verify(proc,State)
            profile(proc,State)
