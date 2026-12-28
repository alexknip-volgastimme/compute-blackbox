# SPDX-License-Identifier: GPL-3.0-only
"""UNISON v2 DMA8 regression. Run from repository root with a matching Legacy ELF."""
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path.cwd()
OUT = ROOT / "build/unison-strict"
M = ROOT / "modules/pedal-effects"
U = ROOT / "build/modules/pedal-effects/unison.llfx"
BANK = ROOT / "web/modules/pedal-effects-v1"
C = BANK / "chorus-ensemble.llfx"
F = Path(sys.argv[1]).resolve()
OUT.mkdir(parents=True, exist_ok=True)
STRESS = OUT / "coincident.llfx"
MAX = dict(DETUNE=100, WIDTH=100, MIX=100, LEVEL=24)
EDIT = dict(
    mappings=[[21, 0, 8, "stable", 1, 9], [22, 0, 24, "stable", 0, 100],
              [23, 0, 40, "stable", 0, 100], [24, 0, 48, "stable", 0, 24],
              [25, 0, 0, "stable", 0, 100]],
    events=[dict(frame=1000, cc=21, value=0),
            dict(frame=2400, expect={"slot0.param_byte1": 1}),
            dict(frame=3000, cc=22, value=106), dict(frame=3600, cc=21, value=127),
            dict(frame=5000, expect={"slot0.param_byte1": 9}),
            dict(frame=5500, cc=23, value=0), dict(frame=6000, cc=24, value=0),
            dict(frame=6500, cc=25, value=31), dict(frame=7000, cc=24, value=64),
            dict(frame=7800, cc=23, value=127), dict(frame=8300, cc=24, value=127),
            dict(frame=8800, cc=25, value=127), dict(frame=9300, cc=22, value=127),
            dict(frame=9800, cc=23, value=64)])


def stress_build():
    # Test-only image. Force all 9 fades (even the normally static centre)
    # onto the same parameter edit. Includes the cost of the force loop.
    src = (M / "unison.c").read_text()
    marker = "    configure(s, p);"
    assert src.count(marker) == 1
    injected = """    unsigned force = s->pitch_key != (unsigned)(p[1] | (p[0] << 8));
    configure(s, p);
    if (force) {
        for (unsigned k = 0; k < s->live; ++k) {
            s->voice[k].phase = 0;
            s->voice[k].fade = FADE;
        }
    }"""
    path = OUT / "coincident.c"
    path.write_text(src.replace(marker, injected).replace('"dsp.h"', '"' + str(M / 'dsp.h') + '"'))
    subprocess.run([sys.executable, "sdk/llfx/build.py", M / "unison.json", path, STRESS], check=True)


def cases():
    yield "edits", [U], dict(MAX, VOICES=9), EDIT
    yield "forced-edits", [STRESS], dict(MAX, VOICES=9), EDIT
    yield "empty", [], {}, {}
    yield "dry", [U], dict(MIX=0, LEVEL=12), {}
    yield "dry-minus", [U], dict(MIX=0, LEVEL=0), {}
    yield "dry-plus", [U], dict(MIX=0, LEVEL=24), {}
    for n in (1, 2, 4, 6, 9):
        yield f"unison-{n}", [U], dict(VOICES=n), {}
        yield f"max-{n}", [U], dict(MAX, VOICES=n), {}
    for n in (2, 4, 6):
        yield f"ensemble-{n}", [C], dict(VOICES=n), {}
    yield "minimal-9", [U], dict(MAX, VOICES=9), dict(dma="minimal")
    for name in ("poly24", "organoid"):
        yield name + "-4", [BANK / (name + ".llfx"), U], dict(VOICES=4), {}
        yield name + "-9", [BANK / (name + ".llfx"), U], dict(MAX, VOICES=9), {}


def run(case):
    name, modules, settings, options = case
    out = OUT / name
    cfg = dict(dma=8, modules=list(map(str, modules)), require_execution=[p.name for p in modules],
               parameters={str(len(modules)-1): settings} if modules else {},
               events=[dict(frame=128, expect={"fx_live.enabled": (1 << len(modules))-1,
                                                "llp_missing": 0})])
    cfg.update(options)
    path = out.with_suffix(".json")
    path.write_text(json.dumps(cfg, indent=2))
    cmd = ["tools/compumulator.sh", "run", "--mode", "strict", "--mhz", "360",
           "--firmware", F, "--scenario", path, "--out", out]
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    out.with_suffix(".log").write_text(p.stdout)
    if p.returncode:
        print("FAIL", name, p.stdout[-1800:], flush=True)
        if (out / "report.json").is_file():
            print("Details", name, json.loads((out / "report.json").read_text())["diagnostics"][:2])
        return None
    r = json.loads((out / "report.json").read_text())
    row = {k: r[k] for k in ("cpu0_irq_percent", "irq_peak_us", "minimum_slack_us",
                                "last_dma_frames", "peak_dma_frames", "peak_pcm24",
                                "late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames")}
    row.update(state=r["ram"]["live_llfx_declared_state_bytes"],
               image=r["ram"]["resident_llfx_image_bytes"])
    print("TRIAL", name, json.dumps(row), flush=True)
    assert r["mode"] == "strict" and not r["failure"] and not r["diagnostics"], name
    assert r["clock_mhz"] == r["capture_clock_mhz"] == 360, name
    assert r["last_dma_frames"] == r["peak_dma_frames"] == 8, name
    assert r["minimum_slack_us"] > 0 and r["peak_pcm24"] > 0, name
    for field in ("late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames"):
        assert not r[field], (name, field)
    for field in ("runtime_deadline_misses", "fm1_cpu1_fault.count"):
        assert r["before"][field] == r["after"][field], (name, field)
    return row


if __name__ == "__main__":
    for f in (U, C, F):
        print(f.name, f.stat().st_size, sha256(f.read_bytes()).hexdigest(), flush=True)
    stress_build()
    rows = {}
    with ThreadPoolExecutor(max_workers=4) as pool:
        tasks = {case[0]: pool.submit(run, case) for case in cases()}
        for name, task in tasks.items():
            try:
                rows[name] = task.result()
            except Exception as e:
                print("ERROR", name, repr(e), flush=True)
                rows[name] = None
    (OUT / "summary.json").write_text(json.dumps(rows, indent=2) + "\n")
    assert all(rows.values()), [n for n, row in rows.items() if not row]
    for name, db in (("dry-minus", -12), ("dry-plus", 12)):
        ratio = rows[name]["peak_pcm24"] / rows["dry"]["peak_pcm24"]
        assert abs(ratio - 10**(db/20)) < .0001, (name, ratio)
