"""Exercise the actual packaged pi32v2 entries at the two LLFX call lengths."""
import ctypes as ct
import hashlib
import math
from pathlib import Path
import random
import struct
import tempfile

from pi32_model import translate

Params = ct.c_uint8 * 44


def module(path, work, count_instructions=False):
    blob = Path(path).read_bytes()
    size, code, entry = struct.unpack_from("<HHH", blob, 26)
    size |= int.from_bytes(blob[38:40], "little") << 16
    # The original runner modeled a 512-byte state slab. Round up here so
    # any last word of module state is addressable.
    work.mkdir()
    capacity = (max(size, 512) + 15) & ~15
    packed = blob[6] == 4
    offset = 68+24*blob[32]+int.from_bytes(blob[64:68],"little") if packed else 64+16*blob[32]
    if packed:
        offset = (offset+15) & ~15
    model = translate(blob[offset:offset+code], entry, work, capacity, 44 if blob[33] in (2, 3) else 16 if packed else 8,
                      count_instructions=count_instructions)
    process = model.process
    process.restype = ct.c_uint32
    if count_instructions:
        process.instructions = ct.c_uint.in_dll(model, "instruction_count")
    return process, (ct.c_uint8 * capacity)


def call(process, state, controls, pcm):
    samples = (ct.c_int32 * len(pcm))(*pcm)
    process(state, controls, samples, len(samples)//2)
    return list(samples)


def compare(new):
    # Both configurations retain the v5 transfer. Intermediate mixes now route
    # the dry signal through Level too, covered by the output-volume regression.
    for fixed, value, reference in (
        (2, 50, "c55635ac88ed01d4de80948e4854fd819b6fb1c3a7bb1a7ac1de13f400ce2362"),
        (3, 100, "4dae475556394e96a67b62f075817922cfbce351bf308209b2831056c5063032"),
    ):
        revised = new[1]()
        stream = hashlib.sha256()
        params = Params(45, 50, 50, 100)
        rng = random.Random(728)
        for block in range(1200):
            if block % 31 == 0:
                for i in range(4):
                    params[i] = rng.randrange(101)
                params[fixed] = value
            pcm = [v for _ in range(16) for v in [rng.randrange(-8388608, 8388608)]*2]
            result = call(new[0], revised, params, pcm[:16]) + call(new[0], revised, params, pcm[16:])
            stream.update(struct.pack("<32i", *result))
        assert stream.hexdigest() == reference
    print("KENTAUR matched the released circuit at unity dry trim and at full wet")


def test_mistress(module):
    process, State = module
    level = 100000
    params = Params(10, 100, 100, 100, 0, 100)
    out = call(process, State(), params, [level, level]*8)
    gain = 20*math.log10(out[0]/level)
    assert abs(gain-6) < .002
    params[4] = 100
    state = State()
    zeros = [0]*16
    for _ in range(256):
        call(process, state, params, zeros)
    buf = []
    for i in range(1024):
        out = call(process, state, params, [level, level]+zeros[2:] if not i else zeros)
        assert out[::2] == out[1::2]
        buf.extend(out[::2])
    peaks = [max(abs(x) for x in buf[576*i-4:576*i+16]) for i in range(1, 14)]
    assert max(range(500, 650), key=lambda i: abs(buf[i])) in range(576, 581)
    assert all(.917 < b/a < .923 for a,b in zip(peaks,peaks[1:]))
    print(f"MISTRESS default output {gain:.3f} dB, max MATRIX tap 576 frames, "
          f"successive echo ratio {peaks[1]/peaks[0]:.4f}, mono wet on both outputs")


def test_delay(module):
    process, State = module
    for ms in (20, 21, 363, 2000):
        params = Params(ms & 255, ms >> 8, 0, 0, 100, 0, 50, 0)
        echoes = []
        state = State()
        for i in range(0, 48*ms+16, 8):
            pcm = [0]*16
            if i == 0:
                pcm[0] = pcm[1] = 1048576
            out = call(process, state, params, pcm)
            center = [(l+r)//2 for l,r in zip(out[::2],out[1::2])]
            if i == 0:
                assert out[0] == pcm[0]
                center[0] = 0
            echoes.extend((i+k, v) for k, v in enumerate(center) if v)
        assert echoes == list(zip(range(ms*48+1, ms*48+6), [301465, 602931, 262144, -78643, -39321]))
    print("Packaged DIGITAL DELAY: impulse at 20/21/363/2000 ms, 1 ms = 48 frames, unity dry and stereo side cancellation")


def mixed_route(kentaur, mistress, parallel):
    # Render the two installed package entries with separate state for each
    # hardware size. Equal branch gain uses signed truncation as in M4.
    pair = [kentaur, mistress]
    state = [[effect[1]() for effect in pair] for _ in (8, 16)]
    k = Params(45, 50, 50, 100)
    m = Params(10, 92, 60, 0, 100, 100)
    rng = random.Random(104)
    for block in range(384):
        pcm = [rng.randrange(-3000000, 3000000) for _ in range(32)]
        if block % 47 == 0:
            k[0] = rng.randrange(101)
            m[1], m[2], m[3] = rng.randrange(101), rng.randrange(101), rng.choice([0, 100])
        renders = []
        for states, frames in zip(state, (8, 16)):
            out = []
            for at in range(0, 32, frames*2):
                src = pcm[at:at+frames*2]
                drive = call(kentaur[0], states[0], k, src)
                mod = call(mistress[0], states[1], m, src if parallel else drive)
                out.extend([int((a+b)/2) for a,b in zip(drive, mod)] if parallel else mod)
            renders.append(out)
        assert renders[0] == renders[1]
    assert all(bytes(a) == bytes(b) for a,b in zip(*state))
    print("Packaged KENTAUR + MISTRESS", "parallel" if parallel else "serial",
          "DMA8 matches DMA16 including delay histories")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        kentaur = module("build/modules/KENTAUR.llfx", root/"v4")
        mistress = module("build/modules/MISTRESS.llfx", root/"mistress")
        compare(kentaur)
        test_mistress(mistress)
        test_delay(module("build/host/fixtures/delay-sync.llfx", root/"delay"))
        for parallel in (False, True):
            mixed_route(kentaur, mistress, parallel)
