"""Run against a paired build with its matching ELF. No physical pedal needed."""
import json
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
lib = root / "web/modules/pedal-effects-v1"
fw, out = map(Path, sys.argv[1:])
out.mkdir(parents=True, exist_ok=True)


def check(name, modules, events, **options):
    files = [mod + ".llfx" for mod in modules]
    case = dict(modules=[str(lib / f) for f in files], dma=8, overclock="off",
                events=events, require_execution=list(dict.fromkeys(files)), **options)
    path = out / (name + ".json")
    path.write_text(json.dumps(case))
    subprocess.run([root / "tools/compumulator.sh", "run", "--mode", "strict",
                    "--firmware", fw, "--scenario", path, "--out", out/name], check=True)
    r = json.loads((out/name/"report.json").read_text())
    assert r["capture_clock_mhz"] == 360 and r["peak_dma_frames"] == r["last_dma_frames"] == 8
    assert r["minimum_slack_us"] > 0 and not r["diagnostics"]
    for i in range(8):
        key = f"dma{i}.faults"
        assert r["before"][key] == r["after"][key]
    return r


platform = "PLATFORM-v1"
# Two independent instances share text. LLP reserves mapping index 8 for bypass.
events = []
for n, (control, value, delay) in enumerate([(21,127,5), (22,127,0), (22,0,5), (21,0,0)]):
    at = 1000 + 2300*n
    events.append(dict(frame=at, cc=control, value=value))
    events.append(dict(frame=at+1600, expect={"slot0.latency_frames": delay,
                                              "slot1.latency_frames": 5,
                                              "slot2.latency_frames": 0}))
r = check("live", [platform, platform, "KENTAUR"], events,
          parameters={"1": {"OVERSAMPLE": 1}}, mappings=[[21,0,11],[22,0,10]])
assert r["before"]["slot0.latency_frames"] == 0
assert r["after"]["slot0.dynamic_latency"] == 1
assert r["after"]["slot2.dynamic_latency"] == 0
# The existing NAM-only alignment is ineligible while another module adds delay.
r = check("parallel", ["NAM-DUAL", platform], [
    dict(frame=1000, cc=21, value=127),
    dict(frame=3000, expect={"slot1.latency_frames": 5, "guitar_route.align_suspended": 1}),
    dict(frame=6000, cc=21, value=0),
    dict(frame=8000, expect={"slot1.latency_frames": 0})],
    mappings=[[21,1,11]], parallel=[0,1,2,50])
for snapshot in ("before", "after"):
    assert r[snapshot]["slot0.latency_frames"] == 8
    assert r[snapshot]["guitar_route.align8"] and not r[snapshot]["guitar_route.align_suspended"]
print("PASS dynamic latency, independent instances, legacy binaries and existing NAM alignment")
