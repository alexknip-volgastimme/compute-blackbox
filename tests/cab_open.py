"""Compare packaged CAB OPEN impulse responses with the pinned OpenPocket engine."""
import ctypes as ct
import hashlib
import math
import struct
from pathlib import Path
import random
import tempfile

from latency_modules import call, module
from ritmik_amp import controls as amp_controls

# At 48 kHz, render a 2^21 impulse through cab_make, bq_run and cab_detail,
# including CAB_DB. Points cover the distinct filters, rear taps and modal decay.
samples = (0, 1, 2, 5, 13, 31, 37, 50, 79, 112)
reference = [
    ((50,50,50), [30190,176176,459779,558599,-130189,-93225,57129,-43017,-21216,-1205]),
    ((0,0,0), [9047,59673,184443,629456,-169380,-56896,-12663,-4773,-41318,-15577]),
    ((100,100,100), [17475,107554,298142,455948,-134205,71969,-76537,16382,1553,-22986]),
    ((75,15,29), [16375,103118,298139,712190,-72181,46539,19046,-15358,-23237,-25915]),
    ((33,79,64), [23677,131202,328940,397675,214433,27179,-3313,-501,-12214,-16622]),
    ((18,38,99), [54569,296936,683479,86407,-19144,-23746,-34762,-14747,-8519,-7062]),
]
with tempfile.TemporaryDirectory() as tmp:
    process, State = module("build/modules/cab/CAB-OPEN.llfx", Path(tmp)/"model")
    params = (ct.c_uint8*16)()
    for index, (knobs, expected) in enumerate(reference):
        params[:5] = [index, *knobs, 100]
        renders = []
        for size in (8, 16):
            state, result = State(), []
            for start in range(0, 128, size):
                pcm = [0]*(2*size)
                if start == 0:
                    pcm[1] = 2**22  # one-sided input exercises the mono adapter
                out = call(process, state, params, pcm)
                assert out[::2] == out[1::2]
                result.extend(out[::2])
            renders.append(result)
        assert renders[0] == renders[1]
        for at, value in zip(samples, expected):
            assert abs(renders[0][at]-value*10**(-3/20)) < 80 + .004*abs(value), (index, at, renders[0][at], value)
    params[0] = 6
    rng = random.Random(33)
    pcm = [rng.randrange(-8388608,8388608) for _ in range(16)]
    assert call(process, state, params, pcm) == pcm
    params[4] = 0
    assert call(process, state, params, pcm) == [0]*16
    # MIX OUT keeps the left input bit-exact and reproduces the same mono
    # cabinet output on the right, including unequal stereo inputs.
    for model in range(7):
        a,b=State(),State()
        params[:6]=[model,50,50,50,80,0]
        for _ in range(32):
            pcm=[rng.randrange(-1000000,1000000) for _ in range(16)]
            params[5]=0
            reference=call(process,a,params,pcm)
            params[5]=1
            mixed=call(process,b,params,pcm)
            assert mixed[::2]==pcm[::2]
            assert mixed[1::2]==reference[1::2]
    amp, Amp = module("build/modules/pedal-effects/ritmik-amp.llfx", Path(tmp)/"amp")
    pitch, Pitch = module("build/modules/pedal-effects/poly-pitch.llfx", Path(tmp)/"pitch")
    Params = ct.c_uint8*16
    # Switch from Clean to Lead while a note is ringing. The amp and CAB
    # retain their factory controls, including Volume. The stock speaker's
    # low-mid resonance needs room before a +6 dB Master boost. Keep 1 dB
    # of clearance during the channel fade as well as on the held note.
    for size in (8, 16):
        amp_state, cab_state = Amp(), State()
        amp_knobs = amp_controls()
        cab_knobs = Params(0, 50, 50, 50, 100, 0)
        peak = 0
        for start in range(0, 8192, size):
            if start == 2048:
                amp_knobs[0] = 3
            block = [round(.18 * (1 << 23) * math.sin(t * math.tau * 110 / 48000))
                     for t in range(start, start + size) for _ in range(2)]
            block = call(amp, amp_state, amp_knobs, block)
            block = call(process, cab_state, cab_knobs, block)
            if start >= 2048:
                peak = max(peak, max(map(abs, block)))
        assert (1 << 21) < peak < (1 << 23) * 10**(-7 / 20), (size, peak)
    # Digest of the current amp and pitch with CAB OPEN at MIX OUT off.
    # Includes SOLA searches and grain restarts.
    for size in (8,16):
        chain = [(amp, Amp(), amp_controls(CHANNEL=3,GAIN=60)),
                 (process, State(), Params(0,50,50,50,100)),
                 (pitch, Pitch(), Params(75,0,100,0,0))]
        digest = hashlib.sha256()
        for start in range(0,12288,size):
            block = [x for t in range(start,start+size)
                     for x in [round(80000*math.sin(t*.031)+50000*math.sin(t*.057))]*2]
            for entry, state, knobs in chain:
                block = call(entry,state,knobs,block)
            digest.update(struct.pack("<"+"i"*len(block),*block))
        assert digest.hexdigest() == "5a4fa6d2e124489a78d0774d0874d1e3f97a49670ba6d7e62db76bcf2951736b", digest.hexdigest()
print("CAB OPEN: six reference responses, stereo DI, mute and Lead headroom passed at DMA8/16")
