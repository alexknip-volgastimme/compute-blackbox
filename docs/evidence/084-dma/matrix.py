#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the PI32 matrix. Q and P are the local paths to the two user-supplied LLPs."""
import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("tree", type=Path, help="checkout containing both built profiles")
parser.add_argument("out", type=Path)
parser.add_argument("workers", type=int)
parser.add_argument("--history", action="store_true", help="also capture the 0.8.4-dma journal")
args = parser.parse_args()
args.out.mkdir(parents=True, exist_ok=True)
cases = {case: ["--order", case] for case in ("q", "p", "eq", "lq", "pq", "qp")}
cases.update(
    {
        "rapid": ["--order", "pqpqpqpq", "--spacing", "10667", "--first", "3000", "--signal", "attack"],
        "repeat": ["--order", "qqppqq"],
        "scq": ["--order", "q", "--scenes"],
        "scp": ["--order", "p", "--scenes"],
        "sil": ["--order", "pqp", "--signal", "silence"],
        "long": ["--order", "pq", "--first", "150000", "--tail", "260000"],
        "396": ["--order", "pqp", "--mhz", "396"],
        "usb": ["--order", "pq", "--usb"],
        "read": ["--order", "pq", "--history" if args.history else "--read"],
        "spill": ["--order", "rpq", "--first", "26000", "--spacing", "14400"],
    }
)
for size in (8, 16, 32, 64, 128):
    cases["f" + str(size)] = ["--fixed", str(size)]
    cases["i" + str(size)] = ["--initial", str(size)]


def run(key):
    profile, case = key
    (firmware,) = (args.tree / "build" / ("m12-" + profile)).glob("*.fwsc")
    out = args.out / (profile + "-" + case)
    report = out / "run/report.json"
    if not report.exists():
        cmd = [
            sys.executable,
            Path(__file__).with_name("replay.py"),
            firmware,
            os.environ["Q"],
            os.environ["P"],
            out,
            *cases[case],
        ]
        with out.with_suffix(".log").open("w") as log:
            result = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT)
        if result.returncode not in (0, 1) or not report.exists():
            raise RuntimeError(f"replay failed, inspect {out}.log")
    r = json.loads(report.read_bytes())
    reasons = [x["reason"] for x in r["diagnostics"]]
    print(profile, case, r["last_dma_frames"], reasons, flush=True)
    return bool(r["failure"] or reasons)


keys = [("unified", case) for case in cases] + [
    ("modern", case) for case in ("q", "p", "pq", "qp", "read", "396", "usb", "rapid")
]
with concurrent.futures.ThreadPoolExecutor(args.workers) as pool:
    flags = list(pool.map(run, keys))
# Strict reports flag masked completions even during prescribed mute.
# Keep the nonzero exit so this evidence cannot be used as a green gate.
sys.exit(int(any(flags)))
