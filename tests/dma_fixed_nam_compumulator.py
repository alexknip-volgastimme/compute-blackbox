# SPDX-License-Identifier: GPL-3.0-only
"""Cold admission and live scene regression at 360 MHz on either M12 profile."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess

from dma_admission_compumulator import MODULES, ROOT


def scenario(files, mode, switch):
    names = [path.name for path in files]
    mask = (1 << len(files)) - 1
    full = {"fx_live.enabled": mask, "llp_missing": 0, "spl.bound": 1, "spl.long_on": 0}
    spec = {
        "dma": mode,
        "modules": list(map(str, files)),
        "ir": str(MODULES / "ir/Atlanta.llir"),
        "parameters": {str(names.index("CAB-IR.llfx")): {"Long": 0}},
        "require_execution": names,
        "require_cpu1_jobs": True,
        "events": [{"frame": 128, "expect": full}],
    }
    if switch:
        spec.update(scenes=[6, 7, 6, 7], events=[
            {"frame": 128, "expect": {**full, "fx_live.enabled": 6}},
            {"frame": 1200, "scene": 1},
            {"frame": 9600, "expect": full},
        ])
    return spec


def verify(report, name, files, mode, switch):
    before, after = report["before"], report["after"]
    expected = 8 if mode == "minimal" else mode
    assert report["mode"] == "strict" and not report["failure"] and not report["diagnostics"], name
    assert report["clock_mhz"] == report["capture_clock_mhz"] == 360
    assert report["last_dma_frames"] == report["peak_dma_frames"] == expected
    assert after["fx_live.enabled"] == (1 << len(files)) - 1 and not after["llp_missing"]
    assert after["spl.bound"] and not after["spl.long_on"]
    assert after["nam_lane.jobs"] - before["nam_lane.jobs"] == report["frames"] // 8
    assert not report["late_blocks"] and not report["dma_gap_frames"]
    assert not report["masked_blocks"] and not report["overwritten_blocks"]
    assert report["minimum_slack_us"] > 0
    for key in ("runtime_deadline_misses", "fm1_cpu1_fault.count", "fm1_cpu1_mb.rejected",
                "nam_lane.misses", "spl.misses", "spl.drops", "spl.overruns", "wet.misses",
                *(f"dma{i}.faults" for i in range(8))):
        assert after[key] == before[key], (name, key)
    for key in ("dma_admission.attempts", *(f"dma{i}.starts" for i in range(8))):
        assert after[key] == before[key], (name, key)
    if switch:
        assert before["fx_live.enabled"] == 6 and after["llp_edit.scene"] == 1
    elif len(files) == 4 or after["dma_admission.attempts"]:
        # A first cold overrun remains visible in stats, but the reopened
        # measurement must span both banks and the entire test window.
        assert after["dma_admission.attempts"] == 1
        assert after["dma_admission.result"] == 7
        assert after["dma_admission.frames"] == after["dma_admission.selected"] == expected
        assert after["dma_admission.blocks"] >= 6144 // expected
        assert not after["dma_admission.faults"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--input", type=Path, help="48 kHz PCM with at least 9601 frames")
    parser.add_argument("--drive", type=Path, default=MODULES / "RED-LLAMA-v2.llfx")
    parser.add_argument("--cold-only", action="store_true", help="CI smoke for a light synchronous LLFX before NAM + CAB Short")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    pair = [MODULES / "NAM-DUAL.llfx", MODULES / "CAB-IR.llfx"]
    drive = [args.drive.resolve(), *pair]
    heavy = [*pair, MODULES / "ddly.llfx", MODULES / "schwarzloch.llfx"]

    def run(case):
        graph, files, mode = case
        switch = graph == "scene"
        name = f"{graph}-{mode}"
        out = args.out / name
        spec = out.with_suffix(".json")
        spec.write_text(json.dumps(scenario(files, mode, switch)))
        cmd = [ROOT / "tools/compumulator.sh", "run", "--mode", "strict", "--mhz", "360",
               "--firmware", args.firmware, "--scenario", spec, "--out", out]
        if args.input:
            cmd.extend(["--input", args.input])
        subprocess.run(cmd, check=True)
        verify(json.loads((out / "report.json").read_bytes()), name, files, mode, switch)

    cases = [(name, files, mode) for name, files in
             (("pair", pair), ("drive", drive), ("chain", heavy), ("scene", drive))
             for mode in (8, 16, "minimal")]
    if args.cold_only:
        cases = [("drive", drive, mode) for mode in (8, "minimal")]
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(run, cases))


if __name__ == "__main__":
    main()
