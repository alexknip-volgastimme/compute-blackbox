"""Join Make's LLFX build entries with the active distribution catalog."""

import json
from pathlib import Path
import shlex
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BUILD_GOALS = ("pedal-effects", "streckwerk", "kentaur", "mistress", "tempo-delay", "nam")


def build_commands(cwd=ROOT):
    rows = {}
    commands = subprocess.check_output(["make", "-Bn", *BUILD_GOALS], cwd=cwd, text=True)
    for line in commands.splitlines():
        if line.startswith("python3 sdk/llfx/build.py "):
            command = shlex.split(line)
            manifest = command[2]
            if manifest.startswith("modules/"):
                rows[manifest] = command
    return rows


def inventory(cwd=ROOT):
    return {manifest: tuple(command[3:5]) for manifest, command in build_commands(cwd).items()}


def catalog(cwd=ROOT):
    return json.loads((cwd / "web/modules/catalog.json").read_bytes())["modules"]


def active_inventory(cwd=ROOT, rows=None):
    if rows is None:
        rows = inventory(cwd)
    sources = {}
    for manifest in rows:
        module = json.loads((cwd / manifest).read_bytes())
        sources.setdefault(int(str(module["id"]), 0), []).append(manifest)
    active = {}
    for module in catalog(cwd):
        candidates = sources.get(module["id"], [])
        if len(candidates) != 1:
            raise ValueError(f"{module['name']} ({module['id']}): expected one source, found {candidates}")
        manifest, = candidates
        active[manifest] = rows[manifest]
    return active


def flat_pedal_effect(manifest):
    return Path(manifest).parent == Path("modules/pedal-effects")


if __name__ == "__main__":
    command = sys.argv[1:]
    if not command:
        raise SystemExit("usage: llfx_inventory.py <command> [arguments]")
    paths = [ROOT / "web/modules" / row["file"] for row in catalog()]
    raise SystemExit(subprocess.run([*command, *paths], cwd=ROOT).returncode)
