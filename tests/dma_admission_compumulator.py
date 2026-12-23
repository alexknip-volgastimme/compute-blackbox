#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Exercise real module publication, measurement and rollback on PI32."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import math
from pathlib import Path
import struct
import subprocess
import wave

from midi_compumulator import service_frame

ROOT = Path(__file__).resolve().parents[1]
MODULES = ROOT / "web/modules/pedal-effects-v1"
RATE = 48000
LEGACY_DELAY = ROOT / "archive/llfx/digital-delay/DIGITAL-DELAY-TEMPO.llfx"


def fixture(work, name, test, ident):
    manifest = work / (name + ".json")
    manifest.write_text(json.dumps(dict(id=ident, version=1, name=name,
        state_bytes=4, latency_frames=0,
        parameters=[dict(name="Stress", min=0, max=1, default=0, step=1)])))
    target = manifest.with_suffix(".llfx")
    subprocess.run(["python3", ROOT/"sdk/llfx/build.py", manifest,
                    ROOT/"tests/fixtures/dma-admission/probe.c", target,
                    "-D", f"LLFX_TEST_OVERLOAD={test}"], check=True)
    return target


def command(frame, op, slot, effect=None, parallel=False):
    if op == 7:
        ident = struct.unpack_from("<I", effect.read_bytes(), 12)[0]
        payload = struct.pack("<IIBB", ident, 1, slot, int(parallel))
        slot = 0
    else:
        payload = b""
    body = [op, frame//100 % 251, 2, 3, 4, slot, 0, *payload]
    return dict(frame=frame, midi=service_frame(0x48, body).hex())


def status(message):
    unpacked = sum(byte << (7*i) for i, byte in enumerate(message[1:-1]))
    return (unpacked >> (8*13)) & 255


def run(work, firmware, source, name, modules, library, dma, events,
        windows, results, outcome, mask, *, usb=False, injected_fault=False, scenes=None, mappings=(), trial_dma=128, final_dma=None, parallel=None):
    dest = work / name
    scenario = dest.with_suffix(".json")
    spec = dict(dma=dma, mappings=mappings, modules=list(map(str, modules)), library_modules=list(map(str, library)),
                events=events, allow_dma_gap_frames=500, transitions=[
                    dict(start=start, end=end, allow=["masked","amp"]) for start,end in windows])
    if parallel:
        spec["parallel"] = parallel
    if scenes:
        spec["scenes"] = scenes
    scenario.write_text(json.dumps(spec))
    args = [ROOT/"tools/compumulator.sh","run","--mode","strict","--firmware",firmware,
            "--input",source,"--scenario",scenario,"--out",dest]
    if usb:
        args += ["--usb-capture","--usb-playback"]
    execution = subprocess.run(args)
    report = json.loads((dest/"report.json").read_bytes())
    after = report["after"]
    if parallel:
        assert report["before"]["fx_live.parallel"] == after["fx_live.parallel"] == 1
    attempts, result = outcome
    assert after["dma_admission.attempts"] == attempts, (name,after)
    assert after["dma_admission.result"] == result
    assert after["fx_live.enabled"] == mask
    assert [status(msg) for msg in report["usb"]["midi_received"]] == results
    assert report["last_dma_frames"] == (final_dma or (8 if dma == "minimal" else dma))
    if injected_fault:
        assert execution.returncode == 1 and (after["dma_admission.faults"] or report["late_blocks"])
        if final_dma is None:
            assert report["before"]["slot1.crc"] == after["slot1.crc"]
            assert report["before"]["slot1.state"] == after["slot1.state"]
        else:
            assert after["dma_admission.selected"]==final_dma
        for item in report["diagnostics"]:
            frame = item["frame"]
            assert windows[0][0] <= frame < windows[0][1], item
    else:
        execution.check_returncode()
        assert not report["late_blocks"] and not after["dma_admission.faults"]
    if result == 7:
        assert after["dma_admission.selected"] == after["dma_admission.frames"] == 8
        assert after["dma_admission.blocks"] >= 6144//8
        assert 0 < after["dma_admission.peak"] <= after["dma_admission.interval"] * .90
        with (dest/"blocks.jsonl").open() as blocks:
            sizes = {row["frames"] for row in map(json.loads, blocks) if not row["amp"]}
        assert {n for n in (8,16,32,64,128) if n <= trial_dma} <= sizes
    print("PASS",name,flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    work = args.output.resolve()
    work.mkdir(parents=True)
    fit = fixture(work, "FIT", 0, "0x444d4101")
    floor16 = fixture(work, "FLOOR16", 2, "0x444d4103")
    smallfit = fixture(work, "SMALLFIT", 3, "0x444d4104")
    overload = fixture(work, "OVERLOAD", 1, "0x444d4102")
    comp, octave, quad, stimm = [MODULES/name for name in
        ("computressor.llfx","poly-octave.llfx","quadramaschine.llfx","sc-02maschine.llfx")]
    source = work / "input.wav"
    with wave.open(str(source),"wb") as stream:
        stream.setparams((1,2,RATE,0,"NONE",""))
        period = [round(4500*math.sin(2*math.pi*i/240)) for i in range(240)]
        stream.writeframes(struct.pack("<240h",*period)*1200)
    start = 5000
    mute = [(start,start+25000)]
    def test(name, *values, **kwargs):
        run(work,args.firmware.resolve(),source,name,*values,**kwargs)
    with ThreadPoolExecutor(4) as pool:
        jobs = [
            pool.submit(test,"light-edit",[comp],[stimm],"minimal",
                        [command(start,7,1,stimm),command(40000,10,1),command(44000,7,1,stimm)],
                        [(at,at+2500) for at in (start,40000,44000)],[0,0,0],(0,0),3),
            pool.submit(test,"octave-quad",[comp,octave,stimm],[quad],"minimal",
                        [command(start,7,1,quad)],mute,[0],(0,0),7),
            pool.submit(test,"bounded-probe",[comp],[fit],"minimal",[command(start,7,1,fit)],
                        [(start,110000)],[0],(1,7),3),
            pool.submit(test,"remove-with-probe",[comp],[fit],"minimal",
                        [command(start,7,1,fit),command(130000,10,0)],
                        [(start,110000),(130000,235000)],[0,0],(2,7),2),
            pool.submit(test,"bypass-probe",[comp,fit],[],"minimal",
                        [dict(frame=f,cc=21,value=v) for f,v in ((5000,127),(120000,0),(140000,127))],
                        [(5000,110000)],[],(1,7),3,scenes=[1,3,1,3],mappings=[[21,1,8]]),
            pool.submit(test,"smaller-fault",[comp],[floor16],"minimal",
                        [command(start,7,1,floor16),
                         dict(frame=120000,expect={"dma_recovery.pending":1})],[(start,110000)],[0],(1,4),3,
                        final_dma=16,injected_fault=True),
            pool.submit(test,"larger-fault-smaller-fit",[comp],[smallfit],"minimal",
                        [command(start,7,1,smallfit)],[(start,110000)],[0],(1,7),3,
                        final_dma=8,injected_fault=True),
            pool.submit(test,"reject-overload",[comp,octave],[overload],"minimal",
                        [command(start,7,1,overload)],[(start,110000)],[6],(1,4),3,injected_fault=True),
            pool.submit(test,"reject-parallel",[comp,octave],[overload],"minimal",
                        [command(start,7,1,overload,parallel=True)],[(start,110000)],[6],(1,4),3,
                        injected_fault=True,parallel=[0,1,2,37]),
            pool.submit(test,"wet-probe",[LEGACY_DELAY],[fit],
                        "minimal",[command(start,7,1,fit)],[(start,110000)],
                        [0],(1,7),3,trial_dma=64),
            pool.submit(test,"fixed",[comp],[fit],16,[command(start,7,1,fit)],
                        mute,[0],(0,0),3),
            pool.submit(test,"usb-scenes",[comp,octave],[],"minimal",
                        [dict(frame=10000,scene=1),dict(frame=24000,scene=0)],
                        [],[],(0,0),3,usb=True,scenes=[3,1,3,3]),
        ]
        for job in jobs:
            job.result()


if __name__ == "__main__":
    main()
