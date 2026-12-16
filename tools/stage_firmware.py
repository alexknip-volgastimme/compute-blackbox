#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Stage both verified application profiles under one immutable SemVer."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess

number = r"(?:0|[1-9][0-9]*)"
identifier = rf"(?:{number}|[0-9]*[A-Za-z-][0-9A-Za-z-]*)"
semver = rf"{number}\.{number}\.{number}(?:-{identifier}(?:\.{identifier})*)?(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="compare fresh builds to the staged release")
    kind = parser.add_mutually_exclusive_group()
    kind.add_argument("--experiment", action="store_true", help="publish this prerelease by explicit link only")
    kind.add_argument("--hardware-dsp", action="store_true", help="stage the link-only Hardware DSP pair")
    args = parser.parse_args()
    check = args.check
    experimental = args.hardware_dsp or args.experiment
    version = re.search(r'#define COMPUTE_VERSION "([^"]+)"', Path("firmware/core/version.h").read_text())[1]
    if args.hardware_dsp:
        version += ".hwdsp.1"
    if args.experiment and "-" not in version.split("+")[0]:
        raise SystemExit("Expected a prerelease version")
    if not re.fullmatch(semver, version):
        raise SystemExit("Invalid COMPUTE SemVer")
    dest = Path("web/firmware") / version
    if not check and dest.exists():
        raise SystemExit(f"{dest} already exists. Bump COMPUTE_VERSION before publishing.")
    if not check and subprocess.check_output(["git", "status", "--porcelain", "--", "firmware", "sdk", "tools", "third_party"]):
        raise SystemExit("Commit build inputs before staging a release.")
    files = {}
    packages = []
    targets = ("m12-hwdsp-legacy", "m12-hwdsp-modern") if args.hardware_dsp else ("m12-unified", "m12-modern")
    for target, profile in zip(targets, ("Legacy", "Modern")):
        folder = Path("build") / target
        if not check:
            subprocess.run(["sh", "tools/build.sh", target], check=True)
            subprocess.run(["python3", "tests/package.py", folder], check=True)
        meta = json.loads((folder / "manifest.json").read_bytes())
        entry, = meta.pop("packages")
        if (entry["profile"] != profile or meta["version"] != version or
                not re.fullmatch("[0-9a-f]{12,40}", meta["build"]) or (packages and meta != common)):
            raise SystemExit("Inconsistent build identities")
        common = meta
        packages.append(entry)
        data = (folder / entry["file"]).read_bytes()
        if len(data) != entry["size"] or hashlib.sha256(data).hexdigest() != entry["sha256"]:
            raise SystemExit("Damaged package")
        files[entry["file"]] = data
    manifest = (json.dumps(dict(common, packages=packages), indent=2) + "\n").encode()
    files["manifest.json"] = manifest
    digest = hashlib.sha256(manifest).hexdigest()
    catalog = Path("web/catalog.js")
    source = catalog.read_text()
    row = f'  release("{version}", "{digest}"),'
    marker = "const experiments = [\n" if experimental else "const builds = [\n"
    if args.hardware_dsp:
        row = (f'  {{...release("{version}", "{digest}"), '
               'displayLabel:"COMPUTE · Hardware DSP diagnostic"},')
    archive = Path("web/firmware-archive.js")
    history = archive.read_text()
    start = source.index(marker) + len(marker)
    end = source.index("];", start)
    if check:
        selected = row in source[start:end].splitlines() if experimental else source[start:end] == row + "\n"
        if not selected or any((dest / name).read_bytes() != data for name, data in files.items()):
            raise SystemExit("Staged release differs from fresh builds")
    else:
        if source.count(marker) != 1 or f'version: "{version}"' in source + history or f'release("{version}",' in source + history:
            raise SystemExit("Unexpected catalog or duplicate version")
        previous = source[start:end]
        if not experimental and previous and not re.fullmatch(r'  release\("[^"]+", "[0-9a-f]{64}"\),\n', previous):
            raise SystemExit("Expected one active firmware pair")
        split = history.index("=> [\n") + 5
        dest.mkdir()
        for name, data in files.items():
            (dest / name).write_bytes(data)
        if not experimental:
            archive.write_text(history[:split] + previous + history[split:])
        catalog.write_text(source[:start] + row + "\n" + (previous if experimental else "") + source[end:])
    print(f"COMPUTE {version} · {common['build']} · manifest SHA-256 {digest}")


if __name__ == "__main__":
    main()
