#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Size probes only. Run at the A revision after building Modern.
Use a fresh scratch directory. These output files are never packaged or flashed.
"""

import shlex
import subprocess as sp
import sys
from pathlib import Path

root = Path(sys.argv[1]).resolve()
root.mkdir(parents=True, exist_ok=True)
assert not any(root.iterdir())


def sweep(steps):
    for name, extra in steps.items():
        cmd = Path("tools/build.sh").read_text()
        cmd = cmd.replace('cd "$(dirname "$0")/.."', "true")
        cmd = cmd.replace("compile $core_flags -g", "compile $core_flags " + extra + " -g").replace(
            "slot=0x41740", "slot=0x49740"
        )
        cmd = cmd[: cmd.index("# Match the reference loader")]
        target = root / name
        target.mkdir(exist_ok=True)
        cmd = cmd.replace("b=build/m12-modern;", f"b={shlex.quote(str(target))}/m12-modern;")
        with (target / "out").open("w") as f:
            p = sp.run(
                ["sh", "-s", "m12-modern"], input=cmd, text=True, stdout=f, stderr=sp.STDOUT, check=False
            )
        if p.returncode:
            print(name, "failed", (target / "out").read_text()[-250:], flush=True)
        else:
            print(name, next((target / "m12-modern").glob("COMPUTE*.bin")).stat().st_size, flush=True)


if __name__ == "__main__":
    sweep(
        {
            "baseopt": "",
            "jump": "-mllvm -optsize-jump-table-density=40",
            "branch": "-mllvm -branch-fold-placement -mllvm -disable-tail-duplicate -mllvm -disable-early-taildup",
            "tail": "-mllvm -pi32v2-tailcall-opt=1",
            "early": "-mllvm -enable-gvn-hoist -mllvm -enable-gvn-sink",
            "thresh": "-mllvm -inline-threshold=0",
            "merge": "-mllvm -enable-global-merge -mllvm -global-merge-on-const",
            "bit": "-mllvm -pi32v2-use-free-low-reg -mllvm -pi32v2-late-peephole",
            "align": "-mllvm -pi32v2-merge-max-offset=128",
            "min": "-mllvm -tail-merge-size=2 -mllvm -tail-merge-threshold=512",
            "built": "-fbuiltin-memcpy -fbuiltin-memset",
            "ipra": "-mllvm -enable-ipra",
            "gvn": "-mllvm -enable-gvn-hoist",
            "rep": "-mllvm -pi32v2-enable-rep-memop",
        }
    )
