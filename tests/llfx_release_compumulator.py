#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the installed-module loader against real PI32 LLFX and the USB endpoint."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import struct
import subprocess
import wave

from dma_admission_compumulator import LEGACY_DELAY, MODULES, ROOT, RATE, command, status
from midi_compumulator import service_frame


def exercise(firmware, work, mode, name, modules, enabled, operations):
    events = []
    results = []
    library = set()
    for i, (op, slot, module, expected) in enumerate(operations):
        frame = 3000 + 5000*i
        path = MODULES / (module + ".llfx") if module else None
        # Keep the published 160884-byte fragmentation fixture.
        if module=="quadramaschine":
            path=ROOT/"archive/llfx/quadramaschine/v14/quadramaschine.llfx"
        if path and path.name == LEGACY_DELAY.name:
            path = LEGACY_DELAY
        if path:
            library.add(str(path))
        events.append(command(frame, op, slot, path))
        results.append(expected)
        if expected == 6:
            # Fetch the admission reason with the original transaction ID.
            token = bytes([frame//100 % 251, 2, 3, 4])
            events.append(dict(frame=frame+2000, midi=service_frame(0x48, [35,*token,7,0]).hex()))
            results.append(0)
    scenario = dict(dma=mode, modules=[str(MODULES/(m+".llfx")) for m in modules],
                    scenes=[enabled]*4, library_modules=sorted(library), events=events,
                    allow_dma_gap_frames=500, transitions=[
                        dict(start=e["frame"], end=e["frame"]+1500, allow=["masked","amp"])
                        for e in events])
    dest = work / f"{name}-{mode}"
    spec = dest.with_suffix(".json")
    spec.write_text(json.dumps(scenario))
    subprocess.run([ROOT/"tools/compumulator.sh","run","--mode","strict","--firmware",firmware,
                    "--input",work/"input.wav","--scenario",spec,"--out",dest],check=True)
    report = json.loads((dest/"report.json").read_bytes())
    replies = report["usb"]["midi_received"]
    assert [status(msg) for msg in replies] == results, (dest, [status(msg) for msg in replies])
    if 6 in results:
        detail = replies[results.index(6)+1]
        packed = sum(b << (7*i) for i,b in enumerate(detail[1:-1]))
        assert b"Wet lane occupied" in packed.to_bytes(len(detail),"little")
    assert report["after"]["fx_live.enabled"] == 1
    assert report["last_dma_frames"] == (8 if mode=="minimal" else mode)
    assert not report["late_blocks"] and not report["diagnostics"]
    for i in range(8):
        key=f"dma{i}.faults"
        assert report["before"][key] == report["after"][key]
    print("PASS",name,mode,flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    work=args.output.resolve()
    work.mkdir(parents=True,exist_ok=True)
    with wave.open(str(work/"input.wav"),"wb") as stream:
        stream.setparams((1,2,RATE,0,"NONE",""))
        stream.writeframes(struct.pack("<4h",1000,2000,-1000,-2000)*24000)
    remove=lambda slot:(10,slot,None,0)
    # Three states fill the pool. After freeing the first two, the third
    # still separates two free ranges too small for one QUADRAMASCHINE.
    cases=[
        ("fragmented",["nebelmaschine"]*3,0,[
            (7,3,"nebelmaschine",10),remove(0),remove(1),(7,0,"quadramaschine",10),
            remove(2),(7,0,"quadramaschine",0)]),
        ("two-bypassed",["nebelmaschine"]*2,0,[remove(0),remove(1),(7,0,"quadramaschine",0)]),
        ("sync-tail",["reverse-delay"],1,[remove(0),(7,0,"quadramaschine",0)]),
        ("worker",["hall"],1,[(7,1,"DIGITAL-DELAY-TEMPO",6),remove(0),
            (7,0,"DIGITAL-DELAY-TEMPO",0),(7,0,"hall",0),remove(0),
            (7,0,"DIGITAL-DELAY-TEMPO",0),(7,0,"hall",0)]),
    ]
    with ThreadPoolExecutor(4) as pool:
        jobs=[pool.submit(exercise,args.firmware.resolve(),work,mode,*case)
              for case in cases for mode in ("minimal",16)]
        for job in jobs:
            job.result()


if __name__=="__main__":
    main()
