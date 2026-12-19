"""Measure the archived Tommy LLFX at both supported interrupt lengths."""
import ctypes as ct
import math
from pathlib import Path
import sys
import tempfile
from latency_modules import module,call

with tempfile.TemporaryDirectory() as work:
    proc,State=module(sys.argv[1] if len(sys.argv) > 1 else "archive/llfx/tommy/tommy-v2.llfx",Path(work)/"model",True)
    def render(size=8,amp=1500000,hz=220,gain=70,bass=50,treble=70,volume=100,dry=0,clip=0):
        p=(ct.c_uint8*16)(gain,bass,treble,volume,dry,clip)
        s=State()
        src=[]; out=[]; peak=0
        for at in range(0,16384,size):
            mono=[round(amp*math.sin(2*math.pi*hz*i/48000)) if i<4096 else 0 for i in range(at,at+size)]
            block=[v for x in mono for v in (x,x//2)]
            src+=block
            proc.instructions.value=0
            out+=call(proc,s,p,block)
            peak=max(peak,proc.instructions.value)
        return src,out,peak

    costs=[]
    for gain in (0,50,100):
        for clip in range(3):
            args=dict(gain=gain,clip=clip,bass=100,treble=100,amp=8388607)
            _,out,cost=render(**args)
            assert render(size=16,**args)[1]==out
            assert max(map(abs,out))<16777216
            assert max(map(abs,out[-32:]))<.1*max(map(abs,out))
            costs.append(cost)
    src,wet,_=render(amp=8388607)
    mix=render(amp=8388607,dry=100)[1]
    assert max(map(abs,mix))>8388607
    assert max(abs(m-w-x) for m,w,x in zip(mix,wet,src))<=2
    assert render(volume=0,dry=100)[1]==render()[0]
    def rms(**args):
        samples=render(**args)[1][4096:8192:2]
        return math.sqrt(sum(x*x for x in samples)/len(samples))
    assert rms(hz=82,bass=100,amp=4000)>rms(hz=82,bass=0,amp=4000)
    assert rms(hz=4000,treble=100)>rms(hz=4000,treble=0)
    outputs=[render(clip=i)[1] for i in range(3)]
    assert len({tuple(a) for a in outputs})==3
    x,y,_=render(hz=500,amp=3000,treble=100)
    assert sum(a*b for a,b in zip(x,y))>0
    print("DMA8 peak instructions",max(costs))
