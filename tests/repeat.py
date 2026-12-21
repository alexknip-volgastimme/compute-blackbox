"""REPEAT gesture, timing, pitch, gain, filter and native/host regression."""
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
import zlib
from latency_modules import call
from pi32_model import translate

src=Path("modules/pedal-effects")
spec=json.loads((src/"repeat.json").read_text())
package=Path(sys.argv[1] if len(sys.argv)>1 else "build/modules/pedal-effects/repeat.llfx").read_bytes()
size=spec["state_bytes"]
State=ct.c_uint8*size
Params=ct.c_uint8*44
fields={}
bit=0
for i,f in enumerate(spec["parameters"]):
    fields[f["name"]]=(bit,f["bits"],f["max"])
    d=68+24*i
    assert package[d+20]==bit and package[d+21]==f["bits"]
    bit+=f["bits"]
assert bit+9<=128 and package[32]==len(fields)+2 and package[33]==3
assert package[:4]==b"LLFX" and struct.unpack_from("<I",package,12)[0]==int(spec["id"],16)
assert struct.unpack_from("<I",package,len(package)-4)[0]==zlib.crc32(package[:-4])
assert struct.unpack_from("<H",package,36)[0]==0

def setp(p,name,value):
    bit,bits,hi=fields[name]
    assert 0<=value<=hi
    for i in range(bits):
        b=bit+i
        p[b//8]=(p[b//8]&~(1<<(b%8)))|(((value>>i)&1)<<(b%8))

def params(**kwargs):
    p=Params()
    for f in spec["parameters"]:setp(p,f["name"],f["default"])
    p[17]=120
    for k,v in kwargs.items():setp(p,k.replace("_"," "),v)
    return p

def feed(proc,s,p,pcm,block=8):
    result=[]
    for i in range(0,len(pcm),block*2):
        result.extend(call(proc,s,p,pcm[i:i+2*block]))
    return result

def const(proc,s,p,n,value=0,block=8):
    return feed(proc,s,p,[value,-value]*n,block)

def press(p):
    p[18]=1;p[19]=(p[19]+1)&255

def release(p):p[18]=0

def signal(n,f=440):
    return [v for i in range(n) for v in (int(1000000*math.sin(2*math.pi*f*i/48000)),int(500000*math.cos(2*math.pi*f*i/48000)))]

def rms(x):return math.sqrt(sum(v*v for v in x)/len(x))

def crossings(x):return sum(a<0<=b for a,b in zip(x,x[1:]))

def gestures(proc,block):
    p=params(SYNC=1,GRID_TIME=4)
    s=State()
    rnd=random.Random(44)
    dry=[rnd.randrange(-67000000,67000000) for _ in range(256)]
    setp(p,"VOLUME",24)
    assert feed(proc,s,p,dry,block)==dry
    pre=signal(2048)
    feed(proc,s,p,pre,block)
    press(p)
    out=const(proc,s,p,2048,block=block)
    assert rms(out[96:])>1000000 # +12 dB on captured signal
    release(p)
    live=const(proc,s,p,128,1000000,block)
    assert live[-128:]==[1000000,-1000000]*64
    setp(p,"TRIGGER",1)
    const(proc,s,p,1024,300000,block)
    press(p)
    const(proc,s,p,64,block=block); release(p)
    out=const(proc,s,p,1024,block=block)
    assert rms(out)>100000
    press(p)
    const(proc,s,p,64,block=block); release(p)
    assert const(proc,s,p,64,block=block)==[0]*128
    # Cancel clears latch; repeated capture resets decay.
    const(proc,s,p,1024,500000,block); press(p)
    const(proc,s,p,64,block=block);release(p)
    p[21]+=1
    assert const(proc,s,p,128,block=block)[-128:]==[0]*128

def repeats(proc,block):
    p=params(SYNC=1,GRID_TIME=5)
    s=State()
    n=1440 # 30 ms, in near PCM ring
    x=signal(n,400)
    feed(proc,s,p,x,block);press(p)
    y=const(proc,s,p,n*4,block=block)[::2]
    assert rms(y[64:n])>500000
    assert y[n+64:2*n]==y[2*n+64:3*n] # stable zero pitch/decay/grid
    assert abs(y[n]-y[n-1])<10 # splice starts at previous wet
    release(p);const(proc,s,p,64,block=block)
    # Pitch decay is bipolar and does not change spacing of grid boundaries.
    for decay in (0,100,200):
        p=params(SYNC=1,GRID_TIME=5,PITCH_DECAY=decay)
        s=State();feed(proc,s,p,x,block);press(p)
        out=const(proc,s,p,n*5,block=block)[::2]
        counts=[crossings(out[i*n+64:(i+1)*n]) for i in range(5)]
        if decay==0:assert counts[-1]<counts[0],counts
        elif decay==200:assert counts[-1]>counts[0],counts
        else:assert max(counts)-min(counts)<=1,counts
    p=params(SYNC=1,GRID_TIME=5,DECAY=50)
    s=State();feed(proc,s,p,x,block);press(p)
    out=const(proc,s,p,n*4,block=block)[::2]
    levels=[rms(out[i*n+64:(i+1)*n]) for i in range(4)]
    assert all(.48<b/a<.52 for a,b in zip(levels,levels[1:])),levels

def automatic(proc,block):
    p=params(SYNC=1,GRID_TIME=4,INTERVAL_T=0,GATE_T=0,TRIGGER=2)
    s=State()
    setp(p,"CHANCE",0)
    x=signal(8192)
    assert feed(proc,s,p,x,block)==x
    setp(p,"CHANCE",100)
    out=const(proc,s,p,15000,1000000,block)[::2]
    # At unity the constant input is unchanged except when replaying the
    # previous 20ms of changing input. Force fresh alternating signal instead.
    setp(p,"VOLUME",18)
    out=const(proc,s,p,18000,1000000,block)[::2]
    assert max(out)>1900000 and min(out)==1000000
    assert sum(v>1900000 for v in out) in range(3000,4000)
    # No auto repeats for Chance=0 after an existing gate has closed.
    setp(p,"CHANCE",0)
    assert const(proc,s,p,7000,1000000,block)[-1024:]==[1000000,-1000000]*512

def filter_test(proc,block):
    levels=[]
    for freq in (100,1000,5000):
        p=params(SYNC=1,GRID_TIME=5,FILTER=1,WIDTH=0)
        s=State();feed(proc,s,p,signal(1440,freq),block);press(p)
        out=const(proc,s,p,7200,block=block)[::2]
        levels.append(rms(out[-1200:]))
    assert levels[1]>levels[0]*3 and levels[1]>levels[2]*2,levels

def variation_steps(proc,block,choice_offset):
    # At capture each selected index must be within exactly +/- depth,
    # clipped rather than wrapped at the endpoints. Cover straight BPM,
    # triplets and milliseconds with both host and compiled native DSP.
    for sync,trip,grid_name,top in ((0,0,"GRID BPM",7),(0,1,"GRID TRIP",15),(1,0,"GRID TIME",18)):
        for base,depth in ((top//2,0),(top//2,1),(top//2,2),(0,1),(top,2),(top//2,15)):
            p=params(SYNC=sync,TRIPLETS=trip)
            setp(p,grid_name,base)
            setp(p,"VARIATION",depth)
            setp(p,"VAR TIME" if sync else "VAR BPM",1)
            s=State()
            const(proc,s,p,block,block=block)
            choices=set()
            for _ in range(160 if depth==15 else 48):
                press(p);const(proc,s,p,block,block=block)
                choices.add(struct.unpack_from("<I",s,choice_offset)[0])
                release(p);const(proc,s,p,block,block=block)
            expected=set(range(max(0,base-depth),min(top,base+depth)+1))
            assert choices==expected,(grid_name,base,depth,choices,expected)

def host_config(lib):
    # Direct control contract: selected grid, random divisions, rolling
    # snapshot and count are checked with a host wrapper over the same C.
    lib.grid_length.argtypes=[ct.c_void_p];lib.grid_length.restype=ct.c_uint
    lib.choice.argtypes=[ct.c_void_p];lib.choice.restype=ct.c_uint
    lib.state_size.restype=ct.c_uint
    assert lib.state_size()<=size
    print("DSP state bytes",lib.state_size(),flush=True)
    proc=lib.llfx_process
    for trip,expected in [(0,6000),(1,6000)]:
        p=params(TRIPLETS=trip)
        s=State();const(proc,s,p,8192,600000);press(p)
        const(proc,s,p,8)
        assert lib.grid_length(s)==expected
    p=params(TRIPLETS=1,GRID_TRIP=8)
    s=State();const(proc,s,p,8192,600000);press(p);const(proc,s,p,8)
    assert lib.grid_length(s)==4000
    p=params(SYNC=1,GRID_TIME=0,VARIATION=15)
    s=State();const(proc,s,p,8192,600000);press(p)
    choices=set()
    for _ in range(500):
        const(proc,s,p,1024)
        choices.add(lib.choice(s))
    assert len(choices)>5,choices
    # Capture mode holds the same random grid until the next press.
    release(p);const(proc,s,p,64)
    setp(p,"VAR TIME",1)
    press(p);const(proc,s,p,8);chosen=lib.choice(s)
    const(proc,s,p,192000)
    assert lib.choice(s)==chosen
    # Longest-time grid continues without buffer growth or writes out of state.
    release(p);const(proc,s,p,64);setp(p,"GRID TIME",18);setp(p,"VARIATION",0)
    press(p);const(proc,s,p,8)
    assert lib.grid_length(s)==96000
    const(proc,s,p,200000,1234567)

with tempfile.TemporaryDirectory() as d:
    work=Path(d)
    wrapper=work/"host.c"
    wrapper.write_text('#include "repeat.c"\nunsigned grid_length(Repeat*s){return s->length;}\nunsigned choice(Repeat*s){return s->chosen;}\nunsigned state_size(void){return sizeof(Repeat);}\nunsigned choice_offset(void){return __builtin_offsetof(Repeat,chosen);}\n')
    subprocess.run([os.environ.get("CC","cc"),"-std=c11","-O2","-shared","-fPIC","-ffp-contract=off","-DLLFX_SAMPLE_RATE=48000","-DLLFX_HEADROOM=1","-Isdk/llfx","-I",src,wrapper,"-o",work/"host.so"],check=True)
    lib=ct.CDLL(str(work/"host.so"))
    host=lib.llfx_process
    for block in (8,16):
        for check in (gestures,repeats,automatic,filter_test):check(host,block)
    host_config(lib)
    lib.choice_offset.restype=ct.c_uint
    choice_offset=lib.choice_offset()
    for block in (8,16):variation_steps(host,block,choice_offset)
    print("PASS host Variation exact neighbor sets, all grid types",flush=True)
    print("PASS host gestures, bipolar pitch decay, envelope, auto, filter, variation, BPM/TIME, long capture",flush=True)
    offset=(68+24*package[32]+int.from_bytes(package[64:68],"little")+15)&~15
    code=int.from_bytes(package[28:30],"little")
    native=translate(package[offset:offset+code],int.from_bytes(package[30:32],"little"),work,size,44,count_instructions=True)
    proc=native.process
    for block in (8,16):
        for check in (gestures,repeats,automatic,filter_test):check(proc,block)
    for block in (8,16):variation_steps(proc,block,choice_offset)
    print("PASS native DMA8/16 gestures, pitch/decay, filter, auto and Variation exact neighbor sets",flush=True)
    p=params(SYNC=1,GRID_TIME=9,VARIATION=15,FILTER=1,PITCH_DECAY=200)
    s1,s2=State(),State()
    counts=ct.c_uint.in_dll(native,"instruction_count")
    peak=0;err=0
    rnd=random.Random(25)
    for k in range(2400):
        if k in (700,1300,2000):press(p)
        if k in (1000,1700,2200):release(p)
        x=[rnd.randrange(-1000000,1000000) for _ in range(16)]
        a=call(host,s1,p,x);before=counts.value;b=call(proc,s2,p,x)
        peak=max(peak,(counts.value-before)&0xffffffff)
        err=max(err,max(abs(u-v) for u,v in zip(a,b)))
    assert err<256,err
    print(f"PASS native vs host: max sample error {err}, peak modeled instructions/DMA8 {peak}; actual IRQ/deadline requires COMPUMULATOR or board",flush=True)
