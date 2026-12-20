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


def run(work, name, firmware, module, duck, wet_level=61):
    script = work / (name + ".json")
    out = work / name
    events = [{"frame": 7000, "button": "up", "action": "hold", "duration": 18000},
              {"frame": 10000, "expect": {"fx_live.enabled": 1, "slot0.held": 1}},
              {"frame": 24900, "expect": {"fx_live.enabled": 1, "slot0.held": 1}}]
    if wet_level == 0:
        events.extend([{"frame": 25100, "scene": 1},
                       {"frame": 25700, "expect": {"fx_live.enabled": 0}}])
    script.write_text(json.dumps(dict(
        dma=8, overclock="off", scenes=[1, 0, 1, 1],
        parameters={"0": {"WIDTH": 0, "MOTION": 0, "ATTACK": 0, "RELEASE": 150,
                          "DRY": 59, "WET": wet_level, "DUCK": duck, "PEDAL HOLD": 1}},
        events=events, require_execution=[module.name], require_cpu1_jobs=True
    ), indent=2))
    subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict",
                    "--firmware", firmware, "--module", module,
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
    dry0, wet0, old0 = results["old0"]
    flat, flat_wet, new0 = results["new0"]
    half, half_wet, _ = results["new50"]
    full, full_wet, new100 = results["new100"]
    muted, muted_wet, _ = results["new-muted"]
    old100 = results["old100"][2]
    if "reference0" in results:
        # dma2 -> dma3 changed the async bank phase at startup by one IRQ.
        # Check DRY without alignment and WET over every overlapping sample.
        assert max(abs(x-y) for x,y in zip(flat,dry0)) <= 2
        assert max(abs(x-y) for x,y in zip(flat_wet[8:],wet0)) <= 4
        dry0, wet0, _ = results["reference0"]  # old module on the new firmware
    # Matching sum and difference imply matching signed L/R samples.
    assert flat == dry0 and flat_wet == wet0, "DUCK 0% changed PCM"
    assert rms(full_wet[11000:24900]) > 10000
    for wet in (half_wet, full_wet):
        # The async return can initially start one IRQ later on Modern.
        # Measure the first audible sample independently of waveform error.
        def first(signal):
            return next(i for i, sample in enumerate(signal) if abs(sample)>1000)
        delay = first(wet) - first(wet0)
        assert delay == 0 or ("reference0" in results and wet is full_wet and delay == 8)
        print("WET startup offset (frames)", delay)
        assert max(abs(a-b) for a,b in zip(wet0,wet[delay:])) <= 4, "DUCK leaked into WET"
    assert max(map(abs,muted_wet[11000:24900])) <= 2
    assert max(abs(a-b) for a,b in zip(flat[:24900],muted[:24900])) <= 2, "WET=0 must restore DRY"

    # The v16 sideband retains 60% / 20% of DRY at 50% / 100%.
    for start, end in [(11200, 13200), (HITS[-1]+DELAY+1440, 24900)]:
        for signal, ratio in ((half, .6), (full, .2)):
            assert all(abs(x-ratio*y)<=2 for x,y in zip(signal[start:end],flat[start:end]))
    # After the normal scene dezipper, bypass passes the reference (DRY=−2 dB).
    gain = rms(muted[25700:25900])/rms(flat[25700:25900])
    assert abs(gain-10**(.1))<.003, gain

    def gain(i):
        return full[i]/flat[i]

    for hit in HITS:
        at = hit + DELAY
        assert flat[at] > 100000 and abs(full[at]-full[at-1]) > 1000
        early = rms(full[at:at+24])/rms(flat[at:at+24])
        opened = rms(full[at+20:at+144])/rms(flat[at+20:at+144])
        # On the close repeat the adaptive detector needs two more samples.
        repeat = hit == HITS[2]
        assert early > (.75 if repeat else .83) and abs(opened-1) < .001
        assert gain(at) > .25 and abs(gain(at+(7 if repeat else 5))-1) < .002
        assert abs(gain(at+470)-1) < .002
        open_step = max(abs(gain(i)-gain(i-1)) for i in range(at, at+20)
                        if min(abs(flat[i]), abs(flat[i-1])) > 300)
        assert open_step < .194
        assert .59 < gain(at+960) < .61
        end = HITS[2]+DELAY if hit==HITS[1] else at+1441
        release_step = max(abs(gain(i)-gain(i-1)) for i in range(at+480,end)
                           if abs(flat[i])>300 and abs(flat[i-1])>300)
        assert release_step < .0025
        if hit==HITS[1]:
            assert .32 < gain(end-1) < .36
        else:
            assert abs(gain(end)-.2)<.002
        print(f"Hit {hit}: DRY RMS ratio {early:.3f} over 0–0.5 ms, {opened:.3f} over "
              f"0.42–3 ms, max opening step {open_step:.5f}")

    for before, after in ((old0, new0), (old100, new100)):
        assert after["cpu0_irq_percent"] <= before["cpu0_irq_percent"], "CPU0 IRQ duty increased"
        if "reference0" not in results:
            assert after["irq_peak_us"] <= before["irq_peak_us"], "IRQ peak increased"
    if "reference0" in results:
        # Budget for native stereo PCM24 conversion and the live sidechain
        # on the dma2 -> dma3 fixture at 360 MHz. Never relax the DMA deadline.
        for _, _, report in results.values():
            assert report["irq_peak_us"] < 38 and report["minimum_slack_us"] > 128


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("before", "after", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--before-module", type=Path, default=MODULES/"spektralmaschine.llfx")
    parser.add_argument("--after-module", type=Path, default=MODULES/"spektralmaschine.llfx")
    parser.add_argument("--dma2-baseline", action="store_true",
                        help="also isolate the module change from the dma2 to dma3 firmware change")
    args = parser.parse_args()
    work = args.output.resolve()
    work.mkdir(parents=True, exist_ok=True)
    fixture(work/"input.wav")
    with ThreadPoolExecutor(4) as pool:
        jobs = {}
        for case, duck in (("old0", 0), ("old100", 100), ("new0", 0),
                           ("new50", 50), ("new100", 100), ("new-muted", 100)):
            old = case.startswith("old")
            firmware = args.before if old else args.after
            module = args.before_module if old else args.after_module
            jobs[case] = pool.submit(run, work, case, firmware.resolve(), module.resolve(),
                                     duck, 0 if case=="new-muted" else 61)
        if args.dma2_baseline:
            jobs["reference0"] = pool.submit(run, work, "reference0", args.after.resolve(),
                                             args.before_module.resolve(), 0)
        results = {name: job.result() for name,job in jobs.items()}
    for name, (dry,wet,report) in results.items():
        print(name, "IRQ", round(report["irq_peak_us"], 2), "µs, CPU0",
              round(report["cpu0_irq_percent"], 2), "%, wet RMS during HOLD", round(rms(wet[11000:24900]), 3))
    compare(results)
    print("PASS exact DUCK 0%, WET isolation, repeated attacks, 60/20% DRY floors, WET=0, bypass, DMA8")


if __name__ == "__main__":
    main()
