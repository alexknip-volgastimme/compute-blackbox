"""SPEKTRALMASCHINE alpha host and native instruction model smoke tests."""
import ctypes as C
import math, subprocess, tempfile, sys, struct, zlib
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"modules/pedal-effects/spektralmaschine.c"
FS=8388608
B=128
STATE=21456
def run(fn, rate=42, mode=1, silence=False, count=None):
    state=C.create_string_buffer(STATE)
    p=(C.c_uint8*44)()
    p[:16]=[mode,950&255,950>>8,8000&255,8000>>8,80,rate,100,72,53,61,0,0,32,1,0]
    peak=stereo=tail=worst=0
    for block in range(520):
        p[16]=int(block in (0,450))
        pcm=(C.c_int32*(2*B))()
        if not silence and block<310:
            for i in range(B):
                t=(block*B+i)/48000
                v=int(FS*.09*sum(math.sin(2*math.pi*f*t) for f in (82.407,123.471,164.814,196,329.628)))
                pcm[2*i]=pcm[2*i+1]=v
        if count is not None: count.value=0
        fn(state,p,pcm,B)
        if count is not None: worst=max(worst,count.value)
        assert all(-8*FS<=v<8*FS for v in pcm)
        if block<70 or block>=450 or silence: assert not any(pcm),block
        peak=max(peak,max(map(abs,pcm)))
        stereo=max(stereo,max(abs(pcm[i]-pcm[i+1]) for i in range(0,2*B,2)))
        if 350<=block<450: tail=max(tail,max(map(abs,pcm)))
    if not silence:
        assert peak>1000 and stereo>1000 and tail>1000,(peak,stereo,tail)
    print("rate",rate,"peak",peak,"stereo",stereo,"tail",tail,"peak model instructions/job",worst,flush=True)
def regression(fn, inspect):
    state=C.create_string_buffer(STATE)
    p=(C.c_uint8*44)()
    p[:16]=[1,0,0,200,0,0,42,100,0,53,61,0,0,32,1,1]
    inspect.envelope.restype=C.c_float
    inspect.strongest_frequency.restype=C.c_float
    def blocks(n,hz=0,hold=False):
        p[18]=1 if hold else 0
        maxout=0
        for block in range(n):
            pcm=(C.c_int32*(2*B))()
            if hz:
                for i in range(B):
                    x=int(FS*.15*math.sin(2*math.pi*hz*(block*B+i)/48000))
                    pcm[2*i]=pcm[2*i+1]=x
            fn(state,p,pcm,B)
            maxout=max(maxout,max(map(abs,pcm)))
        return maxout
    # Capture and then fully release; fresh attack must not resurrect old spectrum.
    assert blocks(260,220)>1000
    blocks(300)
    assert inspect.envelope(state)==0 and inspect.voice_count(state)==0
    assert blocks(80,440)==0
    assert blocks(180,440)>1000
    # Momentary hold preserves the pad with silent input; release expires it.
    assert blocks(220,0,True)>1000 and inspect.envelope(state)>.9
    blocks(300)
    assert inspect.envelope(state)==0 and inspect.voice_count(state)==0
    # Long release permits audible old partials to glide to the new spectrum.
    p[3]=0x40;p[4]=0x1f # 8000 ms
    p[11]=0xe8;p[12]=3 # 1000 ms
    blocks(260,220)
    assert 210<inspect.strongest_frequency(state)<230
    blocks(90)
    blocks(200,440)
    mid=inspect.strongest_frequency(state)
    assert 225<mid<435,mid
    blocks(450,440)
    end=inspect.strongest_frequency(state)
    assert 430<end<450,end
    print("PASS: stale-spectrum suppression, momentary hold and independent glide",mid,end,flush=True)

