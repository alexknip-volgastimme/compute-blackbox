# SPDX-License-Identifier: GPL-3.0-only
"""Cold boot each graph on the same deterministic stereo impulse and signal."""
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
LIB = ROOT / "web/modules/pedal-effects-v1"
light = ["KENTAUR", "MISTRESS"]
pair = ["NAM-DUAL", "CAB-IR"]
chain = ["stereotool", *light, "three-band-eq", "ce-chorus", "stereotool"]
cases = dict(empty=[], light=light, nam=pair, heavy=pair+["ddly","schwarzloch"], common=chain,
             two=light, multi=chain, dry=light, aligned=["NAM-DUAL"], longcab=["CAB-IR","hall"],
             tails=["ddly","room"], full=["stereotool"]*16)
routes = dict(two=[0,1,2,50], multi=[1,3,5,37], dry=[0,2,2,50], aligned=[0,1,1,100],
              longcab=[0,1,2,50], tails=[0,1,2,65], full=[1,8,15,50])

def run(job):
    name, mode, usb, rate = job
    label = f"{name}-{mode}" + (f"-{usb}-{rate}" if usb else "")
    target = out / label
    modules = cases[name]
    mask = (1 << len(modules))-1
    expect = {"fx_live.enabled":mask, "llp_missing":0, "fx_live.parallel":int(name in routes)}
    spec = dict(dma=mode, modules=[str(LIB/(m+".llfx")) for m in modules],
                events=[dict(frame=128, expect=expect)], require_execution=list(dict.fromkeys(m+".llfx" for m in modules)))
    if name in ("light","common","two","multi","dry","full"):
        spec["slot0_warmup_frames"]=51200
    if name in routes:
        spec["parallel"] = True if baseline else routes[name]
    if "CAB-IR" in modules:
        long_cab = int(name=="longcab")
        slot = str(modules.index("CAB-IR"))
        spec.update(ir=str(LIB/"ir/Atlanta.llir"), parameters={slot:{"Long":long_cab}})
        expect.update({"spl.bound":1,"spl.long_on":long_cab})
    if name=="tails":
        spec["scenes"]=[3,0,3,3]
        spec["events"] += [dict(frame=3000,scene=1),dict(frame=4500,expect={"fx_live.enabled":0}),
                           dict(frame=7000,scene=0),dict(frame=8500,expect={"fx_live.enabled":3})]
    script = target.with_suffix(".json")
    script.write_text(json.dumps(spec))
    args = [ROOT/"tools/compumulator.sh","run","--mode","strict","--firmware",fw,"--scenario",script,"--out",target]
    if usb:
        args.extend(["--usb-rate",str(rate)])
        if usb!="out": args.append("--usb-capture")
        if usb!="in": args.append("--usb-playback")
    with target.with_suffix(".log").open("w") as log:
        rc=subprocess.run(args,stdout=log,stderr=subprocess.STDOUT).returncode
    print(label,rc,flush=True)
    if rc: return label
    verify(job,target)
    if name=="heavy": differential(fw,target)
    return None

def verify(job,target):
    name, mode, usb, rate = job
    label=target.name
    spec=json.loads(target.with_suffix(".json").read_text())
    d=json.loads((target/"report.json").read_text())
    assert not d["diagnostics"], (label,d["diagnostics"])
    assert d["capture_clock_mhz"]==d["clock_mhz"]==360
    assert d["minimum_slack_us"]>0 and not any(d[k] for k in ("late_blocks","dma_gap_frames","overwritten_blocks","masked_blocks"))
    assert mode=="minimal" or mode==d["last_dma_frames"]
    for k in ("wet.misses","spl.misses","nam_lane.misses","fm1_cpu1_fault.count","runtime_deadline_misses",*(f"dma{i}.faults" for i in range(8))):
        assert d["after"][k]==d["before"][k],(label,k)
    assert d["before"]["spl.drops"] == d["after"]["spl.drops"]
    if usb:
        # The host rate field describes capture only. Check both device endpoints.
        if usb!="out": assert d["usb"]["rate"] == d["after"]["usb_audio.capture.rate"] == rate
        if usb!="in": assert d["after"]["usb_audio.playback.rate"] == rate
        assert not d["usb"]["underruns"] and not d["usb"]["out_lost"]
        if usb!="out": assert d["usb"]["packets"]>0
        if usb!="in": assert d["usb"]["out_packets"]>0
    if name=="longcab":
        assert d["after"]["spl.sequence"] > d["before"]["spl.sequence"]
        assert d["after"]["wet.submitted"] > d["before"]["wet.submitted"]
    if name=="full":
        assert d["impulse_latency_frames"]==2*d["last_dma_frames"]
    if name=="aligned":
        assert d["impulse_latency_frames"] == 2*d["last_dma_frames"]+8
    if "slot0_warmup_frames" in spec:
        assert d["before"]["slot0.budget_frames"]==spec["slot0_warmup_frames"]
    if not baseline and name not in routes:
        ref=json.loads((Path(sys.argv[3])/label/"report.json").read_text())
        for key in ("output_sha256", "last_dma_frames", "peak_dma_frames", "impulse_latency_frames"):
            assert ref[key] == d[key], (label, key)

