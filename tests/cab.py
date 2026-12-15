"""Exercise CAB IR audio entry points and SPL1/LIR1 packages."""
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
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/"sdk/llfx"))
import ir

P = C.c_void_p
U = C.c_uint32
I = C.c_int32
F = C.c_float


class Head(C.Structure):
    _fields_ = [("parameters", P), ("resource", P), ("constants", P), ("tail", P), ("reset", U)]


class Job(C.Structure):
    _fields_ = [("parameters", P), ("resource", P), ("constants", P), ("input", P), ("output", P),
                ("begin", U), ("end", U), ("reset", U)]


def checked(image):
    assert zlib.crc32(image[:-4]) == int.from_bytes(image[-4:], "little")
    return image


folder = ROOT/"build/modules/cab"
pkg = checked((folder/"CAB-IR.llfx").read_bytes())
assert pkg[:4] == b"LLFX" and pkg[6] == 4 and len(pkg) == struct.unpack_from("<I", pkg, 8)[0]
assert pkg[32:36] == bytes((5,1,129,2)) and struct.unpack_from("<BBH",pkg,60) == (128,4,16)
head_bytes, text_bytes, head_entry = struct.unpack_from("<3H",pkg,26)
payload=(68+24*pkg[32]+struct.unpack_from("<I",pkg,64)[0]+15)&~15
magic, tail_bytes, const_bytes, tail_entry, *control = struct.unpack_from("<4sIHH4B",pkg,payload)
assert magic == b"SPL1" and control == [0,3,4,1] and 0 <= head_entry < tail_entry < text_bytes
assert not (head_entry | tail_entry) & 1 and payload+16+text_bytes+const_bytes+4 == len(pkg)
assert pkg[payload+16+text_bytes:-4] == (ROOT/"modules/pedal-effects/cab-ir/fft.f32").read_bytes()
assert head_bytes + tail_bytes + 192128 <= 0x3e000
constants = C.create_string_buffer(pkg[payload+16+text_bytes:-4])


def build_host(tmp):
    cc = os.environ.get("CC","cc")
    lib = Path(tmp)/"cab.so"
    probe = Path(tmp)/"fft_port.c"
    probe.write_text('#include "wet.h"\nunsigned cab_fft_port_offset(void) { return LLFX_WET_PORT_OFFSET; }\n')
    subprocess.run([cc,"-std=c11","-O2","-Wall","-Wextra","-Werror","-fPIC","-shared",
                    "-DLLFX_HEADROOM=1","-Isdk/llfx","modules/pedal-effects/cab-ir/head.c","modules/pedal-effects/cab-ir/tail.c",
                    "-DLLFX_WET_FRAMES=64","modules/digital-delay/delay.c",probe,"-o",lib],check=True,cwd=ROOT)
    dll = C.CDLL(str(lib))
    dll.llfx_head.argtypes = [P,C.POINTER(Head),P,U]
    dll.llfx_tail.argtypes = [P,C.POINTER(Job)]
    dll.llfx_process.argtypes = [P,P,P,U]
    return dll


def check_timeout(dll):
    # A shared worker may execute all four phases in one call. Once a
    # failed forward transfer leaves its buffer leased, even the IFFT
    # fallback must leave it untouched.
    fft_call = C.CFUNCTYPE(U, P, U)

    class Port(C.Structure):
        _fields_ = [("envelope", P), ("fft_buffer", P), ("fft", fft_call)]

    scratch=(I*258)()
    submissions=[]
    sentinel=0x31C0FFEE

    @fft_call
    def timeout(buffer, operation):
        submissions.append((buffer, operation))
        for i in range(len(scratch)):
            scratch[i]=sentinel
        return 3 # LLFX_FFT_UNAVAILABLE

    port=Port(None,C.addressof(scratch),timeout)
    asset=C.create_string_buffer((folder/"Atlanta.llir").read_bytes())
    pcm=(I*256)(90000,90000)
    params=(C.c_uint8*128)()
    dll.cab_fft_port_offset.restype=U
    offset=dll.cab_fft_port_offset()

    def tail():
        state=C.create_string_buffer(tail_bytes)
        output=(F*256)()
        job=Job(C.addressof(params),C.addressof(asset),C.addressof(constants),
                C.addressof(pcm),C.addressof(output),0,4,1)
        dll.llfx_tail(state,C.byref(job))
        return list(output)

    expected=tail()
    C.c_void_p.from_buffer(params,offset).value=C.addressof(port)
    assert tail()==expected
    assert submissions==[(C.addressof(scratch),2)] and all(x==sentinel for x in scratch)

