"""Join Make's LLFX build entries with the active distribution catalog."""

import json
from pathlib import Path
import shlex
import subprocess

ROOT = Path(__file__).resolve().parents[1]
BUILD_GOALS = ("pedal-effects", "streckwerk", "kentaur", "mistress", "tempo-delay", "nam")


def inventory(cwd=ROOT):
    rows = {}
    commands = subprocess.check_output(["make", "-Bn", *BUILD_GOALS], cwd=cwd, text=True)
    for line in commands.splitlines():
        if line.startswith("python3 sdk/llfx/build.py "):
            _, _, manifest, source, target, *_ = shlex.split(line)
            if manifest.startswith("modules/"):
                rows[manifest] = (source, target)
    return rows


def active_inventory(cwd=ROOT, rows=None):
    if rows is None:
        rows = inventory(cwd)
    catalog = json.loads((cwd / "web/modules/catalog.json").read_bytes())["modules"]
    sources = {}
    for manifest in rows:
        module = json.loads((cwd / manifest).read_bytes())
        sources.setdefault(int(str(module["id"]), 0), []).append(manifest)
    active = {}
    for module in catalog:
        candidates = sources.get(module["id"], [])
        if len(candidates) != 1:
            raise ValueError(f"{module['name']} ({module['id']}): expected one source, found {candidates}")
        manifest, = candidates
        active[manifest] = rows[manifest]
    return active


def flat_pedal_effect(manifest):
    return Path(manifest).parent == Path("modules/pedal-effects")
