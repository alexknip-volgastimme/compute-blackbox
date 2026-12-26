# SPDX-License-Identifier: GPL-3.0-only
"""Collect strict A..E reports. Never distribute user-supplied LLP or rendered audio."""

import csv
import json
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent / "084-dma"))
from summarize import analyze

memory = json.loads((here / "memory.json").read_bytes())
rows, cases = [], {}
for stage, root in zip("ABCDE", sys.argv[1:6], strict=True):
    for path in sorted(Path(root).glob("*/run/report.json")):
        case = path.parent.parent
        if case.name.split("-", 1)[1] not in (
            "p",
            "q",
            "pq",
            "qp",
            "read",
            "f8",
            "usb",
            "rapid",
            "scq",
            "scp",
            "396",
            "sil",
            "repeat",
            "long",
            "spill",
        ):
            continue
        r = json.loads(path.read_bytes())
        origin = r["provenance"]
        assert r["mode"] == "strict"
        profile = "Modern" if case.name.startswith("modern-") else "Legacy"
        assert memory[stage + "-" + profile]["digest"] == origin["firmware_sha256"], (
            case
        )
        vals = analyze(case)
        signature = tuple(
            origin[key]
            for key in ("di_pcm_sha256", "patch_sha256", "usb_sie_ns", "modules")
        )
        same = (
            cases.setdefault(case.name, signature) == signature
            if stage == "A"
            else cases.get(case.name) == signature
        )
        functions = r["profile"][0]

        def sampled(prefix, functions=functions):
            return round(
                sum(
                    a["sampled_us"]
                    for a in functions
                    if a["function"].startswith(prefix)
                ),
                2,
            )

        vals.update(
            boot_ms=r["boot_ms"],
            crc_sample_us=sampled("fx_crc_update"),
            read_sample_us=sampled(("store_read", "ota_fread")),
            bank_sample_us=sampled(("bank_", "llp_cache", "llp_valid")),
            missing=r["after"].get("llp_missing"),
            same_input_modules=int(same),
            **r["sampled_stack_peak_bytes"],
        )
        rows.append(dict(stage=stage, **vals))
        print(stage, case.name, vals["request_to_signal_ms"], same, flush=True)
with (here / "runs.csv").open("w", newline="") as stream:
    writer = csv.DictWriter(stream, fieldnames=rows[0], lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)
