"""Exercise the published native LLFX and the pre/post routing at both DMA sizes."""
import ctypes as ct
import math
from pathlib import Path
import sys
import tempfile
from latency_modules import module, call

with tempfile.TemporaryDirectory() as work:
    process, State = module(sys.argv[1] if len(sys.argv) > 1 else "archive/llfx/percolator/percolator-v2.llfx",Path(work)/"model",True)
    def render(size=8, hz=110, amp=1200000, **changes):
        settings=dict(drive=70,cut=0,bias=50,clip=0,tone=75,volume=60,dry=0,roll=0)
        settings.update(changes)
        knobs=(ct.c_uint8*16)(*settings.values())
        state=State()
        output=[]
        peak=0
        for t in range(0,8192,size):
            mono=[round(amp*math.sin(2*math.pi*hz*i/48000)) for i in range(t,t+size)]
            stereo=[v for x in mono for v in (x,x//2)]
            process.instructions.value=0
            y=call(process,state,knobs,stereo)
            if settings['volume']==0 and settings['dry']==100: assert y==stereo
            peak=max(peak,process.instructions.value)
            output+=y[::2]
        return output,peak
    levels=[]
    for clip in range(4):
        a,cost=render(clip=clip)
        assert a==render(size=16,clip=clip)[0]
        levels.append(max(a[4096:])-min(a[4096:]))
        print("clip",clip,"peak instructions/DMA8",cost)
    assert levels==sorted(set(levels))
    render(volume=0,dry=100)
    assert not any(render(drive=0)[0])
    def rms(**settings):
        y=render(**settings)[0][4096:]
        return math.sqrt(sum(x*x for x in y)/len(y))
    render(volume=0,dry=100,roll=100)
    assert render(roll=75)[0]==render(size=16,roll=75)[0]
    assert rms(hz=6000,amp=1000,roll=100)<.25*rms(hz=6000,amp=1000,roll=0)
    assert rms(cut=100,hz=40,amp=10000)<.2*rms(hz=40,amp=10000)
    assert rms(tone=100,hz=6000)>3*rms(tone=0,hz=6000)
    assert rms(clip=3,amp=1000000)<7*rms(clip=3,amp=100000)
    assert render(bias=0)[0]==render(bias=50)[0]==render(bias=100)[0]