def run(dll, asset, stereo, long, *, dma=8, volume=100, lowcut=0, delay=False, skipped=()):
    # Reference host: CPU1 completes a bounded phase after each 32 or 64
    # input frames. Deliver only the result tagged for the current block.
    src = C.create_string_buffer(asset)
    params = (C.c_uint8*128)(0,volume,lowcut & 255,lowcut >> 8,long,0)
    par, ptr, const = map(C.addressof,(params,src,constants))
    state = C.create_string_buffer(head_bytes)
    worker = C.create_string_buffer(tail_bytes)
    delay_state = C.create_string_buffer(192128)
    delay_params = (C.c_uint16*9)(20,40,30,50)
    ctx = Head(par,ptr,const,None,1)
    ready, out, wet = {}, [], []
    count = 0
    current = None
    reset = True
    hop = 128
    for t in range(0,len(stereo)//2,dma):
        seq, pos = divmod(t,hop)
        if not pos:
            play = ready.pop(seq,None)
        ctx.tail = C.addressof(play)+8*pos if play is not None else None
        pcm = (I*(2*dma))(*stereo[2*t:2*(t+dma)])
        dll.llfx_head(state,C.byref(ctx),pcm,dma)
        ctx.reset = 0
        out.extend(pcm)
        end = t+dma
        if delay and end % 64 == 0:
            # Real asynchronous Digital Delay entry in the same worker window.
            block = (I*128)(*out[-128:])
            delay_params[8] = int(end==64)
            dll.llfx_process(delay_state,delay_params,block,64)
            wet.extend(block)
        if long and end%32==0:
            if current is not None:
                i, samples, result, phase = current
                # Vary the dispatch quantum. Delay gets its normal 64-frame jobs.
                if not delay or end%64==0:
                    stop = min(4, phase+(2 if delay else 1))
                    job = Job(par,ptr,const,C.addressof(samples),C.addressof(result),phase,stop,reset)
                    dll.llfx_tail(worker,C.byref(job)); count += 1
                    reset = False
                    current = (i,samples,result,stop)
                    if stop == 4:
                        ready[i+4] = result
                        current = None
            if end%hop==0:
                assert current is None
                if seq in skipped:
                    reset = True
                else:
                    captured = (I*(2*hop))(*stereo[2*(end-hop):2*end])
                    current = (seq,captured,(F*(2*hop))(),0)
    assert bool(count) == bool(long)
    return out,wet


def oracle(stereo, nonzero, volume=100, lowcut=0):
    stereo = [v for l,r in zip(stereo[::2],stereo[1::2]) for v in [(l+r)//2]*2]
    result, low = [], [0.,0.]
    w = lowcut*6.28318530718/48000
    for j in range(len(stereo)):
        y = sum(stereo[j-2*k]*v for k,v in nonzero if 2*k<=j)
        if lowcut:
            ch = j%2
            low[ch] += w/(1+w)*(y-low[ch])
            y -= low[ch]
        result.append(int(y*volume/100))
    return result


def mark_iv_output(tmp):
    lib = Path(tmp)/"mark-iv.so"
    subprocess.run([os.environ.get("CC","cc"), "-std=c11", "-O2", "-fPIC", "-shared",
                    "-DLLFX_SAMPLE_RATE=48000", "-Isdk/llfx", "modules/ettorebox/mark-iv.c",
                    "-o", lib], check=True, cwd=ROOT)
    amp = C.CDLL(str(lib))
    amp.llfx_process.argtypes = [P,P,P,U]
    spec = json.loads((ROOT/"modules/ettorebox/mark-iv.json").read_text())
    state = C.create_string_buffer(spec["state_bytes"])
    knobs = (C.c_uint8*16)(*(p["default"] for p in spec["parameters"]))
    result = []
    for start in range(0,12288,8):
        mono = [int(400000*math.sin(t*.014)+250000*math.sin(t*.030)+120000*math.sin(t*.044))
                for t in range(start,start+8)]
        pcm = (I*16)(*(v for sample in mono for v in (sample,sample)))
        amp.llfx_process(state,knobs,pcm,8)
        result.extend(pcm)
    assert 100000 < max(map(abs,result)) < 8388607
    return result


def suite(dll, amp):
    # Preserve authored quiet and unity IRs, including inverted and silent ones.
    for taps in ([0.], [1.], [-1.], [0.25, -0.125]):
        assert ir.cabinet_taps(taps) == taps
    names = ["Atlanta","212modern","1960A","1960V","Recto","SVT"]
    makeup_db = [5.5, 7.3, 6.7, 5.4, 4.9, 8.8]
    for slot_expected, name in enumerate(names):
        file = folder/(name+".llir")
        asset = checked(file.read_bytes())
        magic, version, slot, size, rate, n = struct.unpack_from("<4sHHIII",asset)
        assert magic==b"LIR1" and version==1 and size==len(asset) and rate==48000 and slot==slot_expected
        taps = ir.samples(ROOT/"modules/pedal-effects/cab-ir/irs"/(file.stem+".wav"))
        assert n==len(taps) and asset==ir.encode(ir.cabinet_taps(taps),slot,file.stem)
        # Firmware keeps IRs across module updates. Recreate the exact original
        # factory file (same WAV and encoder, before offline gain calibration).
        original = ir.encode(taps,slot,file.stem)
        for long in (0,1):
            current,_ = run(dll,asset,amp,long)
            upgraded,_ = run(dll,original,amp,long)
            assert max(map(abs,upgraded)) < 8388607
            assert max(abs(x-y) for x,y in zip(current,upgraded)) < 100, (name,long)
        # Independent oracle from the unmodified WAV. A single scale must fit
        # every tap in both modes, including the first worker partition.
        peak_gain = sum(map(abs,taps))
        scale = 0.99/peak_gain if peak_gain > 1 else 1.
        taps = [2*h*scale*10**(makeup_db[slot_expected]/20) for h in taps]
        stereo = [0]*(2*((n+255)//16*16))
        stereo[0],stereo[15] = 1048576,-524288
        errors = []
        for long in (0,1):
            out,_ = run(dll,asset,stereo,long)
            assert out[::2] == out[1::2]
            expected = [0]*len(out)
            for k,h in enumerate(taps[:n if long else 512]):
                for ch in (0,1):
                    expected[2*k+ch] += int(h*stereo[0]/2)
                    expected[2*k+14+ch] += int(h*stereo[15]/2)
            peak = max(abs(a-b) for a,b in zip(expected,out))
            assert peak<100, (file, long, peak)
            errors.append(peak)
            # Reversing the signs of the taps creates the largest attainable
            # FIR sample for bounded PCM. It stresses gain more than an impulse.
            used = taps if long else taps[:512]
            frames = ((len(used)+511)//16)*16
            peak_in = 8388607
            signed = [0]*(2*frames)
            for k,h in enumerate(reversed(used)):
                signed[2*k] = peak_in if h>0 else -peak_in if h<0 else 0
                signed[2*k+1] = signed[2*k]
            stress,_ = run(dll,asset,signed,long)
            expected_peak = peak_in*sum(map(abs,used))
            hit = 2*(len(used)-1)
            assert abs(stress[hit]-expected_peak) < 0.002*peak_in, (name,long,stress[hit])
            assert abs(stress[hit+1]-expected_peak) < 0.002*peak_in
        print(f"{file.stem}: {n} taps, peak short/full PCM error {errors}; full-scale crest passed")
    rng = random.Random(789)
    stereo = [rng.randrange(-240000,240000) for _ in range(2*11008)]
    taps = [0.]*8192
    for k in (0,31,32,33,511,512,513,639,640,8191):
        taps[k] = rng.uniform(-.35,.35)
    asset = ir.encode(taps,7,"Test")
    sparse = [(k,v) for k,v in enumerate(taps) if v]
    # Reuse of the oldest spectrum must also work with zero or one early
    # partition and with calls straddling the frame-24 and frame-32 updates.
    short_input = stereo[:2*960]
    for length in (1, 32, 33, 64, 65, 512):
        kernel = [0.]*length
        kernel[0], kernel[-1] = .25, -.125
        resource = ir.encode(kernel,7,"Boundary")
        ref = oracle(short_input,[(k,v) for k,v in enumerate(kernel) if v])
        aligned,_ = run(dll,resource,short_input,0,dma=8)
        fragmented,_ = run(dll,resource,short_input,0,dma=5)
        assert fragmented == aligned and max(abs(x-y) for x,y in zip(aligned,ref)) < 100
    expected = oracle(stereo,sparse,145,110)
    a,wet = run(dll,asset,stereo,1,volume=145,lowcut=110,delay=True)
    b,_ = run(dll,asset,stereo,1,dma=16,volume=145,lowcut=110)
    assert a==b and any(wet) and max(abs(x-y) for x,y in zip(a,expected))<400
    mute,_ = run(dll,asset,stereo[:4096],0,volume=0)
    assert not any(mute)
    # On a discontinuity, drop stale history in O(1) partitions. Resume at
    # the correct time without replaying the lost input or its delayed tap.
    impulses = [0]*(2*11520); impulses[0]=1000000; impulses[4*128]=impulses[4*128+1]=500000
    taps = [0.]*8192; taps[-1]=.5
    recovered,_ = run(dll,ir.encode(taps,7,"Gap"),impulses,1,skipped={1})
    assert abs(recovered[2*(8191+256)]-250000)<100 and not any(recovered[:2*8191])
    assert abs(recovered[2*8191])<100
    print("PASS DMA8/16 output, Delay co-scheduling, 8192nd tap, Low Cut, Volume and worker reset")


with tempfile.TemporaryDirectory() as tmp:
    dll=build_host(tmp)
    check_timeout(dll)
    suite(dll,mark_iv_output(tmp))
