# SPDX-License-Identifier: GPL-3.0-only
"""Retain the faults induced during the live DMA pressure tests separately."""

import csv
import json
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
memory = json.loads((here / "memory.json").read_bytes())
rows = []
for profile, target in (("Legacy", "unified"), ("Modern", "modern")):
    for case in ("sustained", "transient"):
        path = Path(sys.argv[1]) / f"rise-{target}-{case}" / case
        r = json.loads((path / "report.json").read_bytes())
        assert r["mode"] == "strict" and not r["failure"] and r["frames"] == 336000
        assert r["provenance"]["firmware_sha256"] == memory["E-" + profile]["digest"]
        b, a = r["before"], r["after"]
        assert (
            a["dma6.faults"] > b["dma6.faults"] and a["dma5.faults"] == b["dma5.faults"]
        )
        observed = [
            event["state"] for event in r["events"] if "check" in event["event"]
        ]
        assert len(observed) == 2
        assert (
            observed[0]["active_mode"] == 5 and observed[0]["dma_recovery.pending"] == 1
        )
        assert observed[1]["active_mode"] == (5 if case == "sustained" else 6)
        changes = []
        previous = None
        for line in (path / "blocks.jsonl").read_text().splitlines():
            block = json.loads(line)
            if block["frames"] and block["frames"] != previous:
                previous = block["frames"]
                changes.append((previous, block["end"]))
        rows.append(
            {
                "profile": profile,
                "case": case,
                "dma": " → ".join(str(v) for v, _ in changes),
                "first_blocks": " / ".join(str(n) for _, n in changes),
                "dma8_faults": a["dma6.faults"] - b["dma6.faults"],
                "dma16_faults": a["dma5.faults"] - b["dma5.faults"],
                "late": r["late_blocks"],
                "overwritten": r["overwritten_blocks"],
                "masked": r["masked_blocks"],
                "pending": a["dma_recovery.pending"],
                "final": r["last_dma_frames"],
                "diagnostics": " / ".join(d["reason"] for d in r["diagnostics"]),
            }
        )
with (here / "pressure.csv").open("w", newline="") as out:
    writer = csv.DictWriter(out, list(rows[0]), lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)
