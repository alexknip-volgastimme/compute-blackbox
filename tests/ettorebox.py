"""Rebuild/compare published LLFX, then exercise isolated DSP states and DMA boundaries."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
modules = root / "modules/ettorebox"


def check(spec_path, work):
    stem = spec_path.stem
    spec = json.loads(spec_path.read_text())
    package = stem + ".llfx"
    folder = "web/modules/ettorebox" if spec.get("publish", True) else "archive/llfx/legacy-amps"
    assert (root / "build/modules/ettorebox" / package).read_bytes() == (
        root / folder / package).read_bytes(), package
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
    # Match ETTORE_PACKAGES. A .ui.json file belongs to its module and
    # must never be treated as another executable (e.g. pad.ui.llfx).
    sidecars = set(modules.glob("*.ui.json"))
    specs = sorted(set(modules.glob("*.json")) - sidecars)
    for ui in sidecars:
        assert ui.with_suffix("").with_suffix(".json") in specs, ui
    published = (root / "web/modules/ettorebox").glob("*.llfx")
    active = {p.stem for p in specs if json.loads(p.read_text()).get("publish", True)}
    assert active == {p.stem for p in published}
    with tempfile.TemporaryDirectory() as work, ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(lambda p: check(p, work), specs))
    print(f"PASS {len(active)} published and {len(specs)-len(active)} archived EttoreBox DSP modules")
