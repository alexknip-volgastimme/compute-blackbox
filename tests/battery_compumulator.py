#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the panel ADC scheduler with DSP, CPU1 wet jobs and USB MIDI."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import wave

from dma_admission_compumulator import MODULES, ROOT, RATE, status
from midi_compumulator import service_frame


def exercise(firmware, work, mode, baseline=False):
    name = f"{'before' if baseline else 'after'}-{mode}"
    dest = work / name
    spec = dest.with_suffix(".json")
    files = (MODULES / "KENTAUR.llfx", ROOT / "archive/llfx/ritmik-amp/RITMIK-AMP-v6.llfx",
             MODULES / "hall.llfx")
    events = [dict(frame=1000, battery_adc=620), dict(frame=20000, master_adc=870)]
    for i, frame in enumerate((22000, 23600, 25700, 119000, 122000), 1):
        events.append(dict(frame=frame, midi=service_frame(0x48, [9,i,0,0,0,0,0]).hex()))
    events += [dict(frame=24300, button="dly", action="hold", duration=2100),
               dict(frame=120000, master_adc=600)]
    if not baseline:
        events.extend([dict(frame=25500, expect={"analog_key":256}),
                       dict(frame=29000, expect={"analog_key":0})])
    spec.write_text(json.dumps(dict(dma=mode, modules=[str(f) for f in files],
                                    events=events, require_cpu1_jobs=True)))
    subprocess.run([ROOT/"tools/compumulator.sh","run","--mode","strict","--firmware",firmware,
                    "--input",work/"input.wav","--scenario",spec,"--out",dest],check=True)
    report = json.loads((dest/"report.json").read_bytes())
    assert report["last_dma_frames"] == (8 if mode=="minimal" else mode)
    assert [status(msg) for msg in report["usb"]["midi_received"]]==[0]*5
    assert not report["late_blocks"] and not report["diagnostics"]
    before, after = report["before"],report["after"]
    for i in range(8):
        for counter in ("faults","stalls"):
            key=f"dma{i}.{counter}"
            assert before[key]==after[key],key
    assert before["wet.misses"]==after["wet.misses"]
    if not baseline:
        assert 0<after["battery"]<=100
    timing = [after.get(k,0)/24 for k in ("foreground_max_ticks","adc_max_ticks")]
    print(name, "DMA", report["last_dma_frames"], "peak IRQ", report["irq_peak_us"],
          "CPU0 IRQ",report["cpu0_irq_percent"],"CPU1 scheduled",report["cpu1_scheduled_percent"],
          "foreground/ADC max µs",timing,"battery",after.get("battery"),flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware",type=Path)
    parser.add_argument("input",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--baseline",type=Path)
    args=parser.parse_args()
    work=args.output.resolve()
    work.mkdir(parents=True,exist_ok=True)
    with wave.open(str(args.input)) as source, wave.open(str(work/"input.wav"),"wb") as target:
        assert source.getframerate()==RATE
        samples=source.readframes(source.getnframes())
        target.setparams(source.getparams())
        target.writeframes(samples*2)
    with ThreadPoolExecutor(4) as pool:
        jobs=[pool.submit(exercise,args.firmware.resolve(),work,mode) for mode in ("minimal",8,16)]
        if args.baseline:
            jobs.append(pool.submit(exercise,args.baseline.resolve(),work,"minimal",True))
        for job in jobs:
            job.result()


if __name__=="__main__":
    main()
