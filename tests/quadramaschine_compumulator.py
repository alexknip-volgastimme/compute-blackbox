# SPDX-License-Identifier: GPL-3.0-only
"""Strict 360 MHz checks. Pass the paired firmware path and an output directory."""
import argparse
import json
from pathlib import Path
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LIB = ROOT / "web/modules/pedal-effects-v1"
MODULE = ROOT / "build/modules/pedal-effects/quadramaschine.llfx"
OLD = ROOT / "archive/llfx/quadramaschine/v14/quadramaschine.llfx"
MIXED = [-12, -5, 7, 12]
UP = [7, 12, 19, 24]


def exercise(args, dma, name, shifts, *, chain=(), live=False, old=False, **values):
    modules = [OLD if old else MODULE] + [LIB / (m+".llfx") for m in chain]
    if old:
        values["ALGO"] = 1
        for i, shift in enumerate(shifts):
            b = 6+8*i
            for offset, value in [(0, 54), (1, shift+24), (4, 0), (6, 0), (7, 7)]:
                values[f"#{b+offset}"] = value
    else:
        values.update({"VOICE "+v: 25+n for v, n in zip("ABCD", shifts)})
    mask = (1 << len(modules))-1
    events = [dict(frame=64, expect={"fx_live.enabled": mask, "llp_missing": 0})]
    spec = dict(dma=dma, modules=list(map(str, modules)), parameters={"0": values},
                require_execution=[m.name for m in modules], events=events)
    if live:
        spec.update(scenes=[1, 0, 1, 1], mappings=[[26+i, 0, field] for i, field in enumerate([2, 3, 4, 11, 8])])
        events.extend(dict(frame=f, cc=cc, value=v) for f, cc, v in [
            (400,26,127), (900,27,127), (1400,28,127), (2000,29,0), (2500,29,75), (3100,30,0)])
        for frame, action, expected in [(4600, {}, 0), (6500, dict(frame=5000, cc=30, value=127), 1),
                                        (8600, dict(frame=7000, scene=1), 0), (11000, dict(frame=9000, scene=2), 1)]:
            if action:
                events.append(action)
            events.append(dict(frame=frame, expect={"fx_live.enabled": expected}))
    dest = args.out / f"{name}-{dma}"
    script = dest.with_suffix(".json")
    script.write_text(json.dumps(spec, indent=2))
    subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict", "--mhz", "360",
                    "--firmware", args.firmware.resolve(), "--input", args.input.resolve(),
                    "--scenario", script.resolve(), "--out", dest.resolve()], check=True)
    r = json.loads((dest/"report.json").read_text())
    assert r["capture_clock_mhz"] == 360 and r["last_dma_frames"] == 8
    assert r["minimum_slack_us"] > 0 and not (r["late_blocks"] or r["dma_gap_frames"] or r["diagnostics"])
    return r["output_sha256"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--input", type=Path, help="48 kHz DI, at least 12000 frames")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    if args.input is None:
        args.input = args.out/"guitar.wav"
        with zipfile.ZipFile(ROOT/"docs/bench-assets/quadramaschine-v3.zip") as archive:
            source = args.out/"01-DI.wav"
            source.write_bytes(archive.read(source.name))
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-ss", "0.5", "-i", source,
                        "-t", "0.25", "-ar", "48000", "-ac", "1", args.input], check=True)
    for dma in (8, "minimal"):
        def run(*a, **kw):
            return exercise(args, dma, *a, **kw)
        for name, notes in [("1", [7]), ("2", [-12,-5]), ("4", MIXED), ("up", UP)]:
            run("old-"+name, notes, old=True)
            clean = run(name, notes)
        assert clean == run("bypass", UP, SHAPE=100, FOLD=100)
        assert run("dry", UP, WET=0) == run("dry2", UP, WET=0, DRIVE=100, SHAPE=100, FOLD=100)
        run("uni", [0]*4)
        run("det", [0]*4, DETUNE=50)
        run("drive", UP, DRIVE=100)
        run("shape", UP, DRIVE=100, SHAPE=100)
        run("fold", UP, DRIVE=100, FOLD=100)
        run("all", UP, DRIVE=100, SHAPE=100, FOLD=100)
        run("dia", UP, MODE=1)
        run("max", UP, MODE=1, DETUNE=50, DRIVE=100, SHAPE=100, FOLD=100)
        run("live", MIXED, live=True)
        run("chain", MIXED, chain=["PLATFORM-v1", "CABINET"])
        run("reverb", MIXED, chain=["PLATFORM-v1", "CABINET", "reverb"])


if __name__ == "__main__":
    main()
