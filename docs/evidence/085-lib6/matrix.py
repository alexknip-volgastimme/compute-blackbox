#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the same seven control cases on both profiles for stages B and C."""

import argparse
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

here = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("tree", type=Path)
parser.add_argument("out", type=Path)
parser.add_argument("workers", type=int)
args = parser.parse_args()
args.out.mkdir(parents=True, exist_ok=True)
cases = {c: ["--order", c] for c in ("q", "p", "pq", "qp")}
cases.update(read=["--order", "pq", "--history"], f8=["--fixed", "8"], usb=["--order", "pq", "--usb"])


def trial(key):
    profile, case = key
    (package,) = (args.tree / "build" / ("m12-" + profile)).glob("*.fwsc")
    folder = args.out / (profile + "-" + case)
    with folder.with_suffix(".log").open("w") as log:
        proc = subprocess.run(
            [
                sys.executable,
                here.parent / "084-dma/replay.py",
                package,
                os.environ["Q"],
                os.environ["P"],
                folder,
                *cases[case],
            ],
            stdout=log,
            stderr=subprocess.STDOUT,
            check=False,
        )
    assert (folder / "run/report.json").exists()
    print(profile, case, proc.returncode, flush=True)
    return proc.returncode


with ThreadPoolExecutor(args.workers) as pool:
    status = list(pool.map(trial, [(p, c) for p in ["unified", "modern"] for c in cases]))
sys.exit(int(any(status)))
