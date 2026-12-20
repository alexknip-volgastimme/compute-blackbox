"""Warm PI32 instruction peaks per hardware period, including real serial DSP calls."""
import ctypes as ct
import hashlib
import math
from pathlib import Path
import struct
import tempfile

from latency_modules import module, call

Params = ct.c_uint8 * 16
library = Path("build/modules/pedal-effects")
files = {
    "KENTAUR": ("build/modules/KENTAUR.llfx", Params(45, 50, 50, 100)),
    "RITMIK": ("build/modules/pedal-effects/ritmik-amp.llfx", Params(3,60,50,50,50,50,70,35,0)),
    "CAB": ("build/modules/cab/CAB-OPEN.llfx", Params(0,50,50,50,100)),
    "poly-pitch": (library/"poly-pitch-st.llfx", Params(24,0,100,0,0)),
    "poly-octave": (library/"poly-octave.llfx", Params(70,0,50,0,50)),
}
signal = [round(72000*math.sin(t*.031)+48000*math.sin(t*.057)) for t in range(32768)]
# Matching controls always land on the same frame regardless of DMA / LLFX slice.
legacy = [(50,0), (56,0), (100,0), (0,0), (75,45), (100,100), (0,100), (50,0)]


# PCM digests and worst instruction counts on precisely this input with the
# released mono v2 packages. Counts include both PI32 issue slots.
baseline = {
    "poly-pitch": ("7d04bef414308e20e3983d3043c87fbf4f67f5361cea33e2e54e90b6a8781ff1",
                   (4681, 9127, 15080, 26994, 39815)),
    "poly-octave": ("aae5aa156840da00b4bdf9ee4c79a5c4252cc3ba87a595804422e88545f482e0",
                    (8914, 16898, 27968, 50064, 71377)),
    # The released RITMIK LEAD trim in 8fd9fb132 changes this chain by -4 dB.
    # Swapping only that package restores the previous 83accd27 digest.
    "KENTAUR": ("563908c0878e66df471a5db1e1729a3efbd9fb2280d48282b9287b47758caf47",
                (12141, 23347, 43584, 83911, 154409)),
}


# +2.88 st becomes +3. Keep the archived v5 digests and instruction limits.
changes = [(24,0), (27,0), (48,0), (0,0), (36,45), (48,100), (0,100), (24,0)]
current = {
    "poly-pitch": "93825bf9ef671e7d3db076165c27f9787a62682a3eae7c7218f145a7c447631a",
    "KENTAUR": "fb5524fc5d0908cea40cd3322aae65a12d7dd661c892eb5fecfd45b92db62f8f",
}


def exercise(entries, names, size, controls=changes):
    chain = [(name, entries[name][0], entries[name][1](), files[name][1]) for name in names]
    counts = []
    digest = hashlib.sha256()
    for t in range(0, len(signal), size):
        pcm = [x for v in signal[t:t+size] for x in (v,v)]
        shift, glide = controls[t//4096]
        total = 0
        for name, process, state, knobs in chain:
            if name == "poly-pitch":
                knobs[0], knobs[4] = shift, glide
            process.instructions.value = 0
            pcm = call(process, state, knobs, pcm)
            total += process.instructions.value
        counts.append(total)
        digest.update(struct.pack(f"<{2*size}i", *pcm))
    return counts, digest.hexdigest()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        entries = {k: module(path, Path(tmp)/k, True) for k,(path,_) in files.items()}
        archive = dict(entries)
        archive["poly-pitch"] = module("archive/llfx/poly-pitch/poly-pitch-v5.llfx",Path(tmp)/"v5",True)
        for names in [["poly-pitch"], ["poly-octave"], ["KENTAUR","RITMIK","CAB","poly-pitch"]]:
            eight, digest = exercise(entries,names,8)
            sixteen, other = exercise(entries,names,16)
            expected, old_peaks = baseline[names[0]]
            if names[0] in current:
                for size in (8,16):
                    assert exercise(archive,names,size,legacy)[1] == expected
                expected = current[names[0]]
            assert digest == other == expected, (names, digest, other)
            # The IRQ executes consecutive 16-frame LLFX slices at the three larger sizes.
            peaks = [max(eight)] + [max(sum(sixteen[i:i+n]) for i in range(0,len(sixteen),n))
                                    for n in (1,2,4,8)]
            assert all(peak < old for peak, old in zip(peaks, old_peaks)), (names, peaks)
            print(" -> ".join(names), "peak instructions DMA8/16/32/64/128", *peaks, flush=True)
