#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Short DMA8 comparison and async FFT/DUCK acceptance on the two profiles."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import math
from pathlib import Path
import struct
import subprocess
import wave

from dma_admission_compumulator import MODULES, ROOT, RATE, command, status


def spec():
    events = [
        {"frame": 2000, "expect": {"fx_live.enabled": 3}},
        {"frame": 16000, "cc": 21, "value": 64},
        {"frame": 24500, "cc": 21, "value": 127},
        {"frame": 30000, "button": "up", "action": "hold", "duration": 9500},
        {"frame": 32500, "expect": {"slot0.held": 1}},
        {"frame": 41000, "expect": {"slot0.held": 0}},
        {"frame": 42000, "cc": 22, "value": 0},
        {"frame": 46500, "cc": 22, "value": 116},
        {"frame": 51000, "scene": 1},
        {"frame": 53000, "expect": {"fx_live.enabled": 2}},
        {"frame": 54000, "scene": 0},
        command(56500, 10, 0),
        {"frame": 58500, "expect": {"fx_live.enabled": 2}},
    ]
    return dict(dma=8, scenes=[3, 2, 3, 3], mappings=[[21, 0, 120, "stable"], [22, 0, 72, "stable"]],
                parameters={"0": {"ATTACK": 25, "RELEASE": 150, "WIDTH": 0, "MOTION": 0,
                                  "WET": 61, "DRY": 61, "PEDAL HOLD": 1}},
                events=events, require_cpu1_jobs=True, latency_impulse_frame=64,
                require_execution=["spektralmaschine.llfx", "stereotool.llfx"])


def run(work, name, firmware, module):
    scenario = work / (name + ".json")
    scenario.write_text(json.dumps(spec()))
    dest = work / name
    subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict", "--dma", "8",
                    "--firmware", firmware, "--module", module, "--module", MODULES/"stereotool.llfx",
                    "--input", work/"input.wav", "--scenario", scenario, "--out", dest], check=True)
    report = json.loads((dest/"report.json").read_bytes())
    assert report["last_dma_frames"] == report["peak_dma_frames"] == 8
    assert report["capture_clock_mhz"] == report["clock_mhz"] == 360
    assert report["before"]["wet.misses"] == report["after"]["wet.misses"]
    assert all(report["before"][f"dma{i}.faults"] == report["after"][f"dma{i}.faults"] for i in range(8))
    assert report["after"]["fx_live.enabled"] == 2
    assert any(status(message) == 0 for message in report["usb"]["midi_received"])
    with wave.open(str(dest/"output.wav"), "rb") as wav:
        pcm = wav.readframes(wav.getnframes())
    x = [int.from_bytes(pcm[i:i+3], "little", signed=True) for i in range(0, len(pcm), 3)]
    return report, x, dest


def rms(samples):
    return math.sqrt(sum(x*x for x in samples)/len(samples))


def compare(before, after):
    ref, old, baseline_path = before
    report, new, candidate_path = after
    assert report["after"]["wet_fft_job.start"] > 0
    assert report["after"]["wet_fft_failed"] == report["after"]["wet_fft_buffer"] == 0

    def diff(signal, start, end):
        return rms([signal[2*i]-signal[2*i+1] for i in range(start, end)])

    def wet_onset(signal):
        # L=2R on input, and wet is dual mono. L-2R cancels the dry tone.
        return next(i for i in range(1000, 15000) if abs(signal[2*i]-2*signal[2*i+1])>1024)

    def steady(path, data):
        start, end = 240, 15600
        rows = [json.loads(line) for line in (path/"blocks.jsonl").read_text().splitlines()]
        segment = [r for r in rows if start <= r["end"] < end]
        scale = data["ticks_per_second"]
        return dict(cpu0_irq_percent=100*sum(r["previous_irq_ticks"] for r in segment)*RATE/(scale*8*len(segment)),
                    peak_irq_us=1e6*max(r["previous_irq_ticks"] for r in segment)/scale)

    ratios = [diff(new, a, b)/diff(old, a, b) for a,b in
              [(8000, 13000), (19000, 22000), (27000, 29000), (34000, 38000),
               (44000, 45500), (51500, 52500)]]
    for actual, expected in zip(ratios, [1., .5, 0., 0., 1., 1.]):
        assert abs(actual-expected)<.025, ratios
    def tone(signal,hz):
        return abs(sum(signal[2*i]*complex(math.cos(2*math.pi*hz*i/RATE),
                                          math.sin(2*math.pi*hz*i/RATE))
                       for i in range(36500, 38900)))
    assert tone(new,220)>5*tone(new,330)
    assert wet_onset(new) < wet_onset(old)
    assert report["impulse_latency_frames"] == ref["impulse_latency_frames"]
    return dict(dry_ratios=ratios, wet_onset_frames=[wet_onset(old), wet_onset(new)],
                dry_latency_frames=report["impulse_latency_frames"],
                irq_before=steady(baseline_path,ref), irq_after=steady(candidate_path,report),
                cpu1_percent=[ref["cpu1_outside_dispatcher_percent"],report["cpu1_outside_dispatcher_percent"]],
                peak_worker_us=[r["after"]["wet.peak_ticks"]/24 for r in (ref, report)])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("before", "before_module", "modern", "legacy", "module", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    work = args.output.resolve()
    work.mkdir(parents=True, exist_ok=True)
    with wave.open(str(work/"input.wav"),"wb") as stream:
        stream.setparams((2,2,RATE,0,"NONE",""))
        audio=bytearray()
        for i in range(60000):
            f=220 if i<35500 else 330
            phase=2*math.pi*f*i/RATE
            sample=int(3300*(math.sin(phase)+.23*math.sin(3*phase))) if 620<=i<54500 else 0
            if i==64: sample=4000
            audio.extend(struct.pack("<hh",sample,sample//2))
        stream.writeframes(audio)
    with ThreadPoolExecutor(3) as pool:
        before=pool.submit(run,work,"before",args.before,args.before_module)
        modern=pool.submit(run,work,"modern",args.modern,args.module)
        legacy=pool.submit(run,work,"legacy",args.legacy,args.module)
        result={name:compare(before.result(), run_result.result())
                for name,run_result in (("Modern",modern),("Legacy",legacy))}
    (work/"summary.json").write_text(json.dumps(result,indent=2)+"\n")
    print(json.dumps(result,indent=2))


if __name__=="__main__":
    main()