def retrig_width_tail(fn, inspect):
    inspect.strongest_frequency.restype=C.c_float
    inspect.envelope.restype=C.c_float
    state=C.create_string_buffer(STATE)
    p=(C.c_uint8*44)()
    p[:16]=[1,0,0,0x40,0x1f,0,42,100,0,58,61,0,0,32,1,0]
    at=0
    def play(n,hz,amp):
        nonlocal at
        peak=diff=0
        for block in range(n):
            pcm=(C.c_int32*(2*B))()
            for i in range(B):
                x=int(FS*amp*math.sin(2*math.pi*hz*(at+i)/48000))
                pcm[2*i]=pcm[2*i+1]=x
            at+=B
            fn(state,p,pcm,B)
            peak=max(peak,max(map(abs,pcm)))
            diff=max(diff,max(abs(pcm[i]-pcm[i+1]) for i in range(0,2*B,2)))
        return peak,diff
    # Quieter than the old absolute gate. A steady tone must not retrigger.
    assert play(240,220,.0012)[0]>100
    n=inspect.captures(state)
    play(260,220,.0012)
    assert inspect.captures(state)==n,(n,inspect.captures(state))
    # Soft picked note after a short gap, no 500 ms refractory period.
    play(16,0,0)
    play(180,330,.0012)
    assert 320<inspect.strongest_frequency(state)<340,inspect.strongest_frequency(state)
    # New higher-frequency transient on an already sounding note.
    play(200,660,.004)
    assert 650<inspect.strongest_frequency(state)<670,inspect.strongest_frequency(state)
    p[8]=0
    assert play(100,660,.004)[1]==0
    p[8]=200
    assert play(180,660,.004)[1]>100
    # During a release, extreme motion cannot generate a long all-zero
    # interval while an otherwise audible spectral partial remains.
    p[5]=200;p[6]=0;p[7]=200
    silent=0
    for _ in range(1000):
        peak,_=play(1,0,0)
        silent=silent+1 if peak==0 else 0
        if inspect.envelope(state)>.2: assert silent<281
    p[3]=200;p[4]=0
    play(200,0,0)
    assert inspect.voice_count(state)==0 and inspect.envelope(state)==0
    assert play(300,0,0)[0]==0
    print("PASS: quiet notes, no periodic RETRIG on steady tone, new attacks, width and release",flush=True)

def atoms_regression(fn, inspect):
    state=C.create_string_buffer(STATE)
    p=(C.c_uint8*44)()
    p[:16]=[1,0,0,0x40,0x1f,0,125,100,72,58,61,0,0,32,1,1]
    inspect.atom_selection.restype=C.c_uint32
    inspect.atom_available.restype=C.c_uint32
    at=0
    def block(source):
        nonlocal at
        pcm=(C.c_int32*(2*B))()
        if source:
            for i in range(B):
                t=(at+i)/48000
                v=int(FS*.022*sum(math.sin(2*math.pi*f*t) for f in (110,165,220,330,440,550,660,770,880,990,1100,1320)))
                pcm[2*i]=pcm[2*i+1]=v
        at+=B
        fn(state,p,pcm,B)
        return max(map(abs,pcm))
    for _ in range(240): block(True)
    p[18]=1
    for limit in (8,1,32,4):
        p[13]=limit
        masks=set();peak=0
        for _ in range(180):
            peak=max(peak,block(False))
            mask=inspect.atom_selection(state)
            avail=inspect.atom_available(state)
            if limit==32:
                assert mask==0xffffffff
            else:
                assert avail.bit_count()>8,avail
                assert not mask&~avail and mask.bit_count()==limit,(mask,avail,limit)
                masks.add(mask)
        assert peak>100
        if limit<32: assert len(masks)>1,(limit,masks)
    print("PASS: ATOMS cardinality, rotation, HOLD and live full-bank return",flush=True)

