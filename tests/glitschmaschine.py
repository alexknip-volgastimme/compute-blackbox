"""Exercise the LLFX entry, including native press counters and both DMA sizes."""
import ctypes as ct
from fractions import Fraction
import json
import math
import os
from pathlib import Path
import random
import struct
import tempfile
import subprocess

from latency_modules import call as render
from pi32_model import translate

src = Path("modules/pedal-effects/glitschmaschine")
spec = json.loads((src / "module.json").read_text())
size = spec["state_bytes"]
State = ct.c_uint8 * size
Params = ct.c_uint8 * 44
mode, latch, sync, grain, frame, randomize, shape, density, degrade, destroy, chaos, mute, mix, volume, clicks = range(15)
down, up = 20, 19


def params():
    p = Params(*(x["default"] for x in spec["parameters"]))
    p[17] = 120
    p[frame]=16  # quarter-reference grain ratios
    return p


def snapshot(p):
    div=p[sync]
    period=0
    if div:
        kind, exponent=divmod(div-1,6)
        period=11520000/p[17]/2**exponent*(1,2/3,1.5)[kind]
    struct.pack_into("<ff",p,24,period,48000/period if period else 0)


def call(proc,s,p,pcm):
    snapshot(p)
    return render(proc,s,p,pcm)


def feed(proc, s, p, pcm, block=16):
    out = []
    for at in range(0, len(pcm), 2*block):
        out.extend(call(proc, s, p, pcm[at:at+2*block]))
    return out


def switches(proc):
    p, s = params(), State()
    p[latch], p[grain] = 1, 0
    data = [v for i in range(16) for v in (i*256, i*-512)]
    assert call(proc,s,p,data) == data
    p[18], p[down] = 2, 1
    assert call(proc,s,p,data) == data
    p[18], p[up] = 1, 255
    assert call(proc,s,p,[7,-31]*16) == (data[-12:]*3)[:32]
    p[18] = 0
    assert call(proc,s,p,data) == data
    p[mode], p[mute], p[mix] = 1, 1, 0
    assert call(proc,s,p,data) == data
    p[up] = 0  # wrapped press counter
    assert call(proc,s,p,data) == [0]*32
    p[21] += 1  # TAP MODE cancels even a latched voice
    assert call(proc,s,p,data) == data


def sound(proc):
    p, s = params(), State()
    p[latch], p[grain], p[destroy] = 1, 0, 70
    input_pair = [1048576,-2097152]
    call(proc,s,p,input_pair*16)
    p[18], p[up] = 1, 1
    repeats = feed(proc,s,p,[0]*96)
    assert repeats[:12] == input_pair*6
    assert all(0 <= repeats[i+12] < repeats[i] for i in range(0,72,2))
    p[18], p[destroy] = 0, 0
    call(proc,s,p,input_pair*16)
    p[18], p[up], p[shape] = 1, 2, 100
    shaped = call(proc,s,p,[0]*32)[::2]
    assert shaped[0] == shaped[5] == shaped[6] == 0
    assert 0 < shaped[1] < shaped[2] and shaped[1] == shaped[4]
    p[18], p[degrade] = 0, 100
    crushed = call(proc,s,p,[5000000,-5000000]*8 + [0,0]*8)
    assert crushed == [4194304,-6291456]*16
    p[mix] = 0
    assert call(proc,s,p,[17,-31]*16) == [17,-31]*16
    p[volume] = 0
    assert call(proc,s,p,[17,-31]*16) == [0]*32


