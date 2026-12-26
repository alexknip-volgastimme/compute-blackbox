#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Paired cold PI32 tests using published LLFX, including archived UNI-VIBE."""

import json
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, "tests")
from dma_fixed_nam_compumulator import MODULES as lib
from dma_fixed_nam_compumulator import scenario, verify

root = Path.cwd()
pair = [lib / "NAM-DUAL.llfx", lib / "CAB-IR.llfx"]
graphs = {
    "short": pair,
    "vibe": [root / "archive/llfx/uni-vibe/uni-vibe-v3.llfx", *pair],
    "optical": [lib / "optical-vibe.llfx", *pair],
    "spl2": [*pair, lib / "ddly.llfx", lib / "schwarzloch.llfx"],
    "drive": [lib / "RED-LLAMA-v2.llfx", *pair],
}
dest = Path(sys.argv[3]).resolve()
dest.mkdir(exist_ok=True, parents=True)
fail = []
for graph, files in graphs.items():
    for mode in ("minimal", 8):
        for label, tree in zip("AD", sys.argv[1:3]):
            folder = Path(tree) / "build/m12-unified"
            (fw,) = folder.glob("*.fwsc")
            key = f"{label}-{graph}-{mode}"
            out = dest / key
            spec = dest / (key + ".json")
            spec.write_text(json.dumps(scenario(files, mode, False)))
            if not (out / "report.json").exists():
                result = subprocess.run(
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
                        spec,
                        "--out",
                        out,
                    ],
                    check=False,
                )
                if result.returncode:
                    fail.append(key)
            if (out / "report.json").exists():
                r = json.loads((out / "report.json").read_bytes())
                print(key, r["last_dma_frames"], r["irq_peak_us"], r["diagnostics"], flush=True)
                try:
                    verify(r, key, files, mode, False)
                except AssertionError:
                    fail.append(key)
            else:
                fail.append(key)
if fail:
    raise SystemExit("Strict checks failed: " + str(sorted(set(fail))))
