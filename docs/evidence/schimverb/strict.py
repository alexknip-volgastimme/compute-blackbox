"""Run SCHIMVERB in strict mode with a matching firmware and ELF."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import sys
import tempfile

bank = Path("web/modules/pedal-effects-v1").resolve()
build = Path("build/schimverb").resolve()
build.mkdir(parents=True, exist_ok=True)
out = Path(tempfile.mkdtemp(dir=build))
fw = Path(sys.argv[1]).resolve()
packages = {name: build / name / "schimverb.llfx" for name in ("sola", "f3")}
if len(sys.argv) == 4:
    packages = {"v1": Path(sys.argv[2]).resolve(), "v2": Path(sys.argv[3]).resolve()}
print(out, flush=True)


def run(case):
    variant, mode, chain, action = case
    name = f"{variant}-{mode}-{'chain' if chain else 'solo'}-{action}"
    modules = [bank / "NAM-DUAL.llfx", bank / "CAB-IR.llfx"] if chain else []
    slot = len(modules)
    modules.append(packages[variant])
    mask = (1 << len(modules)) - 1
    expect = {"fx_live.enabled": mask, "llp_missing": 0}
    params = {}
    spec = dict(dma=mode, modules=list(map(str, modules)), parameters={str(slot): params},
                events=[dict(frame=128, expect=expect)], require_execution=[p.name for p in modules])
    if chain:
        spec.update(ir=str(bank / "ir/Atlanta.llir"), require_cpu1_jobs=True)
        spec["parameters"]["1"] = {"Long": 0}
        expect.update({"spl.bound": 1, "spl.long_on": 0})
    if action == "edits":
        params.update(DECAY=100, SIZE=100, TONE=100, SHIMMER=100,
                      **{"MOD DEPTH": 100, "MOD RATE": 100, "PRE-DELAY": 125})
        spec["mappings"] = [[20+i, slot, i] for i in range(5)]
        changes = [(1056,21,0), (1200,23,0), (2500,22,0), (3200,24,0), (4600,24,127),
                   (5600,23,37), (6400,21,90), (7000,23,100), (8000,23,127), (9500,20,0)]
        spec["events"] += [dict(frame=f, cc=c, value=v) for f,c,v in changes]
    elif action in ("cut", "tails"):
        params.update(TAILS=int(action == "tails"), DRY=0, WET=61, **{"PRE-DELAY": 0})
        spec["scenes"] = [1, 0, 1, 1]
        # After the 12,000-frame pluck the bypass input is silent. Verify
        # actual spillover independently of the scene's enabled mask.
        spec["tail_frames"] = 8000
        level = {"min_rms": 500} if action == "tails" else {"max_peak": 32}
        spec["pcm"] = [dict(start=14500, end=19500, **level)]
        spec["events"] += [dict(frame=5000, scene=1), dict(frame=8500, expect={"fx_live.enabled": 0})]
    elif action == "off":
        params["SHIMMER"] = 0
    elif action == "zero":
        params["PITCH"] = 12
    path = out / name
    config = path.with_suffix(".json")
    config.write_text(json.dumps(spec))
    subprocess.run(["tools/compumulator.sh", "run", "--firmware", fw, "--mode", "strict",
                    "--mhz", "360", "--warmup-ms", "1500", "--scenario", config,
                    "--out", path], check=True)
    r = json.loads((path / "report.json").read_bytes())
    assert r["clock_mhz"] == r["capture_clock_mhz"] == 360
    assert r["last_dma_frames"] == r["peak_dma_frames"] == 8
    assert r["minimum_slack_us"] > 0 and r["peak_pcm24"] > 0
    assert not any(r[k] for k in ("failure", "diagnostics", "masked_blocks", "late_blocks",
                                  "overwritten_blocks", "dma_gap_frames"))
    for k in ("runtime_deadline_misses", "nam_lane.misses", "spl.misses", "wet.misses",
              "spl.drops", "spl.overruns", "fm1_cpu1_fault.count"):
        assert r["before"][k] == r["after"][k], (name, k)
    if action == "edits" and not chain:
        assert r["after"]["slot0.param_byte1"] == 71
    return [name, *(round(r[k], 3) for k in ("cpu0_irq_percent", "cpu1_scheduled_percent",
                                              "irq_peak_us", "minimum_slack_us"))]


cases = [(v, m, c, a) for v in packages for m in (8, "minimal")
         for c in (False, True) for a in ("default", "edits") if v != "v1" or a == "default"]
cases += [(v, 8, False, a) for v in packages for a in ("off", "zero", "tails", "cut") if v != "v1"]
with ThreadPoolExecutor(3) as pool:
    for row in pool.map(run, cases):
        print(*row, sep=",", flush=True)
