# SPDX-License-Identifier: GPL-3.0-only
"""Toggle Smart Gate through the panel with an uninterrupted NAM worker."""
import argparse
import json
import subprocess
import wave
from pathlib import Path

from dma_admission_compumulator import MODULES, ROOT
from nam import audio


def check(firmware, folder, cab, cycles):
    folder.mkdir(parents=True, exist_ok=True)
    modules = [MODULES/"NAM-DUAL.llfx"]
    if cab:
        modules.append(MODULES/"CAB-IR.llfx")
    events = [dict(frame=1000, encoder=-1)]
    spec = dict(dma="minimal", overclock="auto", modules=list(map(str, modules)),
                require_execution=[m.name for m in modules], require_cpu1_jobs=True, events=events)
    if cab:
        spec.update(ir=str(MODULES/"ir/Atlanta.llir"), parameters={"1":{"Long":0}})
    # CHAIN starts on the title. Turn back to IN and allow a full redraw after
    # each press before the next one. Vary phase relative to DMA8.
    # Allow another interval for the initial screen paint with CAB.
    for i in range(2*cycles+1):
        frame = 3000 + i*12023 + (5021 if cab and i else 0)
        events.append(dict(frame=frame, button="push", action="hold", duration=2210))
        if not i:
            events.append(dict(frame=frame+9000, encoder=1))  # LEARN → ON/OFF
        events.append(dict(frame=frame+10500, expect={"page":1, "adaptive_services":i%2,
            "fx_live.enabled":(1<<len(modules))-1, "nam_lane.misses":0}))
    with wave.open(str(folder/"di.wav"), "wb") as w:
        w.setparams((1, 3, 48000, 0, "NONE", ""))
        w.writeframes(b"".join(x.to_bytes(3, "little", signed=True) for x in audio) * ((frame+11000)//len(audio)+1))
    scenario = folder/"scenario.json"
    scenario.write_text(json.dumps(spec))
    subprocess.run([ROOT/"tools/compumulator.sh","run","--mode","strict","--firmware",firmware,
                    "--input",folder/"di.wav","--scenario",scenario,"--out",folder/"capture"],check=True)
    report = json.loads((folder/"capture/report.json").read_bytes())
    assert report["peak_dma_frames"] == report["last_dma_frames"] == 8
    assert not report["diagnostics"] and not report["dma_gap_frames"]
    assert report["after"]["nam_lane.jobs"] - report["before"]["nam_lane.jobs"] == report["blocks"]
    assert report["after"]["spl.long_on"] == 0
    for i in range(8):
        key = f"dma{i}.faults"
        assert report["after"][key] == report["before"][key], key
    for key in ["nam_lane.misses","runtime_deadline_misses","fm1_cpu1_fault.count"]:
        assert report["after"][key] == report["before"][key] == 0, key


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--cab", action="store_true")
    parser.add_argument("--cycles", type=int, default=20)
    args = parser.parse_args()
    if args.cycles < 1:
        parser.error("--cycles must be positive")
    check(args.firmware, args.output, args.cab, args.cycles)