def gain_detune_regression(fn, inspect):
    state=C.create_string_buffer(STATE)
    p=(C.c_uint8*44)()
    p[:16]=[1,0,0,0x40,0x1f,0,0,100,0,58,61,0,0,32,1,1]
    for name in ("atom_voice_gain","atom_voice_target","atom_voice_freq","atom_voice_sin","atom_voice_cos"):
        getattr(inspect,name).restype=C.c_float
    inspect.atom_selection.restype=C.c_uint32
    at=0
    def block(source=False):
        nonlocal at
        pcm=(C.c_int32*(2*B))()
        if source:
            for i in range(B):
                t=(at+i)/48000
                v=int(FS*sum(a*math.sin(2*math.pi*f*t) for f,a in ((110,.05),(220,.025),(330,.02),(440,.018),(550,.012),(660,.01),(880,.009),(1100,.008))))
                pcm[2*i]=pcm[2*i+1]=v
        at+=B
        fn(state,p,pcm,B)
        return sum(v*v for v in pcm)
    for _ in range(250):block(True)
    p[18]=1
    for _ in range(120):block()
    full=sum(block() for _ in range(80))
    gains=[]
    for limit in (1,3,8):
        p[13]=limit
        for _ in range(120):block()
        mask=inspect.atom_selection(state)
        power=[inspect.atom_voice_target(state,i)**2 for i in range(32)]
        chosen=sum(x for i,x in enumerate(power) if mask&(1<<i))
        assert chosen>0
        target=min(10**(.9),math.sqrt(sum(power)/chosen))
        actual=[inspect.atom_voice_gain(state,i) for i in range(32)]
        assert all(0<=g<=7.944 for g in actual)
        assert all(abs(g-(target if mask&(1<<i) else 0))<.002 for i,g in enumerate(actual)),(limit,target,actual)
        gains.append(target)
        output=sum(block() for _ in range(80))
        assert output>0 and output<full*1.5,(limit,output/full)
    assert max(gains)>1.25,gains
    p[13]=32
    # Check oscillator coefficients (actual rendered pitch), not nominal GLIDE.
    for variation,max_cents in ((100,0),(150,25),(200,100)):
        p[7]=variation
        observed=[]
        for _ in range(220):
            block()
            for i in range(32):
                f=inspect.atom_voice_freq(state,i)
                if f<75 or inspect.atom_voice_target(state,i)<.001:continue
                angle=math.atan2(inspect.atom_voice_sin(state,i),inspect.atom_voice_cos(state,i))
                hz=angle*24000/(2*math.pi)
                cents=1200*math.log2(hz/f)
                observed.append(cents)
        assert observed and max(map(abs,observed))<max_cents+.2,(variation,min(observed),max(observed))
        if max_cents:
            assert min(observed)<-max_cents*.45 and max(observed)>max_cents*.45,(variation,min(observed),max(observed))
    print("PASS: energy-normalized ATOMS, +18 dB bound, detune curve and independent drift",gains,flush=True)

def default_parity(new,old):
    a=C.create_string_buffer(STATE);b=C.create_string_buffer(21456)
    p=(C.c_uint8*44)()
    p[:16]=[1,950&255,950>>8,8000&255,8000>>8,80,42,100,72,58,61,0,0,32,1,1]
    for block in range(470):
        p[16]=int(block==0)
        if block==220: p[6]=125;p[5]=200;p[7]=60;p[8]=180
        x=(C.c_int32*(2*B))()
        if block<320:
            for i in range(B):
                t=(block*B+i)/48000
                v=int(FS*.05*sum(math.sin(2*math.pi*f*t) for f in (82.4,123.5,164.8,246.9,329.6)))
                x[2*i]=x[2*i+1]=v
        y=(C.c_int32*(2*B))(*x)
        new(a,p,x,B);old(b,p,y,B)
        assert bytes(x)==bytes(y),("ATOMS=32 VARIATION<=100 must preserve v7 PCM",block)
    print("PASS: ATOMS=32 VARIATION<=100 bit-identical to published v8 PI32 PCM",flush=True)

