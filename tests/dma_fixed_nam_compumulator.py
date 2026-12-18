# SPDX-License-Identifier: GPL-3.0-only
"""Run the two audited NAM/CAB graphs in FIXED and MINIMAL at 360 MHz."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess

from dma_admission_compumulator import MODULES, ROOT


def run_case(firmware, work, name, files, mode):
    out = work / name
    spec = out.with_suffix(".json")
    mask = (1 << len(files)) - 1
    spec.write_text(json.dumps({
        "dma": mode,
        "modules": [str(MODULES / file) for file in files],
        "ir": str(MODULES / "ir/Atlanta.llir"),
        "parameters": {"1": {"Long": 0}},
        "require_execution": files,
        "require_cpu1_jobs": True,
        "events": [{"frame": 128, "expect": {
            "fx_live.enabled": mask, "llp_missing": 0, "spl.bound": 1, "spl.long_on": 0,
        }}],
    }))
    subprocess.run([ROOT / "tools/compumulator.sh", "run", "--mode", "strict",
                    "--firmware", firmware, "--scenario", spec, "--out", out], check=True)
    report = json.loads((out / "report.json").read_bytes())
    before, after = report["before"], report["after"]
    assert report["clock_mhz"] == report["capture_clock_mhz"] == 360
    assert report["last_dma_frames"] == report["peak_dma_frames"]
    if mode != "minimal":
        assert report["last_dma_frames"] == mode
    assert after["fx_live.enabled"] == mask and after["spl.bound"]
    assert not report["late_blocks"] and not report["dma_gap_frames"]
    assert report["minimum_slack_us"] > 0
    for key in ("runtime_deadline_misses", "fm1_cpu1_fault.count", "nam_lane.misses",
                *(f"dma{i}.faults" for i in range(8))):
        assert after[key] == before[key], (name, key)
    if mode == 16:
        assert after["dma_admission.attempts"] == 1
        assert after["dma_admission.result"] == 7
        assert after["dma_admission.frames"] == after["dma_admission.selected"] == 16
        assert after["dma_admission.blocks"] >= 6144 // 16
        assert not after["dma_admission.faults"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    pair = ["NAM-DUAL.llfx", "CAB-IR.llfx"]
    chain = [*pair, "ddly.llfx", "schwarzloch.llfx"]
    cases = [("pair-fixed", pair, 8), ("pair-minimal", pair, "minimal"),
             ("chain-fixed", chain, 16), ("chain-minimal", chain, "minimal")]
    with ThreadPoolExecutor(max_workers=2) as pool:
        results = [pool.submit(run_case, args.firmware, args.out, *case) for case in cases]
        for result in results:
            result.result()


if __name__ == "__main__":
    main()
