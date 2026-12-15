#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the RITMIK timing matrix and representative chains on real PI32 images."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import itertools
import json
from pathlib import Path
import shutil
import struct
import subprocess
import wave

from ritmik_amp import ARCHIVE, PACKAGE

ROOT = Path(__file__).resolve().parents[1]
LIBRARY = ROOT/"web/modules/pedal-effects-v1"

BASE = ARCHIVE.resolve()


def path(name):
    return str(LIBRARY/(name+".llfx"))


def cases(work):
    candidate=work/"ritmik-amp.llfx"
    for dma, clock in itertools.product((8,16),(360,396)):
        for channel, mode in itertools.product(range(5),range(3)):
            yield (f"v7-{channel}-{mode}-{dma}-{clock}", dma, clock, [candidate],
                   {0:{"CHANNEL":channel,"MODE":mode,"BOOST":100,"GAIN":100,
                       "MASTER":100,"PRESENCE":100,"RESONANCE":100}}, {})
        for channel in range(4):
            yield (f"v6-{channel}-{dma}-{clock}",dma,clock,[BASE],
                   {0:{"CHANNEL":channel,"GAIN":100,"PRESENCE":100}}, {})
    for mode in range(3):
        yield (f"boost-zero-{mode}",8,360,[candidate],{0:{"CHANNEL":4,"MODE":mode,"GAIN":100,
               "MASTER":100,"PRESENCE":100,"RESONANCE":100}}, {})

    cab=path("CAB-IR")
    kentaur=path("KENTAUR")
    heavy=path("schwarzloch")
    compressor=path("computressor")
    chorus=path("chorus-ensemble")
    delay=path("ddly")
    reverb=path("cathedral")
    for revision, amp, channel in (("v6",BASE,3),("v7",candidate,4)):
        for name, modules, slot, cab_slot, long_ir, duplex in (
                ("cab-short",[amp,cab],0,1,0,False),
                ("cab-long",[amp,cab],0,1,1,False),
                ("kentaur",[kentaur,amp,cab],1,2,1,False),
                ("full",[compressor,amp,cab,chorus,delay,reverb],1,2,1,True),
                ("heavy",[kentaur,amp,cab,heavy],1,2,1,True)):
            controls={"CHANNEL":channel,"GAIN":75}
            if revision=="v7": controls.update(BOOST=100,MASTER=80)
            parameters={slot:controls,cab_slot:{"Long":long_ir}}
            scene_mask=(1<<len(modules))-1
            events=[dict(frame=128,expect={"spl.bound":1,"spl.long_on":long_ir})]
            extra=dict(ir=str(LIBRARY/"ir/Atlanta.llir"),events=events,chain=True,duplex=duplex)
            if duplex:
                extra.update(mappings=[[21,slot,1]],scenes=[scene_mask,scene_mask^(1<<slot),scene_mask,scene_mask])
                events.extend([dict(frame=4608,cc=21,value=115),
                               dict(frame=5376,expect={f"slot{slot}.param_byte1":91}),
                               dict(frame=8192,scene=1),
                               dict(frame=9216,expect={"fx_live.enabled":scene_mask^(1<<slot)}),
                               dict(frame=14080,scene=0),
                               dict(frame=15104,expect={"fx_live.enabled":scene_mask})])
            for dma in (8,"minimal"):
                yield (f"{revision}-{name}-{dma}",dma,360,modules,parameters,extra)
    yield ("stomp-amp", "minimal", 360, [candidate,candidate],
           {0:{"CHANNEL":2,"MODE":2,"BOOST":50},1:{"CHANNEL":4,"BOOST":100}}, {"chain":True})
    mappings=[[cc,0,bit,"stable"] for cc,bit in zip(range(21,29),(0,72,8,80,88,16,24,32))]
    events=[]
    for frame, setting in ((12032,(0,0,96,0,96,112,25,100)),
                           (48000,(127,64,127,64,0,127,127,127)),
                           (96000,(96,127,40,127,127,4,50,24)),
                           (144000,(127,0,127,127,127,127,127,127))):
        events.extend(dict(frame=frame+16*i,cc=21+i,value=value) for i,value in enumerate(setting))
    yield ("automation", "minimal", 360, [candidate], {0:{"CHANNEL":4,"BOOST":100,"GAIN":100}},
           {"long":True,"duplex":True,"mappings":mappings,"events":events})


