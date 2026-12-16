# SPDX-License-Identifier: GPL-3.0-only
"""Measure the NAM input trim before output clipping with a 1/32 linear model."""
import argparse
import subprocess
import wave
from pathlib import Path

from nam import ROOT, pcm, run


def check(firmware, folder):
    folder.mkdir(parents=True, exist_ok=True)
    bank = folder/"gain.llfx"
    subprocess.run(["node", ROOT/"tests/nam.mjs", "", "", bank], check=True)
    # Include both PCM24 endpoints and both polarities below the boosted limit.
    samples = [2**23-1, -2**23, 2**19, -2**19, 0, 2**18, 2**19, 2**19] * 960
    samples[610:612] = [2**17, -2**17]  # locate delay independently of the 8-frame pattern
    with wave.open(str(folder/"di.wav"), "wb") as w:
        w.setparams((1, 3, 48000, 0, "NONE", ""))
        w.writeframes(b"".join(x.to_bytes(3, "little", signed=True) for x in samples))
    out, report = run(folder, firmware, bank, "minimal", {
        "mappings": [[23, 0, 1]],
        "events": [dict(frame=t, cc=23, value=v) for t,v in [(1500,0),(3000,127),(4700,32),(6200,95)]]})
    assert report["peak_dma_frames"] == 8 and report["after"]["nam_lane.misses"] == 0
    y = pcm(out/"output.wav")
    for start, gain in [(500,1), (2400,0), (3900,8), (5600,.5), (7100,4.5)]:
        for i in range(start, start+400):
            # Two DMA banks and one suffix quantum. Master is 1/4.
            limit = 7*2**20 if gain>1 else 2**23
            expected = max(-limit, min(limit, samples[i-24]*gain)) / 128
            assert abs(y[i]-expected) <= 3, (i, gain, y[i], expected)
    # At the quiet positive probe, a 0 to 8x ramp spans eight quanta.
    rising = y[3002:3900:8]
    assert sum(0 < sample < 32768 for sample in rising) == 8
    print("PASS NAM input gain 0/25/50/75/100, hot PCM24, ramp and polarity")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    check(args.firmware, args.output)
