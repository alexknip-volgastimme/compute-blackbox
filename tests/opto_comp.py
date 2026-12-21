"""OPTO COMP: native DSP and packaged PI32 regression."""
import ctypes as ct
import math
import random
import subprocess
import sys
import tempfile
from pathlib import Path
from latency_modules import Params, call, module

FS=8388608
def settings(c=35,a=59,r=41,v=0,mix=0):
    return Params(c,a,r,v+18,mix)

with tempfile.TemporaryDirectory() as work:
    root=Path(work)
    if len(sys.argv)>1:
        process, State=module(sys.argv[1],root/"model",count_instructions=True)
    else:
        lib=root/"opto.so"
        subprocess.run(["cc","-shared","-fPIC","-O2","-Wall","-Wextra","-Werror",
                        "-DLLFX_SAMPLE_RATE=48000","-DLLFX_HEADROOM=1","-Isdk/llfx",
                        "modules/pedal-effects/opto-comp.c","-o",str(lib)],check=True)
        model=ct.CDLL(str(lib))
        process=model.llfx_process
        process.argtypes=[ct.c_void_p,ct.c_void_p,ct.POINTER(ct.c_int32),ct.c_uint]
        State=ct.c_uint8*64

    def render(src,p,block=16,state=None):
        state=State() if state is None else state
        out=[]
        for i in range(0,len(src),2*block):
            out.extend(call(process,state,p,src[i:i+2*block]))
        return out

    def sine(level,seconds=.5,hz=750):
        return [v for i in range(round(48000*seconds)) for v in
                (int(FS*10**(level/20)*math.sin(2*math.pi*hz*i/48000)),)*2]
    def rms(x):
        return math.sqrt(sum(v*v for v in x)/len(x))
    def gain(src,out):
        return 20*math.log10(rms(out[-12000:])/rms(src[-12000:]))

    rng=random.Random(23)
    wide=[rng.randrange(-8*FS,8*FS) for _ in range(2048)]
    assert render(wide,settings(0))==wide
    assert render([0]*2048,settings(100,0,0,12))==[0]*2048
    # TOMMY-style additive dry gain, independent of wet volume.
    stereo_probe=[v for i,x in enumerate(sine(-24,.04)[::2]) for v in (x,i-x//2)]
    for volume in (-18,0,12):
        wet=render(stereo_probe,settings(75,v=volume))
        for mix in (50,100,200):
            out=render(stereo_probe,settings(75,v=volume,mix=mix))
            assert all(abs(y-w-x*mix*.01)<=2 for x,w,y in zip(stereo_probe,wet,out))
    # At zero dry restore the exact wet path after a smooth live edit.
    def mix_edit(block):
        st=State()
        src=[100000,-200000]*4096
        render(src,settings(0),block,st)
        up=render(src,settings(0,mix=200),block,st)
        down=render(src,settings(0),block,st)
        assert 100000<up[0]<102000 and up[-2]==300000
        assert 298000<down[0]<300000 and down[-2:]==src[-2:]
        return up,down
    assert mix_edit(8)==mix_edit(16)==mix_edit(32)
    for level in (-48,-24,-12,-6):
        src=sine(level)
        out=render(src,settings(100,0,25))
        print("peak input",level,"gain",round(gain(src,out),2))
    # Compare steady reduction relative to the automatic makeup, measured
    # below the new knee. Wait for the slow optical cell to charge.
    def hinge_db(over):
        if over<=-3:return 0
        if over>=3:return over
        return (over+3)**2/12
    def reduction_db(over):
        return .5*hinge_db(over)+.25*hinge_db(over-12)
    quiet=sine(-66); loud=sine(-12,2.5)
    makeups=[]; reductions=[]
    for c,threshold in ((0,0),(25,-24),(50,-32),(75,-40),(100,-48)):
        p=settings(c,0,25)
        makeup=gain(quiet,render(quiet,p))
        reduction=makeup-gain(loud,render(loud,p))
        expected_mk=.75*reduction_db(-18-threshold)
        expected_gr=reduction_db(-12-threshold)
        assert abs(makeup-expected_mk)<.4,(c,makeup,expected_mk)
        assert abs(reduction-expected_gr)<.8,(c,reduction,expected_gr)
        makeups.append(round(makeup,2)); reductions.append(round(reduction,2))
    assert reductions==sorted(reductions) and reductions[-1]>23
    print("COMP 0/25/50/75/100 makeup dB",makeups,"actual gain reduction dB",reductions,flush=True)
    # Synthetic lower-output pickup level (not a hardware calibration).
    single=sine(-30,2.5)
    for c,threshold in ((50,-32),(75,-40),(100,-48)):
        p=settings(c,0,25)
        reduction=gain(quiet,render(quiet,p))-gain(single,render(single,p))
        expected=reduction_db(-30-threshold)
        assert abs(reduction-expected)<.8,(c,reduction,expected)
        print("COMP",c,"-30 dBFS peak gain reduction",round(reduction,2),flush=True)
    low=sine(-12,3); high=sine(-6,3)
    gl=gain(low,render(low,settings(100,0,25)))
    gh=gain(high,render(high,settings(100,0,25)))
    assert abs((gh-gl)+4.5)<.5, (gl,gh)
    # The low-level portion approaches 2:1 rather than 4:1.
    lo=sine(-44,3); hi=sine(-39,3)
    g1=gain(lo,render(lo,settings(100,0,25)))
    g2=gain(hi,render(hi,settings(100,0,25)))
    assert -3.2 < g2-g1 < -2.0, (g1,g2)
    print('Progressive ratio, low and high signal gain changes:',g2-g1,gh-gl)
    note=sine(-6,.25,750)
    fast=render(note,settings(75,0,25))
    slow=render(note,settings(75,100,25))
    assert rms(slow[960:1920])>rms(fast[960:1920])*1.15
    stereo=[v for x in note[::2] for v in (x,-x)]
    anti=render(stereo,settings(75,0,25))
    assert all(l==-r for l,r in zip(anti[::2],anti[1::2]))
    assert anti[::2]==render(note,settings(75,0,25))[::2]
    bass=sine(-8,.25,30.87)
    for p in (settings(),settings(100,0,0),settings(100,100,100,12)):
        assert render(bass,p,8)==render(bass,p,16)==render(bass,p,32)
    # Live edits, including return to exact unity, are independent of DMA.
    def edited(block):
        st=State()
        return sum([render(wide,settings(c,a,r,v),block,st)
                    for c,a,r,v in [(35,59,41,0),(100,0,0,12),(0,100,100,0)]],[])
    assert edited(8)==edited(16)==edited(32)
    st=State()
    render(note,settings(100,0,0),state=st)
    render([0]*48000,settings(0),state=st)
    assert render(wide,settings(0),state=st)==wide
    # Short vs long excitation: the same initial reduction releases more
    # slowly after the long event. Measure a quiet probe below the knee.
    probe=sine(-60,.8)
    def recover(duration):
        st=State()
        render(sine(-3,duration),settings(100,0,0),state=st)
        return render(probe,settings(100,0,0),state=st)
    short,long=recover(.05),recover(1.5)
    assert rms(long[-4800:]) < rms(short[-4800:])*.85
    print('Optical memory gain difference after 0.8 s:',20*math.log10(rms(long[-4800:])/rms(short[-4800:])))
    # On a sustained low B, check gain modulation rather than audio peaks.
    bass=sine(-8,3,30.87)
    out=render(bass,settings(100,0,0))
    ratios=[y/x for x,y in zip(bass[-48000:],out[-48000:]) if abs(x)>FS*.1]
    ripple=20*math.log10(max(ratios)/min(ratios))
    assert ripple<1.5, ripple
    print('Low B gain modulation (dB p-p):',ripple)
    if hasattr(process,"instructions"):
        st=State()
        p=settings(100,0,0,12)
        counts=[]
        for i in range(0,len(note),16):
            process.instructions.value=0
            call(process,st,p,note[i:i+16])
            counts.append(process.instructions.value)
        print("DMA8 PI32 instructions max / steady",max(counts),max(counts[1:]))
    print("OPTO COMP unity/headroom, progressive ratio, attack, dual recovery, stereo, DMA8/16/32 and MIX live edits passed")
