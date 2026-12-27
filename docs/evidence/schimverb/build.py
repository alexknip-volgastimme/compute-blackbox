"""Build both internal SCHIMVERB v1 images. Run from the repository root."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import zlib

source = Path("modules/pedal-effects/schimverb.c")
root = Path("build/schimverb")


def build(f3):
    folder = root / ("f3" if f3 else "sola")
    folder.mkdir(parents=True, exist_ok=True)
    spec = json.loads(source.with_suffix(".json").read_bytes())
    if f3:
        spec["state_bytes"] = 51508
    manifest = folder / "schimverb.json"
    manifest.write_text(json.dumps(spec))
    shutil.copyfile(source.with_suffix(".ui.json"), manifest.with_suffix(".ui.json"))
    package = manifest.with_suffix(".llfx")
    subprocess.run([sys.executable, "sdk/llfx/build.py", manifest, source, package,
                    *(["-DSCHIMVERB_F3=1"] if f3 else [])], check=True)
    b = package.read_bytes()
    assert zlib.crc32(b[:-4]) == int.from_bytes(b[-4:], "little")
    assert b[32:34] == bytes([11, 2]) and b[62:64] == (600).to_bytes(2, "little")
    end = 68 + 24 * b[32] + int.from_bytes(b[64:68], "little")
    print(package, len(b), "bytes,", spec["state_bytes"], "state bytes")
    return b[12:26], b[32:38], b[40:end]


if __name__ == "__main__":
    sola = build(False)
    f3 = build(True)
    assert sola == f3, "module ID, version, descriptors and UI must match"
