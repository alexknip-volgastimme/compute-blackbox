# SPDX-License-Identifier: GPL-3.0-only
"""Capture metadata only. Input, output and presets stay local."""

import csv
import json
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
memory = json.loads((here / "memory.json").read_bytes())
root = Path(sys.argv[1])


def save(name, rows):
    with (here / name).open("w", newline="") as out:
        writer = csv.DictWriter(out, list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def run(folder):
    r = json.loads((folder / "report.json").read_bytes())
    assert r["mode"] == "strict"
    return r


rows = []
for case in ("unified-p", "unified-q"):
    old, equal, new = [run(root / d / case / "run") for d in ("runA", "same", "runI")]
    for r, k in zip((old, equal, new), ("A", "A", "E")):
        assert r["provenance"]["firmware_sha256"] == memory[k + "-Legacy"]["digest"]
        assert not r["failure"] and not r["diagnostics"]
        for field in ("modules", "patch_sha256", "di_pcm_sha256", "ir_sha256"):
            assert r["provenance"][field] == old["provenance"][field]
    assert (
        equal["before"]["slot0.budget_frames"] == new["before"]["slot0.budget_frames"]
    )
    rows.append(
        {
            "case": case,
            "frames": 30000,
            "warmup_A": old["before"]["slot0.budget_frames"],
            "warmup_E": new["before"]["slot0.budget_frames"],
            "cold_a": old["output_sha256"],
            "cold_e": new["output_sha256"],
            "aligned_a": equal["output_sha256"],
            "identical": equal["output_sha256"] == new["output_sha256"],
        }
    )
save("pcm.csv", rows)
rows = []
for folder in ("coverage", "heavy"):
    for path in sorted((root / folder).glob("*/report.json")):
        r = run(path.parent)
        name = path.parent.name
        stage = (
            "E0" if folder == "coverage" else ("A" if name.startswith("A-") else "E")
        )
        fw = r["provenance"]["firmware_sha256"]
        if stage != "E0":
            assert fw == memory[stage + "-Legacy"]["digest"]
        rows.append(
            {
                "stage": stage,
                "case": name if stage == "E0" else name[2:],
                "dma": r["last_dma_frames"],
                "peak": round(r["irq_peak_us"], 3),
                "slack": round(r["minimum_slack_us"], 3),
                "cpu0": round(r["cpu0_irq_percent"], 3),
                "cpu1": round(r["cpu1_scheduled_percent"], 3),
                "late": r["late_blocks"],
                "overwritten": r["overwritten_blocks"],
                "masked": r["masked_blocks"],
                "failure": r["failure"],
                "diagnostics": " / ".join(x["reason"] for x in r["diagnostics"]),
                "firmware": fw,
            }
        )
save("extra.csv", rows)
