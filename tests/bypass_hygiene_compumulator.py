#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare DSP history, seams and IRQ timing on packaged PI32 firmware."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import math
from pathlib import Path
import struct
import subprocess
import wave

from dma_admission_compumulator import LEGACY_DELAY, MODULES, ROOT, RATE

OFF, ON = 17344, 23680
DURATION = RATE


def render(firmware, work, name, spec, signal, usb):
    dest = work / name
    config = dest.with_suffix(".json")
    config.write_text(json.dumps(spec))
    args = [ROOT / "tools/compumulator.sh", "run", "--mode", "strict", "--firmware", firmware,
            "--input", work / (signal + ".wav"), "--scenario", config, "--out", dest]
    if usb:
        args += ["--usb-capture", "--usb-playback"]
    subprocess.run(args, check=True)
    report = json.loads((dest / "report.json").read_bytes())
    with wave.open(str(dest / "output.wav")) as audio:
        assert audio.getsampwidth() == 3 and audio.getnchannels() == 2
        data = audio.readframes(audio.getnframes())
    samples = [int.from_bytes(data[i:i+3], "little", signed=True) for i in range(0, len(data), 6)]
    assert not report["late_blocks"] and not report["diagnostics"]
    for i in range(8):
        key = f"dma{i}.faults"
        assert report["before"][key] == report["after"][key]
    assert report["before"]["wet.misses"] == report["after"]["wet.misses"]
    if usb:
        assert report["usb"]["packets"] and report["usb"]["out_packets"]
    return samples, report


def cc(frame, enabled):
    return dict(frame=frame, cc=21, value=127 if enabled else 0)


def peak(samples, start, end):
    return max(abs(v) for v in samples[start:end])


def step(samples, frame):
    return max(abs(samples[i] - samples[i-1]) for i in range(frame-32, frame+320))


def check(firmware, work, tag, name, spec, signal, usb=False):
    audio, report = render(firmware, work, tag+"-"+name, spec, signal, usb)
    stale = peak(audio, ON+256, ON+4800)
    seam = step(audio, OFF)
    print(tag, name, "DMA", report["last_dma_frames"], "IRQ µs", round(report["irq_peak_us"], 2),
          "slack µs", round(report["minimum_slack_us"], 2),
          "CPU0 IRQ %", round(report["cpu0_irq_percent"], 2), "post-enable peak", stale,
          "bypass edge", seam, flush=True)
    if tag == "after":
        if name in ("nebel", "frozen", "parallel", "wet-off", "wet-rapid", "reverse-off"):
            assert stale <= 2, (name,stale)
        if name in ("wet-on", "reverse-on"):
            assert stale > 20, (name,stale)
        expected = 8 if spec["dma"] == "minimal" else spec["dma"]
        assert report["last_dma_frames"] == expected
        assert report["after"]["fx_live.enabled"] == spec["scenes"][0]
    return audio


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--modules", type=Path, default=MODULES)
    args = parser.parse_args()
    work = args.output.resolve()
    work.mkdir(parents=True, exist_ok=True)
    for name in ("burst", "sustained", "impulse"):
        with wave.open(str(work/(name+".wav")), "wb") as stream:
            stream.setparams((1,2,RATE,0,"NONE",""))
            if name == "impulse":
                values = [0]*DURATION
                values[4096] = 10000
            else:
                end = OFF-256 if name=="burst" else DURATION
                values = [round(7000*math.sin(2*math.pi*i/233)) if i<end else 0 for i in range(DURATION)]
            stream.writeframes(struct.pack(f"<{DURATION}h", *values))

    def module_path(name):
        path = args.modules.resolve() / (name + ".llfx")
        if path.name == LEGACY_DELAY.name and not path.exists():
            return LEGACY_DELAY
        return path

    def case(name, files, parameters, dma="minimal", on=1, **rest):
        spec = dict(modules=[str(module_path(f)) for f in files], dma=dma, parameters=parameters,
                    mappings=[[21,0,8]], scenes=[on, on&~1, on, on], events=[cc(OFF,False), cc(ON,True)])
        spec.update(rest)
        return name,spec

    nebel = {"POSITION": 200, "DRY": 0}
    reverse = {"TIME": 500}
    cases = [
        (*case("nebel",["nebelmaschine"],{"0":nebel}), "burst", False),
        (*case("frozen",["nebelmaschine"],{"0":nebel},mappings=[[21,0,8],[22,0,11]],
               events=[dict(frame=OFF-1024,cc=22,value=127),cc(OFF,False),cc(ON,True)]), "burst", False),
        (*case("parallel",["nebelmaschine","computressor"],{"0":nebel},16,3,parallel=True,
               events=[dict(frame=OFF,scene=1),dict(frame=ON,scene=0)]), "burst", False),
        (*case("wet-off",["DIGITAL-DELAY-TEMPO"],{"0":{"TIME":500,"TAILS":0}}), "burst", False),
        (*case("wet-on",["DIGITAL-DELAY-TEMPO"],{"0":{"TIME":500,"TAILS":1}},16), "burst", False),
        (*case("wet-rapid",["DIGITAL-DELAY-TEMPO"],{"0":{"TIME":500,"TAILS":0}},16,
               events=[cc(OFF+i*80,i%2) for i in range(12)]), "burst", False),
        (*case("reverse-off",["reverse-delay"],{"0":dict(reverse,TAILS=0)},16), "burst", False),
        (*case("reverse-on",["reverse-delay"],{"0":dict(reverse,TAILS=1)},16), "burst", False),
        (*case("usb-rapid",["computressor"],{},events=[cc(OFF+i*96,i%2) for i in range(12)]), "sustained", True),
        (*case("seam",["nebelmaschine"],{"0":nebel}), "sustained", False),
        (*case("latency",[],{}, on=0, events=[], mappings=[]), "impulse", False),
    ]
    with ThreadPoolExecutor(4) as pool:
        jobs = {name:[pool.submit(check, fw.resolve(), work, tag, name, spec, signal, usb)
                      for tag,fw in (("before",args.baseline),("after",args.firmware))]
                for name,spec,signal,usb in cases}
        for name, pair in jobs.items():
            before, after = [job.result() for job in pair]
            if name == "seam":
                assert step(after,OFF) < step(before,OFF)
            if name == "nebel":
                assert peak(before, ON+256, ON+4800) > 20
            if name == "latency":
                first = lambda audio:next(i for i,v in enumerate(audio) if abs(v)>2)
                assert first(before)==first(after)
                print("dry impulse frame",first(after),flush=True)


if __name__ == "__main__":
    main()