def differential(firmware,target):
    """Measure the impulse over the heavy chain's nonzero background."""
    sys.path.insert(0,str(ROOT/"tools/compumulator"))
    import pcm
    reference=target/"no-impulse"
    signal=pcm.read(target/"input.wav")
    assert signal[128]==signal[129]==1600000
    signal[128]=signal[129]=0
    pcm.wav(target/"reference.wav",signal)
    subprocess.run([ROOT/"tools/compumulator.sh","run","--mode","strict",
                    "--firmware",firmware,"--scenario",target.with_suffix(".json"),
                    "--input",target/"reference.wav","--out",reference],check=True)
    a=pcm.read(target/"output.wav")
    b=pcm.read(reference/"output.wav")
    latency=next(i//2-64 for i in range(128,960) if abs(a[i]-b[i])>=1024)
    print(target.name,"differential latency",latency)
    (target/"latency.txt").write_text(str(latency))
    if not baseline:
        assert latency==int((Path(sys.argv[3])/target.name/"latency.txt").read_text())

def live():
    """Replay the same boot for each new revision-dependent USB-MIDI edit."""
    import struct
    from midi_compumulator import service_frame
    from dma_admission_compumulator import status

    def send(frame, op, index, payload=b""):
        body = struct.pack("<BIH", op, frame, index) + payload
        return dict(frame=frame, midi=service_frame(0x48, list(body)).hex())

    events = []
    for step, payload in enumerate(([1,0,1,2,50], [1,0,1,2,100], [0], None)):
        label = "live-" + str(step)
        spec = dict(dma=16, modules=[str(LIB/(m+".llfx")) for m in light],
                    events=events+[send(1000+step*3000,35,8)])
        script = out / (label+".json")
        script.write_text(json.dumps(spec))
        dest = out / label
        subprocess.run([ROOT/"tools/compumulator.sh","run","--mode","strict",
                        "--firmware",fw,"--scenario",script,"--out",dest],check=True)
        report = json.loads((dest/"report.json").read_text())
        replies = report["usb"]["midi_received"]
        assert list(map(status,replies)) == [0]*(step+1)
        assert not report["diagnostics"] and report["last_dma_frames"] == 16
        msg = replies[-1]
        wire = sum(x << (7*i) for i,x in enumerate(msg[1:-1])).to_bytes(256, "little")
        assert wire[6] == 35 and wire[13] == 0
        state = wire[14:]
        assert state[18] == (129 if step in (1,2) else 128)
        assert state[52] == (100 if step == 2 else 50)
        if payload:
            events.append(send(1000+step*3000,38,6,state[:4]+bytes(payload)))
    print("PASS live Split, Balance and Remove over USB MIDI")


if __name__=="__main__":
    fw=Path(sys.argv[1]).resolve()
    out=Path(sys.argv[2]).resolve()
    out.mkdir(parents=True,exist_ok=True)
    baseline=len(sys.argv)==3
    jobs=[(n,m,None,0) for n in cases if not baseline or n not in routes or n=="two"
          for m in ("minimal",8,16) if not (n=="heavy" and m==8)]
    jobs += [("two",16,u,r) for u in ("in","out","duplex") for r in (44100,48000)]
    if not baseline:
        jobs += [("two",8,u,r) for u in ("in","out","duplex") for r in (44100,48000)]
        jobs += [("longcab",m,"duplex",48000) for m in (8,16)]
    with ThreadPoolExecutor(3) as pool:
        futures=[pool.submit(run,job) for job in jobs]
        failures=list(filter(None,(f.result() for f in futures)))
    assert not failures,failures
    if not baseline: live()
