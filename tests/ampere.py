"""AMPERE packaged PI32 entry: interdependent controls, polarity and summing."""
import ctypes as ct
import math
from pathlib import Path
import sys
import tempfile
from latency_modules import module, call

with tempfile.TemporaryDirectory() as work:
    process, State = module(sys.argv[1] if len(sys.argv) > 1 else "archive/llfx/ampere/ampere-v3.llfx", Path(work)/"model", True)
    def render(size=8, hz=440, amp=1500000, gain=60, bass=50, tone=50, volume=70, dry=0, bias=50, roll=0):
        knobs=(ct.c_uint8*16)(gain,bass,tone,volume,dry,bias,roll)
        state=State()
        src=[]; out=[]; peak=0
        for at in range(0,8192,size):
            mono=[round(amp*math.sin(2*math.pi*hz*i/48000)) for i in range(at,at+size)]
            block=[v for x in mono for v in (x,x//2)]
            process.instructions.value=0
            out.extend(call(process,state,knobs,block))
            peak=max(peak,process.instructions.value)
            src.extend(block)
        return src,out,peak
    src,wet,peak=render()
    half_ratios=[]
    for bias in (0,50,100):
        wave=render(hz=220,amp=750000,bias=bias)[1]
        assert wave==render(16,hz=220,amp=750000,bias=bias)[1]
        settled=wave[-4096::2]
        half_ratios.append(max(settled)/abs(min(settled)))
    assert min(half_ratios[0],half_ratios[2]) < half_ratios[1] < max(half_ratios[0],half_ratios[2])
    assert max(half_ratios)/min(half_ratios)>1.2
    assert render(volume=0,dry=100)[1]==src
    mix=render(dry=100)[1]
    assert max(abs(m-w-x) for m,w,x in zip(mix,wet,src))<=2
    src,small,_=render(amp=1000,hz=1000)
    assert sum(x*y for x,y in zip(src[4096:],small[4096:]))>0
    assert max(render(amp=8388607,dry=100,volume=100)[1])>8388607
    def level(**p):
        y=render(**p)[1][8192::2]
        return math.sqrt(sum(x*x for x in y)/len(y))
    assert level(hz=6000,amp=1000,roll=100)<.25*level(hz=6000,amp=1000,roll=0)
    assert render(roll=75)[1]==render(16,roll=75)[1]
    assert render(volume=0,dry=100,roll=100)[1]==render()[0]
    def bass_ratio(gain):
        return level(amp=10000,hz=100,bass=100,gain=gain)/level(amp=10000,hz=100,bass=0,gain=gain)
    a,b=bass_ratio(0),bass_ratio(100)
    assert min(a,b)>1 and abs(a-b)>.1,(a,b)
    assert level(tone=100,hz=4000)>level(tone=0,hz=4000)
    print("DMA8 peak instructions",peak,"bass ratios at gain endpoints",a,b)
    # C8 starts at its quiescent DC offset (represented as zero excursion).
    # A strong AC burst rectifies at T1, then the coupling charge relaxes.
    state=State()
    knobs=(ct.c_uint8*16)(90,80,50,70,0,50)
    for at in range(0,4800,8):
        signal=[round(5e6*math.sin(2*math.pi*400*i/48000)) for i in range(at,at+8)]
        call(process,state,knobs,[v for x in signal for v in (x,x)])
    charge=abs(ct.c_float.from_buffer(state,12).value)
    for _ in range(3000):
        call(process,state,knobs,[0]*16)
    assert charge>.001 and abs(ct.c_float.from_buffer(state,12).value)<charge*.05
