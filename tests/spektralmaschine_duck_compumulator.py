#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare immediate stereo DRY during repeated attacks over a frozen spectrum."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import math
from pathlib import Path
import struct
import subprocess
import wave

from dma_admission_compumulator import MODULES, RATE, ROOT

HITS = (13365, 16946, 18129, 22347)
DELAY = 16  # FIXED DMA8 digital loopback
FRAMES = 26000


def fixture(path):
    with wave.open(str(path), "wb") as stream:
        stream.setparams((2, 2, RATE, 0, "NONE", ""))
        audio = bytearray()
        for i in range(FRAMES):
            # Always give DRY a small measurable reference after capture.
            sample = 35 if i >= 8500 else 0
            if 640 <= i < 8500:
                sample = int(3000 * math.sin(2 * math.pi * 220 * i / RATE))
            for hit in HITS:
                age = i - hit
                if 0 <= age < 480:
                    sample += int(4500 * math.exp(-age / 130) *
                                  math.cos(2 * math.pi * 610 * age / RATE))
            audio.extend(struct.pack("<hh", 2*sample, sample))
        stream.writeframes(audio)


def run(work, name, firmware, duck):
    script = work / (name + ".json")
    out = work / name
    script.write_text(json.dumps(dict(
        dma=8, overclock="off",
        parameters={"0": {"WIDTH": 0, "MOTION": 0, "ATTACK": 0, "RELEASE": 150,
                          "DRY": 59, "WET": 61, "DUCK": duck, "PEDAL HOLD": 1}},
        events=[{"frame": 7000, "button": "up", "action": "hold", "duration": 18500},
                {"frame": 10000, "expect": {"fx_live.enabled": 1, "slot0.held": 1}},
                {"frame": 24900, "expect": {"fx_live.enabled": 1, "slot0.held": 1}}],
        require_execution=["spektralmaschine.llfx"], require_cpu1_jobs=True
    ), indent=2))
    subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict",
                    "--firmware", firmware, "--module", MODULES/"spektralmaschine.llfx",
                    "--input", work/"input.wav", "--scenario", script, "--out", out], check=True)
    report = json.loads((out/"report.json").read_text())
    assert report["last_dma_frames"] == report["peak_dma_frames"] == 8
    assert report["capture_clock_mhz"] == report["clock_mhz"] == 360
    assert not any(report[k] for k in ("late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames"))
    for counter in ["wet.misses", *(f"dma{i}.faults" for i in range(8))]:
        assert report["before"][counter] == report["after"][counter], counter
    with wave.open(str(out/"output.wav"), "rb") as wav:
        assert wav.getparams()[:3] == (2, 3, RATE)
        pcm = wav.readframes(wav.getnframes())
    samples = [int.from_bytes(pcm[i:i+3], "little", signed=True) for i in range(0, len(pcm), 3)]
    left, right = samples[::2], samples[1::2]
    # At width zero, L-R isolates the panned dry input and 2R-L the held wet.
    return ([l-r for l, r in zip(left, right)], [2*r-l for l, r in zip(left, right)], report)


def rms(x):
    return math.sqrt(sum(v*v for v in x)/len(x))


def compare(results):
    dry0, wet0, _ = results["new0"]
    dry, wet, _ = results["new100"]
    old_dry = results["old100"][0]
    assert rms(wet[11000:24900]) > 10000
    # Stereo subtraction leaves at most a few PCM24 counts of rounding.
    assert max(abs(a-b) for a,b in zip(wet0[11000:24900],wet[11000:24900])) <= 3
    assert max(abs(a-b) for a,b in zip(dry0,results["old0"][0])) <= 3

    def gain(i):
        return dry[i]/dry0[i]

    for hit in HITS:
        at = hit + DELAY
        assert all(abs(dry0[i]) < 3000 for i in range(at-8, at))
        assert dry0[at] > 100000
        assert abs(dry[at]-dry[at-1]) > 300  # first transient sample, same as DUCK 0%
        assert rms(old_dry[at:at+144]) < 3
        early = rms(dry[at:at+24])/rms(dry0[at:at+24])
        opened = rms(dry[at+27:at+144])/rms(dry0[at+27:at+144])
        assert early > .28 and abs(opened-1) < .001
        assert abs(gain(at+950)-1) < .002
        # Normalize by the DUCK 0% capture to measure the envelope independently of
        # the sharp input waveform. Skip samples too small for division.
        open_step = max(abs(gain(i)-gain(i-1)) for i in range(at, at+27)
                        if min(abs(dry0[i]), abs(dry0[i-1])) > 300)
        assert open_step < .064
        if hit != HITS[1]:  # the next hit interrupts this release
            assert .48 < gain(at+1680) < .52
            release_step = max(abs(gain(i)-gain(i-1)) for i in range(at+959, at+2410))
            assert release_step < .0025
            assert max(abs(dry[i]-old_dry[i]) for i in range(at+2404,at+2470)) <= 3
        else:
            assert .9 < gain(HITS[2]+DELAY-1) < .97
        print(f"Hit {hit}: DRY RMS ratio {early:.3f} over 0–0.5 ms, {opened:.3f} over "
              f"0.56–3 ms, max opening step {open_step:.5f}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("before", "after", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    work = args.output.resolve()
    work.mkdir(parents=True, exist_ok=True)
    fixture(work/"input.wav")
    with ThreadPoolExecutor(4) as pool:
        jobs = {name: pool.submit(run, work, name, image.resolve(), duck)
                for name, image, duck in (("old0",args.before,0), ("old100",args.before,100),
                                           ("new0",args.after,0), ("new100",args.after,100))}
        results = {name: job.result() for name,job in jobs.items()}
    for name, (dry,wet,report) in results.items():
        print(name, "IRQ", round(report["irq_peak_us"], 2), "µs, CPU0",
              round(report["cpu0_irq_percent"], 2), "%, wet RMS during HOLD", round(rms(wet[11000:24900]), 3))
    compare(results)
    print("PASS HOLD spectrum, same-frame onset, smooth DRY transitions, DMA faults and wet misses")


if __name__ == "__main__":
    main()
