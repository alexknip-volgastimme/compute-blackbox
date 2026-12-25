"""Resolve the current app and Black Box package recorded by a local build."""

import json
from pathlib import Path
import re
import sys


def current_build(directory):
    manifest = json.loads((directory / "manifest.json").read_bytes())
    entry, = (row for row in manifest["packages"] if row["model"] == "BlackBox")
    # M8 and other pre-LIB5 manifests store the protocol revision in version.
    # Their label still contains the exact app version and build profile.
    release = manifest["version"]
    if isinstance(release, int):
        release = manifest["label"].split()[1]
    profile = entry.get("profile", directory.name)
    if directory.name == "build":
        profile = "dma-start"
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9.+-]*", release):
        raise ValueError(f"{directory}: invalid build version {release!r}")
    expected = f"COMPUTE-{release}-{profile}-BlackBox.fwsc"
    if entry["file"] != expected:
        raise ValueError(f"{directory}: expected {expected}, found {entry['file']}")
    return directory / expected, directory / f"COMPUTE-{release}.bin"


if __name__ == "__main__":
    package, _ = current_build(Path(sys.argv[1]))
    print(package)
