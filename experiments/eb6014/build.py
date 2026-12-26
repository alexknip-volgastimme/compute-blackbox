#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Assemble an isolated diagnostics site. Never copy a workspace or a dump tree."""
from pathlib import Path
import shutil

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
WEB = ROOT / "web"
OUT = ROOT / "build/previews/eb6014"
MODULES = """pxpkg recovery llfx firmware-version split-merge stock-assets telemetry
module-library module-ui llfx-categories pxota stock-plan stock-midi firmware-info stock-sounds"""


def build():
    OUT.mkdir(parents=True, exist_ok=True)
    local = ["index.html", "diagnose.js", "preview.js", "preview.css"]
    shared = [m+".js" for m in MODULES.split()] + [
            "installer-matrix.png", "LICENSE.txt", "NOTICE.txt",
            "installer.css", "fonts/Silkscreen-Regular.ttf", "fonts/Silkscreen-OFL.txt", "unified.js",
            "factory-v5.bin", "factory-lib5-modern.bin", "rollback-lib5-v4.bin"]
    files = set(local + shared)
    for path in OUT.rglob("*"):
        if path.is_symlink() or (path.is_file() and str(path.relative_to(OUT)) not in files):
            raise ValueError(f"Unexpected preview file {path}")
    for name in files:
        target = OUT / name
        target.parent.mkdir(exist_ok=True)
        shutil.copyfile((HERE if name in local else WEB) / name, target)
    # Share the private, non-mutating validators without adding a production API.
    with (OUT / "stock-plan.js").open("a") as out:
        out.write("\nexport {backupHead, settings, knownHead, noRequests};\n")


if __name__ == "__main__":
    build()
    print(OUT)
