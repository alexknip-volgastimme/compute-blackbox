"""Measure UNI-VIBE and the reference NAM/CAB graphs on the running firmware."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import struct

ROOT = Path(__file__).resolve().parents[1]
LIB = ROOT / "web/modules/pedal-effects-v1"
VIBE = ROOT / "build/modules/pedal-effects/optical-vibe.llfx"


def budget_key(stereo, latch):
    params = json.loads((ROOT / "modules/pedal-effects/optical-vibe.json").read_text())["parameters"]
    overrides = {"STEREO": stereo, "LATCH": latch}
    snapshot = bytes(overrides.get(p["name"], p["default"]) for p in params).ljust(16, b"\0")
    h = 2166136261
    for word in (*struct.unpack("<4I", snapshot), 120):
        h = ((h ^ word) * 16777619) & 0xffffffff
    return h


def run_case(firmware, work, mode, name, live):
    modules = [] if name == "empty" else [VIBE]
    parameters = {}
    latch = int(name == "footswitch")
    if modules:
        parameters["0"] = {"STEREO": 100 if "stereo" in name else 0, "LATCH": latch}
    spec = {"dma": mode, "overclock": "off", "parameters": parameters}
    if "chain" in name:
        modules += [LIB / "NAM-DUAL.llfx", LIB / "CAB-IR.llfx"]
        parameters["2"] = {"Long": 0}
        spec.update(ir=str(LIB / "ir/Atlanta.llir"), require_cpu1_jobs=True)
    mask = (1 << len(modules)) - 1
    expect = {"fx_live.enabled": mask, "llp_missing": 0}
    if modules:
        expect["slot0.budget_key"] = budget_key(parameters["0"]["STEREO"], latch)
    if len(modules) == 3:
        expect.update({"spl.bound": 1, "spl.long_on": 0})
    spec.update(modules=[str(x) for x in modules], require_execution=[x.name for x in modules],
                events=[{"frame": 256, "expect": expect}])
    if live:
        spec["mappings"] = [[21, 0, 40, "stable"]]
        spec["events"] += [{"frame": 1200, "cc": 21, "value": 127},
                           {"frame": 4000, "expect": dict(expect, **{"slot0.budget_key": budget_key(100, latch)})},
                           {"frame": 6200, "cc": 21, "value": 0},
                           {"frame": 10000, "expect": expect}]
    if name == "footswitch":
        spec.update(scenes=[1,0,1,1],tail_frames=42000)
        spec["events"] += [
            {"frame":3000, "button":"up", "action":"hold", "duration":16500},
            {"frame":7000, "expect":{"slot0.held":1, "slot0.press_up":1, "fx_live.enabled":1}},
            {"frame":22500, "expect":{"slot0.held":0, "slot0.press_up":1, "fx_live.enabled":1}},
            {"frame":25000, "scene":1}, {"frame":28000, "expect":{"fx_live.enabled":0}},
            {"frame":33000, "scene":2}, {"frame":36500, "expect":{"fx_live.enabled":1}},
            {"frame":38500, "button":"up", "action":"hold", "duration":6500},
            {"frame":41500, "expect":{"slot0.held":1, "fx_live.enabled":1}},
            {"frame":48500, "expect":{"slot0.held":0, "fx_live.enabled":1}},
        ]
    stem = f'{name}-{mode}' + ("-live" if live else "")
    target = work / stem
    scenario = work / (stem + ".json")
    scenario.write_text(json.dumps(spec, indent=2))
    with (work / (stem + ".log")).open("w") as log:
        proc = subprocess.run([ROOT / "tools/compumulator.sh", "run", "--mode", "strict",
                               "--firmware", firmware, "--scenario", scenario, "--out", target],
                              stdout=log, stderr=subprocess.STDOUT)
    if not (target / "report.json").is_file():
        raise RuntimeError(f'{stem}: see {stem}.log')
    r = json.loads((target / "report.json").read_text())
    good = (proc.returncode == 0 and r["clock_mhz"] == r["capture_clock_mhz"] == 360
            and r["after"]["fx_live.enabled"] == mask and not r["late_blocks"]
            and not r["overwritten_blocks"] and not r["dma_gap_frames"] and r["minimum_slack_us"] > 0
            and (mode != 8 or r["last_dma_frames"] == 8))
    print(stem, "PASS" if good else "FAIL", r["last_dma_frames"], r["minimum_slack_us"], flush=True)
    return good


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    opts = parser.parse_args()
    opts.out.mkdir(exist_ok=True, parents=True)
    with ThreadPoolExecutor(max_workers=3) as pool:
        cases = [pool.submit(run_case, opts.firmware.resolve(), opts.out.resolve(), mode, name, live)
                 for mode in (8, "minimal")
                 for name in ("empty", "mono", "stereo", "mono-chain", "stereo-chain")
                 for live in ((False, True) if name.startswith("mono") else (False,))]
        cases.append(pool.submit(run_case, opts.firmware.resolve(), opts.out.resolve(), 8, "footswitch", False))
        raise SystemExit(0 if all([case.result() for case in cases]) else 1)
