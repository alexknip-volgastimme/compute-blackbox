# SPDX-License-Identifier: GPL-3.0-only
"""Run the PI32 matrix. Q and P are the local paths to the two user-supplied LLPs."""

import argparse
import concurrent.futures
import json
import os
import subprocess
import sys
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("tree", type=Path, help="checkout containing both built profiles")
parser.add_argument("out", type=Path)
parser.add_argument("workers", type=int)
parser.add_argument("--stage", choices="ABCDE", required=True)
args = parser.parse_args()
args.out.mkdir(parents=True, exist_ok=True)
here = Path(__file__).resolve().parent
script = (
    here / "intermediate.py"
    if args.stage == "C"
    else here.parent / "084-dma" / "replay.py"
)
cases = {case: ["--order", case] for case in ("q", "p", "pq", "qp")}
cases.update(
    {
        "read": ["--order", "pq", "--history"],
        "f8": ["--fixed", "8"],
        "usb": ["--order", "pq", "--usb"],
    }
)


def run(key):
    profile, case = key
    (firmware,) = (args.tree / "build" / ("m12-" + profile)).glob("*.fwsc")
    out = args.out / (profile + "-" + case)
    report = out / "run/report.json"
    if not report.exists():
        cmd = [
            sys.executable,
            script,
            firmware,
            os.environ["Q"],
            os.environ["P"],
            out,
            *cases[case],
        ]
        with out.with_suffix(".log").open("w") as log:
            result = subprocess.run(
                cmd, stdout=log, stderr=subprocess.STDOUT, check=False
            )
        if result.returncode not in (0, 1) or not report.exists():
            raise RuntimeError(f"replay failed, inspect {out}.log")
    r = json.loads(report.read_bytes())
    reasons = [x["reason"] for x in r["diagnostics"]]
    print(profile, case, r["last_dma_frames"], reasons, flush=True)
    return bool(r["failure"] or reasons)


keys = (
    [(p, c) for p in ("unified", "modern") for c in cases]
    if args.stage in "AE"
    else [("unified", "q"), ("unified", "pq")]
)
with concurrent.futures.ThreadPoolExecutor(args.workers) as pool:
    flags = list(pool.map(run, keys))
# Strict reports flag masked completions even during prescribed mute.
# Keep the nonzero exit so this evidence cannot be used as a green gate.
sys.exit(int(any(flags)))
