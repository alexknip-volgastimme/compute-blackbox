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



# During release preparation, export the PI32 image in short base64 records
# so the exact build can be placed in the catalog for the release check.
import base64
import hashlib
import shutil
import re
payload = base64.b64encode(image).decode()
print("SCHIM-BUILD", len(image), hashlib.sha256(image).hexdigest(), flush=True)
for i in range(0, len(payload), 240):
    print("SCHIM-PACKAGE", i, payload[i:i+240])
print("SCHIM-BASELINE", flush=True)
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work / "schimverb.c").write_bytes(subprocess.check_output(
        ["git","show","ba590de459edea997cc38083d532cdee12b7dca0:modules/pedal-effects/schimverb.c"]))
    probe(work, "decay", "-DBASELINE", "-I", work)
print("SCHIM-CANDIDATE", flush=True)

# Generate and validate the index in a disposable copy of the distribution.
with tempfile.TemporaryDirectory() as tmp:
    stage = Path(tmp)
    shutil.copytree("web", stage / "web")
    (stage / "tools").mkdir()
    for name in ("llfx-distribution.mjs", "basic-pack.json"):
        shutil.copyfile(Path("tools") / name, stage / "tools" / name)
    catalog = stage / "web/modules/catalog.json"
    data = json.loads(catalog.read_bytes())
    row, = [m for m in data["modules"] if m["id"] == 0x53435642]
    row.update(version=spec["version"], packageBytes=len(image), sha256=hashlib.sha256(image).hexdigest())
    (catalog.parent / row["file"]).write_bytes(image)
    catalog.write_text(json.dumps(data, ensure_ascii=False, indent=2)+"\n")
    for args in (["--refresh"], []):
        subprocess.run(["node","tools/llfx-distribution.mjs",*args], cwd=stage, check=True)
    record, = [line for line in (catalog.parent / "controls.json").read_text().splitlines() if '"SCHIMVERB"' in line]
    print("SCHIM-INDEX",record, flush=True)

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    probe(work, "decay")
    probe(work, "check")

subprocess.run(["sh", "tools/build.sh", "m12-modern"], check=True)
fw, = Path("build/m12-modern").glob("*.fwsc")
subprocess.run([sys.executable, evidence / "strict.py", fw, "web/modules/pedal-effects-v1/schimverb.llfx", package], check=True)

import importlib.util
if importlib.util.find_spec("numpy"):
    python = sys.executable
else:
    subprocess.run([sys.executable, "-m", "venv", "build/schimverb/py"], check=True)
    python = "build/schimverb/py/bin/python"
    subprocess.run([python, "-m", "pip", "install", "--only-binary=:all:", "numpy==2.2.6"], check=True)
subprocess.run([python, evidence / "pitch.py"], check=True)