def run(firmware, work, case):
    name,dma,clock,modules,parameters,extra=case
    extra=dict(extra)
    clip=work/("long.wav" if extra.pop("long",False) else "chain.wav" if extra.pop("chain",False) else "matrix.wav")
    duplex=extra.pop("duplex",False)
    scenario=dict(dma=dma,parameters=parameters,latency_impulse_frame=64,
                  require_execution=[Path(p).name for p in dict.fromkeys(modules)],**extra)
    scenario.setdefault("events",[]).insert(0,dict(frame=64,expect={"fx_live.enabled":(1<<len(modules))-1,"llp_missing":0}))
    dest=work/name
    spec=dest.with_suffix(".json")
    spec.write_text(json.dumps(scenario))
    cmd=[ROOT/"tools/compumulator.sh","run","--mode","strict","--firmware",firmware,
         "--input",clip,"--scenario",spec,"--out",dest,"--mhz",str(clock)]
    for p in modules:
        cmd.extend(["--module",p])
    if duplex:
        cmd.extend(["--usb-capture","--usb-playback"])
    with dest.with_suffix(".log").open("w") as log:
        result=subprocess.run(cmd,stdout=log,stderr=subprocess.STDOUT)
    if result.returncode:
        return name, f"COMPUMULATOR returned {result.returncode}"
    report=json.loads((dest/"report.json").read_bytes())
    alone=modules==[work/"ritmik-amp.llfx"]
    return name, check_report(report,dma,clock,duplex,alone)


def check_report(report,dma,clock,duplex,alone):
    expected=8 if dma=="minimal" else dma
    if report["peak_dma_frames"]!=expected or report["last_dma_frames"]!=expected:
        return "unexpected DMA escalation"
    if report["capture_clock_mhz"]!=clock or report["clock_mhz"]!=clock:
        return "unexpected clock"
    if report["diagnostics"]:
        return report["diagnostics"][0]["reason"]
    for key in [*(f"dma{i}.faults" for i in range(8)),"runtime_deadline_misses",
                "spl.misses","wet.misses","fm1_cpu1_fault.count"]:
        if report["after"][key]!=report["before"][key]:
            return f"counter changed: {key}"
    if duplex and (not report["usb"]["packets"] or report["usb"]["out_lost"]):
        return "USB transfer incomplete"
    if alone:
        # USB duplex itself schedules CPU1 filter jobs. The DSP lane counters
        # distinguish those from a CPU1 reservation or job by an effect.
        for key in ("wet.submitted","spl.bound","nam_lane.jobs"):
            if report["after"][key]:
                return f"unexpected CPU1 effect work: {key}"
        if not duplex and report["after"]["fm1_cpu1_mb.jobs"]!=report["before"]["fm1_cpu1_mb.jobs"]:
            return "unexpected CPU1 jobs"
    return None


def make_input(work, di):
    prefix=bytearray(4096*2)
    struct.pack_into("<h",prefix,64*2,8192)
    clip=subprocess.check_output(["ffmpeg","-v","error","-i",di,"-af","aresample=48000,atrim=end_sample=96000",
                                  "-ac","1","-f","s16le","-"])
    for name,payload in (("matrix",prefix+clip[:1024*2]),("chain",prefix+clip),("long",prefix+clip*4)):
        with wave.open(str(work/(name+".wav")),"wb") as w:
            w.setparams((1,2,48000,0,"NONE",""))
            w.writeframes(payload)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware",type=Path,help="FWSC beside matching compute.elf")
    parser.add_argument("di",type=Path)
    parser.add_argument("out",type=Path)
    parser.add_argument("--jobs",type=int,default=4)
    parser.add_argument("--case",action="append",help="run cases with these name prefixes")
    args=parser.parse_args()
    work=args.out.resolve()
    work.mkdir(parents=True,exist_ok=True)
    make_input(work,args.di)
    shutil.copyfile(PACKAGE,work/"ritmik-amp.llfx")
    selected=[case for case in cases(work) if not args.case or case[0].startswith(tuple(args.case))]
    if not selected:
        parser.error("no matching cases")
    with ThreadPoolExecutor(args.jobs) as pool:
        results=list(pool.map(lambda case:run(args.firmware.resolve(),work,case),selected))
    for name, error in results:
        print(name,error or "PASS",flush=True)
    return int(any(error for _,error in results))


if __name__=="__main__":
    raise SystemExit(main())