def hold_input_isolation(fn,inspect):
    a=C.create_string_buffer(STATE);b=C.create_string_buffer(STATE)
    p=(C.c_uint8*44)()
    p[:16]=[2,0,0,200,0,80,42,100,72,58,61,0,0,32,1,1]
    at=0
    def block(state,hz,amplitude):
        pcm=(C.c_int32*(2*B))()
        if hz:
            for i in range(B):
                x=int(FS*amplitude*math.sin(2*math.pi*hz*(at+i)/48000))
                pcm[2*i]=pcm[2*i+1]=x
        fn(state,p,pcm,B)
        return bytes(pcm)
    def pair(n,hza,hzb,amp=.08):
        nonlocal at
        for _ in range(n):
            x=block(a,hza,amp);y=block(b,hzb,amp);at+=B
            assert x==y,("HOLD must isolate wet input",at)
            assert bytes(a)==bytes(b),("HOLD input reached private DSP state",at)
    # Right contact is UP/bit 0. No capture is allowed even if hold was
    # engaged before the first spectrum existed.
    p[18]=1
    pair(300,660,0,.4)
    assert inspect.captures(a)==0
    p[18]=0
    pair(250,220,220)
    assert inspect.captures(a)>0
    p[18]=1
    before=inspect.captures(a)
    pair(350,880,0,.4)
    assert inspect.captures(a)==before
    assert inspect.envelope(a)>.9
    # Release reopens the input with a clean onset history.
    p[18]=0
    pair(250,440,440)
    assert inspect.captures(a)>before
    assert 430<inspect.strongest_frequency(a)<450
    # DOWN/bit 1 is not the right contact; it must not freeze FOLLOW.
    p[18]=2
    before=inspect.captures(a)
    pair(350,330,330)
    assert inspect.captures(a)>before
    print("PASS: actual right contact, input isolation, empty hold and clean resume",flush=True)

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp)
        lib=work/"host.so"
        subprocess.run(["cc","-std=c11","-O3","-Wall","-Wextra","-Werror","-ffp-contract=off","-shared","-fPIC","-DHOST_TEST",str(SRC),"-o",str(lib)],check=True)
        host=C.CDLL(str(lib))
        assert host.state_size()==STATE
        for rate in (28,60,100): run(host.llfx_process,rate)
        run(host.llfx_process,silence=True)
        regression(host.llfx_process,host)
        retrig_width_tail(host.llfx_process,host)
        atoms_regression(host.llfx_process,host)
        gain_detune_regression(host.llfx_process,host)
        hold_input_isolation(host.llfx_process,host)
        if len(sys.argv)>1:
            from pi32_model import translate
            blob=Path(sys.argv[1]).read_bytes()
            assert blob[:4]==b"LLFX" and blob[6]==4 and blob[35]==1 and blob[33]==3
            assert struct.unpack_from("<I",blob,12)[0]==0x5350454b
            assert zlib.crc32(blob[:-4])==struct.unpack_from("<I",blob,len(blob)-4)[0]
            size,code,entry=struct.unpack_from("<HHH",blob,26)
            assert size==STATE and blob[60]==128 and blob[61]==2
            offset=(68+24*blob[32]+int.from_bytes(blob[64:68],"little")+15)&~15
            # A physical numeric Hz table, never an enumerated menu.
            desc=68+24*4
            assert blob[desc:desc+12].split(b"\0")[0]==b"RATE"
            assert blob[desc+19:desc+22]==bytes((9,48,8))
            taboff=struct.unpack_from("<H",blob,desc+22)[0]
            assert struct.unpack_from("<H",blob,68+24*7+16)[0]==58
            assert struct.unpack_from("<H",blob,68+24*6+14)[0]==200
            assert struct.unpack_from("<H",blob,62)[0]==750
            atoms_desc=68+24*10
            assert blob[atoms_desc:atoms_desc+12].split(b"\0")[0]==b"PARTICLES"
            assert struct.unpack_from("<3H",blob,atoms_desc+12)==(1,32,32)
            assert blob[atoms_desc+18:atoms_desc+22]==bytes((1,0,104,8))
            hold_desc=68+24*12
            assert blob[hold_desc:hold_desc+12].split(b"\0")[0]==b"PEDAL HOLD"
            assert struct.unpack_from("<3H",blob,hold_desc+12)==(0,1,0)
            assert blob[hold_desc+18:hold_desc+22]==bytes((1,8,120,8))
            assert taboff
            start=68+24*blob[32]+taboff-1
            assert list(struct.unpack_from("<126H",blob,start))==[13,13,13,13,14,14,15,16,16,17,18,19,21,22,24,25,27,29,30,32,34,37,39,41,44,47,49,52,55,58,61,65,68,71,75,79,83,87,91,95,99,103,108,112,117,122,127,132,137,142,147,153,158,164,170,175,181,187,194,200,206,213,219,226,233,240,247,254,261,269,276,284,291,299,307,315,323,331,340,348,357,365,374,383,392,401,410,419,429,438,448,458,468,477,487,498,508,518,529,539,550,568,586,604,622,640,658,676,694,712,730,748,766,784,802,820,838,856,874,892,910,928,946,964,982,1000]
            print("PASS: RATE numeric Hz slider, all 126 values preserved",flush=True)
            native=work/"native";native.mkdir()
            model=translate(blob[offset:offset+code],entry,native,STATE,44,max_frames=128,count_instructions=True)
            counter=C.c_uint.in_dll(model,"instruction_count")
            run(model.process,42,count=counter)
            run(model.process,125,count=counter)
            regression(model.process,host)
            retrig_width_tail(model.process,host)
            atoms_regression(model.process,host)
            gain_detune_regression(model.process,host)
            hold_input_isolation(model.process,host)
            prev=(ROOT/"web/modules/pedal-effects-v1/spektralmaschine.llfx").read_bytes()
            if struct.unpack_from("<I",prev,16)[0]==8:
                old_code,old_entry=struct.unpack_from("<HH",prev,28)
                old_offset=(68+24*prev[32]+int.from_bytes(prev[64:68],"little")+15)&~15
                olddir=work/"v8";olddir.mkdir()
                old=translate(prev[old_offset:old_offset+old_code],old_entry,olddir,21456,44,max_frames=128)
                default_parity(model.process,old.process)
        print("PASS: alpha smoke tests; physical timing not measured")
