# SPDX-License-Identifier: GPL-3.0-only
"""Check SCHIMVERB's late field, loop stability, transitions and packed controls."""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

fx = Path("modules/pedal-effects")
evidence = Path("docs/evidence/schimverb")
package = Path(sys.argv[1])
image = package.read_bytes()
spec = json.loads((fx / "schimverb.json").read_bytes())
assert struct.unpack_from("<4I", image, 8) == (len(image), 0x53435642, spec["version"], 48000)
assert int.from_bytes(image[26:28], "little") == spec["state_bytes"]
assert image[32:34] == bytes([11, 2]) and image[62:64] == (600).to_bytes(2, "little")
assert zlib.crc32(image[:-4]) == int.from_bytes(image[-4:], "little")
for i, p in enumerate(spec["parameters"]):
    assert struct.unpack_from("<HHH", image, 80 + 24*i) == (p["min"], p["max"], p["default"])


def probe(work, name, *flags):
    target = work / name
    subprocess.run([os.environ.get("CC", "cc"), "-O2", "-ffp-contract=off", "-std=c11",
                    *flags, "-I", fx, "-Isdk/llfx", "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1",
                    evidence / (name + ".c"), "-lm", "-o", target], check=True)
    subprocess.run([target], check=True)


with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    if len(sys.argv) > 2:
        # Keep the optional v1 translation unit separate from the current build.
        (work / "schimverb.c").write_bytes(Path(sys.argv[2]).read_bytes())
        print("Baseline", flush=True)
        probe(work, "decay", "-DBASELINE", "-I", work)
    print("Candidate", flush=True)
    probe(work, "decay")
    probe(work, "check")
