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


def public_pairs(section):
    """Keep immutable release pins separate from revisions of the same version."""
    rows = section.splitlines(keepends=True)
    if len(rows) != 2:
        raise SystemExit("Expected Current and Previous firmware pairs")
    seen = set()
    for row in rows:
        match = re.fullmatch(rf'  release\("({semver})", "([0-9a-f]{{64}})"\),\n', row)
        if not match or match[1] in seen or match[1] == "0.9.5":
            raise SystemExit("Invalid Current or Previous release")
        previous = Path("web/firmware") / match[1] / "manifest.json"
        if hashlib.sha256(previous.read_bytes()).hexdigest() != match[2]:
            raise SystemExit("Existing release manifest SHA-256 mismatch")
        seen.add(match[1])
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="compare fresh builds to the staged release")
    parser.add_argument("--testing", action="store_true", help="stage a link-only pair without changing Current or Previous")
    parser.add_argument("--hardware-dsp", action="store_true", help="archive a Hardware DSP pair")
    parser.add_argument("--experimental", "--experiment", action="store_true", help="archive a diagnostic pair")
    parser.add_argument("--refresh-build", action="store_true", help="publish a new build of the current version with new package filenames")
    args = parser.parse_args()
    experimental = args.experimental or args.hardware_dsp
    check = args.check
    refresh = args.refresh_build
    if args.testing and (experimental or refresh):
        parser.error("Testing pairs are immutable and separate from the recovery archive")
    if refresh and (check or args.hardware_dsp):
        parser.error("--refresh-build cannot be combined with --check or --hardware-dsp")
    version = re.search(r'#define COMPUTE_VERSION "([^"]+)"', Path("firmware/core/version.h").read_text())[1]
    if args.hardware_dsp:
        version += ".hwdsp.1"
    if version == "0.9.5":
        parser.error("0.9.5 is withdrawn")
    if not re.fullmatch(semver, version) and not (args.testing and re.fullmatch(rf"{number}\.{number}\.{number}[a-z]", version)):
        raise SystemExit("Invalid COMPUTE SemVer")
    dest = Path("web/firmware") / version
    if not check and not refresh and dest.exists():
        raise SystemExit(f"{dest} already exists. Bump COMPUTE_VERSION before publishing.")
    current_manifest = dest / "manifest.json"
    prior = current_manifest.read_bytes() if (refresh or check) else None
    prior_meta = json.loads(prior) if prior else None
    if not check and subprocess.check_output(["git", "status", "--porcelain", "--", "firmware", "sdk", "tools", "third_party"]):
        raise SystemExit("Commit build inputs before staging a release.")
    files = {}
    packages = []
    targets = ("m12-hwdsp-legacy", "m12-hwdsp-modern") if args.hardware_dsp else ("m12-unified", "m12-modern")
    if not check:
        subprocess.run(["sh", "tools/build.sh", "m12-hwdsp-pair" if args.hardware_dsp else "m12-pair"], check=True)
    for target, profile in zip(targets, ("Legacy", "Modern")):
        folder = Path("build") / target
        if not check:
            subprocess.run(["python3", "tests/package.py", folder], check=True)
        meta = json.loads((folder / "manifest.json").read_bytes())
        entry, = meta.pop("packages")
        if (entry["profile"] != profile or meta["version"] != version or
                not re.fullmatch("[0-9a-f]{12,40}", meta["build"]) or (packages and meta != common)):
            raise SystemExit("Inconsistent build identities")
        common = meta
        data = (folder / entry["file"]).read_bytes()
        if len(data) != entry["size"] or hashlib.sha256(data).hexdigest() != entry["sha256"]:
            raise SystemExit("Damaged package")
        if refresh or (check and all(prior_meta["build"] in pkg["file"] for pkg in prior_meta["packages"])):
            entry["file"] = f'{Path(entry["file"]).stem}-{common["build"]}.fwsc'
        packages.append(entry)
        files[entry["file"]] = data
    manifest = (json.dumps(dict(common, packages=packages), indent=2) + "\n").encode()
    files["manifest.json"] = manifest
    digest = hashlib.sha256(manifest).hexdigest()
    catalog = Path("web/catalog.js")
    source = catalog.read_text(encoding="utf-8")
    row = f'  release("{version}", "{digest}"),'
    marker = "const builds = [\n"
    if args.hardware_dsp:
        row = (f'  {{...release("{version}", "{digest}"), '
               'displayLabel:"COMPUTE · Hardware DSP diagnostic"},')
    archive = Path("web/firmware-archive.js")
    history = archive.read_text(encoding="utf-8")
    if args.testing:
        marker = "const testing = [\n"
    # Historical diagnostic commands stage an offline archive entry only.
    if experimental:
        marker = "=> [\n"
        source, catalog = history, archive
    start = source.index(marker) + len(marker)
    end = source.index("];", start)
    public = not (experimental or args.testing)
    if public:
        current, previous = public_pairs(source[start:end])
    if check:
        # Check the active entry, or the requested archived diagnostic.
        selected = current == row + "\n" if public else row in source[start:end].splitlines()
        if not selected or any((dest / name).read_bytes() != data for name, data in files.items()):
            raise SystemExit("Staged release differs from fresh builds")
    elif refresh:
        old_digest = hashlib.sha256(prior).hexdigest()
        prior_row = f'  release("{version}", "{old_digest}"),\n'
        if source[start:end].count(prior_row) != 1 or (public and current != prior_row):
            raise SystemExit("The current catalog does not match the previous manifest")
        archived_manifest = dest / f'manifest-{prior_meta["build"]}.json'
        if prior_meta["build"] == common["build"] or archived_manifest.exists() or any(
                (dest / name).exists() for name in files if name != "manifest.json"):
            raise SystemExit("Expected a new build with unused package filenames")
        archived_manifest.write_bytes(prior)
        for name, data in files.items():
            (dest / name).write_bytes(data)
        catalog.write_bytes((source[:start] + source[start:end].replace(prior_row, row + "\n") + source[end:]).encode())
    else:
        if source.count(marker) != 1 or f'version: "{version}"' in source + history or f'release("{version}",' in source + history:
            raise SystemExit("Unexpected catalog or duplicate version")
        # Preserve the caller's release order, including prerelease → final.
        keep = current if public else source[start:end]
        split = history.index("=> [\n") + 5
        dest.mkdir()
        for name, data in files.items():
            (dest / name).write_bytes(data)
        if public:
            archive.write_bytes((history[:split] + previous + history[split:]).encode())
        catalog.write_bytes((source[:start] + row + "\n" + keep + source[end:]).encode())
    print(f"COMPUTE {version} · {common['build']} · manifest SHA-256 {digest}")


if __name__ == "__main__":
    main()