def auto(proc):
    p, s = params(), State()
    # Frame=48, Grain=96. Each overlapping snapshot must contain live input.
    p[grain], p[frame], p[density], p[mute], p[mode] = 6, 0, 100, 1, 1
    words = [v for i in range(500) for v in (i*256,-i*256)]
    out = feed(proc,s,p,words)
    assert out[:96] == words[:96]
    for i in range(48,500):
        at = (i//48)*48 - 96 + i%48
        expected = words[2*at:2*at+2] if at >= 0 else [0,0]
        assert out[2*i:2*i+2] == expected, i
    p[mix] = 0
    assert feed(proc,s,p,words) == words  # Latch Mute is ignored in Auto
    p[density], p[mix] = 0, 100
    assert feed(proc,s,p,words)[96:] == words[96:]


def chaos_and_tempo(proc):
    p, s = params(), State()
    p[latch], p[grain], p[chaos] = 1, 0, 100
    data = [v for i in range(16) for v in (256*(i+1),0)]
    call(proc,s,p,data)
    p[18], p[up] = 1, 1
    stream = feed(proc,s,p,[0,0]*1536)[::2]
    loops = [stream[i:i+6] for i in range(0,len(stream),6)]
    assert [0]*6 in loops  # skip
    assert any(x[0] == x[1] != 0 for x in loops)  # half speed
    steps = {(x[1]-x[0])//256 % 6 for x in loops}
    assert {1,2,5} <= steps  # forward, double, reverse
    assert any(x[0] != data[-12] and x[1]-x[0] == 256 for x in loops)

    p, s = params(), State()
    p[sync], p[grain], p[frame], p[density] = 12, 0, 24, 100
    p[17] = 120  # 1/128 triplet = 500 frames
    feed(proc,s,p,[512,-512]*240)
    p[17] = 240  # 260 old frames remaining become 130 new frames
    out = feed(proc,s,p,[1024,-1024]*144)
    assert out[:260] == [1024,-1024]*130
    assert out[260:] == [512,-512]*14


def compressed_transients(proc):
    # Both short and tiled long divisions retain alternating polarities.
    for sync_value, index, length in ((0,20,12288), (3,21,72000)):
        p, s = params(), State()
        p[latch], p[sync], p[grain] = 1, sync_value, index
        data = [1048576,-1048576,-1048576,1048576]
        feed(proc,s,p,data*((length+8)//2))
        p[18],p[up]=1, 1
        out = feed(proc,s,p,[0,0]*(length+16))
        for i in range(0,len(out),4):
            assert out[i] > 900000 and out[i+1] < -900000
            assert out[i+2] < -900000 and out[i+3] > 900000


def output_level(proc):
    p, s = params(), State()
    p[density] = p[mix] = 0
    for value in (0, 25, 87, 99, 100, *range(101,113)):
        p[volume] = value
        gain = value/100 if value<=100 else 10**((value-100)/20)
        pcm = [400000,-320000,-8388608,8388607]*4
        expected = [max(-(8<<23),min((8<<23)-1,int(x*gain))) for x in pcm]
        assert max(abs(a-b) for a,b in zip(call(proc,s,p,pcm),expected)) <= 1


def clean_timing(proc,dsp):
    # Source tones differ by channel. Compare the same captured input under
    # different clock and Random settings, including their common suffix.
    data = [int(2000000*math.sin(2*math.pi*f*i/48000))
            for i in range(144000) for f in (440,731)]
    p, pre = params(), State()
    p[latch] = 1
    feed(proc,pre,p,data)
    def take(clock, choice, amount, crush=0):
        s = State.from_buffer_copy(pre)
        p[sync],p[grain],p[randomize],p[degrade] = clock,choice,amount,crush
        p[18],p[up]=1,1
        first = call(proc,s,p,[0]*16)
        n = dsp.current_length(s)
        return first + feed(proc,s,p,[0,0]*(n-8))
    def snr(x,y):
        return 10*math.log10(sum(v*v for v in x)/max(1,sum((a-b)**2 for a,b in zip(x,y))))
    ms = take(0,14,0)
    bpm = take(3,14,0)
    assert bpm[-len(ms):] == ms
    assert len(bpm) == 32000
    for ch in (0,1):
        assert snr(data[-len(bpm):][ch::2],bpm[ch::2]) > 36
    long = take(3,23,0)
    tile = long[:72000]  # 3 seconds = four 750 ms tiles
    assert len(long)==288000 and long==tile*4 and tile[-len(bpm):]==bpm
    for ch in (0,1):
        assert snr(data[-len(tile):][ch::2],tile[ch::2]) > 36

    # A larger allowed random range used to select a different audio codec
    # even on an unchanged roll. Also compare a successful roll to a fixed
    # selection of its actual length, with the bitcrusher on and off.
    assert take(0,19,1) == take(0,19,0)
    for crush in (0,63):
        rolled = take(3,14,25,crush)
        n = len(rolled)//2
        chosen = next(i for i in range(24) if round(dsp.duration(i,120,0))==n)
        assert chosen != 14 and rolled == take(3,chosen,0,crush)

    # Changing Random must not consume the Bernoulli draws for Auto Density.
    snapshots = []
    for amount in (0,100):
        s,p = State(),params()
        p[frame],p[grain],p[randomize],p[density] = 0,0,amount,47
        gates = []
        for i in range(150):
            feed(proc,s,p,[0,0]*48)
            gates.append(dsp.is_active(s))
        snapshots.append(gates)
    assert snapshots[0] == snapshots[1] and set(snapshots[0]) == {0,1}


def native_comparison(proc, host):
    p, actual, split, reference = params(), State(), State(), State()
    rng = random.Random(48)
    for i in range(2800):
        if i % 43 == 0:
            for j, field in enumerate(spec["parameters"]):
                p[j] = rng.randint(field["min"],field["max"])
            p[17] = rng.randint(30,250)
            p[18] = rng.randrange(4)
            p[up] += p[18] & 1
            p[down] += p[18] >> 1
        words = [rng.randint(-8388608,8388607) for _ in range(32)]
        a = call(proc,actual,p,words)
        assert a == call(host,reference,p,words), i
        assert a == feed(proc,split,p,words,8), i
        assert all(-(8<<23) <= x < (8<<23) for x in a)
    assert bytes(actual) == bytes(split) == bytes(reference)


def timing(dsp):
    notes = sorted((Fraction(k,d), f"1/{d}{suffix}") for d in [1,2,4,8,16,32,64,128]
                   for k,suffix in [(1,""), (Fraction(2,3),"T"), (Fraction(3,2),"D")])
    for i, (fraction,name) in enumerate(notes):
        for j in (grain,frame):
            field = spec["parameters"][j]
            ms, label = field["choices"][i], field["sync_choices"][i]
            assert label == name and dsp.duration(i,0,j==frame) == float(ms)*48
        for bpm in (30,73,120,173,250):
            for is_frame in (0,1):
                assert abs(dsp.duration(i,bpm,is_frame) - 48000*240*float(fraction)/bpm) < .04
    for i, index in enumerate([0,1,2,3,4,6], 24):
        field = spec["parameters"][frame]
        assert float(field["choices"][i])*48 == dsp.duration(index,0,1)
        assert field["sync_choices"][i] == ("GRID/4" if i in (24,25,27) else "GRID/2")
    # Check the actual repeat scheduler, with Random using only named divisions.
    p, s = params(), State()
    p[grain], p[randomize], p[sync], p[latch], p[17] = 11, 100, 3, 1, 173
    snapshot(p)
    choices = {int(n*48000*240/173+d) for n,_ in notes for d in (0,1)}
    lengths = {dsp.advance(s,p) for _ in range(1000)}
    assert lengths <= choices and len(lengths) >= 22
    p[grain], p[randomize] = 0, 0
    s = State()
    total = sum(dsp.advance(s,p) for _ in range(8192))
    assert abs(total - 8192*48000*240*float(notes[0][0])/173) < 2


def long_capture(proc):
    # Oldest allowable BPM capture. Two distinct plateaus must survive a full
    # ring wrap while entirely different live input is being recorded.
    p, s = params(), State()
    p[latch], p[sync], p[grain], p[17] = 1, 3, 23, 30
    snapshot(p)
    block = (ct.c_int32 * 32)()
    def run(n, l, r, held=False):
        for _ in range(n//16):
            block[::2] = [l]*16
            block[1::2] = [r]*16
            proc(s,p,block,16)
            if held:
                yield block[0],block[1]
    for _ in run(48000,7000000,7000000): pass  # outside the capture
    for _ in run(18000,1500000,-2500000): pass
    for _ in run(18000,-4500000,5500000): pass
    p[18],p[up]=1, 1
    for i,(l,r) in enumerate(run(576000*2,0,0,True)):
        if i % 2250 < 1125: assert l > 1400000 and r < -2300000
        else: assert l < -4200000 and r > 5100000


def splice_switch(proc):
    # Discontinuous stereo ramp at capture, repeat, and release. Monitor the
    # actual first sample at each splice and the signal after the 1 ms ramp.
    for setting in (0,1):
        p,s=params(),State()
        p[latch],p[grain],p[clicks] = 1,10,setting  # 384 frames
        ramp=[v for i in range(384) for v in (i*2048,-i*2048)]
        feed(proc,s,p,ramp,8)
        p[18],p[up]=1,1
        out=feed(proc,s,p,[0,0]*768,8)
        for offset in (0,768):
            expected=ramp[-2:] if setting else ramp[:2]
            assert out[offset:offset+2]==expected
            assert out[offset+96:offset+128]==ramp[96:128]
        p[18]=0
        live=[-1900000,1200000]*64
        released=feed(proc,s,p,live,8)
        assert released[:2]==(out[-2:] if setting else live[:2])
        assert released[96:]==live[96:]
    # Latch Mute still cuts Dry immediately with the smoother enabled.
    p,s=params(),State()
    p[latch],p[mode],p[mix],p[mute],p[clicks]=1,1,0,1,1
    assert call(proc,s,p,live[:16])==live[:16]
    p[up]=1
    assert call(proc,s,p,live[:16])==[0]*16
    p[up]=2
    assert call(proc,s,p,live[:16])==live[:16]


if __name__ == "__main__":
    package = Path("build/modules/pedal-effects/glitschmaschine.llfx").read_bytes()
    assert package == Path("web/modules/pedal-effects-v1/glitschmaschine.llfx").read_bytes()
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        wrapper = work/"reference.c"
        wrapper.write_text('#include "glitschmaschine.c"\n'
                           'unsigned current_length(Machine *s){return s->length;}\n'
                           'unsigned is_active(Machine *s){return s->active;}\n'
                           'float duration(unsigned i,unsigned bpm,unsigned f){return bpm ? 15000.f*grain_ticks(i)/bpm : (float)free_period(i,f);}\n'
                           'unsigned advance(Machine *s,const uint8_t *p){repeat(s,p,grid_frames(p));return s->length;}\n')
        subprocess.run([os.environ.get("CC","cc"), "-std=c11", "-O2", "-shared", "-fPIC",
                        "-ffp-contract=off", "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1", "-Isdk/llfx",
                        "-I",src,wrapper,"-o",work/"host.so"],check=True)
        dsp = ct.CDLL(str(work/"host.so"))
        dsp.duration.restype = ct.c_float
        code_size = int.from_bytes(package[28:30],"little")
        text = (68+24*package[32]+int.from_bytes(package[64:68],"little")+15)&~15
        native = translate(package[text:text+code_size], int.from_bytes(package[30:32],"little"),
                           work,size,44).process
        assert size <= 64*1024
        timing(dsp)
        for proc in (native,dsp.llfx_process):
            switches(proc)
            splice_switch(proc)
            sound(proc)
            output_level(proc)
            clean_timing(proc,dsp)
            auto(proc)
            chaos_and_tempo(proc)
            compressed_transients(proc)
        native_comparison(native,dsp.llfx_process)
        long_capture(dsp.llfx_process)
    print("PASS GLITSCHMASCHINE timing, freeze, switches, wet processing, Auto, DMA8/16 and native PCM/state")
