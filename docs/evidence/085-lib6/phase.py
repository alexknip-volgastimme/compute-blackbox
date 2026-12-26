#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare NAM+Cab after equalizing the number of silent DMA blocks preceding DI."""

import hashlib
import json
import math
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, "tools/compumulator")
import pcm

lab = Path(sys.argv[1])
folder = lab / "heavy"
(fw,) = (Path(os.environ.get("D", ".")) / "build/m12-unified").glob("*.fwsc")


def compare(item):
    graph, mode = item
    before, after = [folder / f"{k}-{graph}-{mode}" for k in "AD"]
    label = mode if graph == "short" else f"{graph}-{mode}"
    old, new = [json.loads((d / "report.json").read_bytes()) for d in (before, after)]
    assert old["provenance"]["scenario_sha256"] == new["provenance"]["scenario_sha256"]
    frames = (old["before"]["nam_lane.jobs"] - new["before"]["nam_lane.jobs"]) * 8
    assert 0 <= frames < 1024
    reference = pcm.read(before / "output.wav")
    impulse = pcm.read(before / "input.wav")
    assert impulse == pcm.read(after / "input.wav")
    padded = folder / f"padded-{label}.wav"
    pcm.wav(padded, [0] * (frames * 2) + list(impulse))
    out = lab / "phase" / label
    if not (out / "report.json").exists():
        subprocess.run(
            [
                "tools/compumulator.sh",
                "run",
                "--mode",
                "strict",
                "--mhz",
                "360",
                "--firmware",
                fw,
                "--scenario",
                after.with_suffix(".json"),
                "--input",
                padded,
                "--out",
                out,
            ],
            check=True,
        )
    rep = json.loads((out / "report.json").read_bytes())
    assert rep["provenance"]["firmware_sha256"] == new["provenance"]["firmware_sha256"]
    assert rep["provenance"]["scenario_sha256"] == new["provenance"]["scenario_sha256"]
    assert rep["provenance"]["di_pcm_sha256"] == hashlib.sha256(pcm.little(pcm.read(padded))).hexdigest()
    assert rep["before"]["nam_lane.jobs"] == new["before"]["nam_lane.jobs"]
    assert rep["after"]["nam_lane.jobs"] == old["after"]["nam_lane.jobs"]
    if graph in ("vibe", "drive", "optical"):
        assert rep["after"]["slot0.budget_frames"] == old["after"]["slot0.budget_frames"]
    if graph == "spl2":
        for i in (2, 3):
            assert rep["after"][f"slot{i}.budget_frames"] == old["after"][f"slot{i}.budget_frames"]
    assert not rep["failure"] and not rep["diagnostics"]
    aligned = pcm.read(out / "output.wav")[frames * 2 :]
    assert len(reference) == len(aligned)
    rms = math.sqrt(sum((a - b) ** 2 for a, b in zip(reference, aligned)) / len(aligned))
    result = {
        "graph": graph,
        "mode": mode,
        "prefix": frames,
        "frames": len(reference) // 2,
        "unequal": sum(a != b for a, b in zip(reference, aligned)),
        "peak_lsb": max(abs(a - b) for a, b in zip(reference, aligned)),
        "rms_dbfs": round(20 * math.log10(rms / (1 << 23)), 3) if rms else "-inf",
    }
    print(result, flush=True)
    return result


cases = [
    (graph, mode) for mode in ("minimal", "8") for graph in ("short", "vibe", "optical", "drive", "spl2")
]
if "--partial" in sys.argv:
    cases = [(g, m) for g, m in cases if (folder / f"D-{g}-{m}" / "report.json").is_file()]
with ThreadPoolExecutor(2) as pool:
    results = list(pool.map(compare, cases))
Path(__file__).with_name("phase.json").write_text(json.dumps(results, indent=2) + "\n")
assert not any(item["unequal"] for item in results)
