"""Rebuild/compare published LLFX, then exercise isolated DSP states and DMA boundaries."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import os
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools"))
from llfx_inventory import active_inventory, catalog, inventory


def check(spec_path, built, reference, work):
    stem = spec_path.stem
    spec = json.loads(spec_path.read_text())
    if reference is not None:
        assert built.read_bytes() == reference.read_bytes(), str(reference)
    wet = spec.get("async_wet", {}).get("block_frames", 0)
    exe = Path(work) / stem
    subprocess.run([
        os.environ.get("CC", "cc"), "-std=c11", "-O1", "-Wall", "-Werror",
        "-fsanitize=undefined,float-cast-overflow", "-fno-sanitize-recover=all",
        "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1", f"-DLLFX_WET_FRAMES={wet}",
        f'-DMODULE_SOURCE="{spec_path.with_suffix(".c")}"',
        f'-DLLFX_NATIVE_CLOCK={int(any(p.get("unit")=="sync" for p in spec["parameters"]))}',
        f'-DSTATE_BYTES={spec["state_bytes"]}', f"-DWET={int(bool(wet))}",
        f'-DTRACKED={int(stem in ("mono-synth","tape-flute"))}',
        f'-DAMP={int(spec["category"]=="AMP")}', f'-DPAD={int(stem=="pad")}',
        "-I", root / "sdk/llfx", root / "tests/ettorebox_host.c", "-lm", "-o", exe,
    ], check=True)
    subprocess.run([exe], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--archived", action="store_true")
    mode.add_argument("--module")
    args = parser.parse_args()
    rows = inventory()
    active = active_inventory(rows=rows)
    by_id = {row["id"]: row for row in catalog()}
    cases = []
    for manifest, (_, target) in sorted(rows.items()):
        if not manifest.startswith("modules/ettorebox/"):
            continue
        if args.module and manifest != args.module:
            continue
        if not args.module and (manifest in active) == args.archived:
            continue
        path, built = root / manifest, root / target
        if args.module:
            reference = None
        elif args.archived:
            reference = root / "archive/llfx/legacy-amps" / built.name
        else:
            module_id = int(json.loads(path.read_bytes())["id"], 0)
            reference = root / "web/modules" / by_id[module_id]["file"]
        cases.append((path, built, reference))
    if not cases:
        parser.error("no matching EttoreBox modules")
    subprocess.run(["make", *(str(built.relative_to(root)) for _, built, _ in cases)], cwd=root, check=True)
    with tempfile.TemporaryDirectory() as work, ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(lambda case: check(*case, work), cases))
    print(f"PASS {len(cases)} EttoreBox DSP modules")
