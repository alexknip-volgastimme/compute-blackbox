# SPDX-License-Identifier: GPL-3.0-only
"""Repeat A at the precise DSP age of D. Only the host's read-only trigger changes."""

import csv
import json
import sys
from pathlib import Path

sys.path.insert(0, "tools/compumulator")
import cli
import symbols

here = Path(__file__).resolve().parent
load = symbols.load
base = Path(sys.argv[1]).resolve()
source = base / "heavy"
out = base / "matched"
out.mkdir(exist_ok=True)
(firmware,) = (base / "A/build/m12-unified").glob("*.fwsc")


def load_with_trigger(elf):
    segments, funcs, watch, memory, stacks = load(elf)
    # The parallel graph's NAM + CAB execute outside slot0. The first
    # nonzero counter is the delay in slot2. Keep slot2's real label too.
    watch["slot0.budget_frames"] = watch["slot2.budget_frames"]
    return segments, funcs, watch, memory, stacks


def read(path):
    return json.loads(path.read_bytes())


rows = []
for graph in ("vibe", "optical", "drive", "spl2", "short"):
    for setting in ("8", "minimal"):
        label = f"{graph}-{setting}"
        a = read(source / ("A-" + label) / "report.json")
        d = read(source / ("D-" + label) / "report.json")
        key = "slot2.budget_frames" if graph == "spl2" else "slot0.budget_frames"
        target = d["before"][key]
        measured = a
        if a["before"][key] != target:
            assert 0 < a["before"][key] < target
            job = read(source / ("A-" + label + ".json"))
            job["slot0_warmup_frames"] = target
            spec = out / (label + ".json")
            spec.write_text(json.dumps(job))
            folder = out / label
            symbols.load = load_with_trigger if graph == "spl2" else load
            sys.argv = [
                "cli.py",
                "run",
                "--mode",
                "strict",
                "--mhz",
                "360",
                "--firmware",
                str(firmware),
                "--scenario",
                str(spec),
                "--out",
                str(folder),
            ]
            if not (folder / "report.json").exists():
                assert cli.main() in (None, 0)
            measured = read(folder / "report.json")
        assert (
            measured["provenance"]["firmware_sha256"]
            == a["provenance"]["firmware_sha256"]
        )
        assert all(
            measured["provenance"][k] == d["provenance"][k]
            for k in (
                "di_pcm_sha256",
                "modules",
                "ir_sha256",
                "emulator_sha256",
                "patch_sha256",
            )
        )
        assert measured["before"][key] == target
        assert not measured["failure"] and not measured["diagnostics"]
        rows.append(
            dict(
                case=label,
                counter=key,
                original_A=a["before"][key],
                target_D=target,
                unmatched_A=a["output_sha256"],
                matched_A=measured["output_sha256"],
                D=d["output_sha256"],
                same=measured["output_sha256"] == d["output_sha256"],
            )
        )
        print(label, target, rows[-1]["same"], flush=True)
with (here / "revision-heavy-pcm.csv").open("w") as fp:
    writer = csv.DictWriter(fp, list(rows[0]), lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)
assert all(row["same"] for row in rows)
