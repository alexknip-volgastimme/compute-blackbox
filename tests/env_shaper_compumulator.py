# SPDX-License-Identifier: GPL-3.0-only
"""Measure ENV SHAPER on Legacy at 360 MHz and exercise installed controls."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
MODULES = ROOT / "web/modules/pedal-effects-v1"


def measure(firmware, out, name, dma, files, parameters, **options):
    prefix = out / f"{name}-{dma}"
    enabled = (1 << len(files)) - 1
    script = dict(
        dma=dma, overclock="off", modules=list(map(str, files)), parameters=parameters,
        events=[dict(frame=128, expect={"fx_live.enabled": enabled, "llp_missing": 0})],
        require_execution=list(dict.fromkeys(file.name for file in files)),
        require_cpu1_jobs=MODULES / "NAM-DUAL.llfx" in files,
    )
    script.update(options)
    spec = prefix.with_suffix(".json")
    spec.write_text(json.dumps(script, indent=2) + "\n")
    with prefix.with_suffix(".log").open("w") as log:
        process = subprocess.run(
            [ROOT / "tools/compumulator.sh", "run", "--mode", "strict", "--firmware", firmware,
             "--scenario", spec, "--out", prefix],
            cwd=ROOT, stdout=log, stderr=subprocess.STDOUT,
        )
    assert process.returncode == 0, prefix.with_suffix(".log").read_text()
    report = json.loads((prefix / "report.json").read_text())
    assert report["mode"] == "strict" and not report["failure"] and not report["diagnostics"], prefix
    assert report["clock_mhz"] == report["capture_clock_mhz"] == 360, prefix
    assert report["last_dma_frames"] == report["peak_dma_frames"] == 8, prefix
    for field in ("late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames"):
        assert not report[field], (prefix, field)
    assert report["minimum_slack_us"] > 0, prefix
    for field in ("runtime_deadline_misses", "fm1_cpu1_fault.count", "nam_lane.misses"):
        assert report["before"][field] == report["after"][field], (prefix, field)
    if script["require_cpu1_jobs"]:
        assert report["after"]["nam_lane.jobs"] > report["before"]["nam_lane.jobs"], prefix
    print(f"{prefix.name:22} CPU0 IRQ {report['cpu0_irq_percent']:6.2f}%  "
          f"peak {report['irq_peak_us']:6.2f} us  slack {report['minimum_slack_us']:6.2f} us",
          flush=True)
    return report


def routing_and_controls(firmware, out, effect):
    drive, room = (MODULES / name for name in ("RED-LLAMA-v2.llfx", "room.llfx"))
    measure(firmware, out, "room-reference", 8, [drive, room], {},
            tail_frames=9600, pcm=[dict(start=16500, end=18700, min_rms=100)])
    measure(firmware, out, "raw-after-room", 8, [drive, room, effect],
            {"2": {"ATTACK": 0, "DECAY": 20}}, tail_frames=9600,
            pcm=[dict(start=500, end=11000, min_rms=100),
                 dict(start=16500, end=18700, max_peak=1)])
    measure(firmware, out, "parallel-midi-scenes", 8, [effect, effect],
            {"0": {"CUTOFF": 31, "RES": 68}, "1": {"ENV": 0, "MODE": 1}},
            parallel=dict(pre=0, mid=1, end=2, balance=50), scenes=[3, 2, 3, 3],
            mappings=[[21, 0, 8, "stable", 0, 48], [22, 0, 32, "stable", 0, 1]],
            events=[
                dict(frame=128, expect={"fx_live.enabled": 3, "fx_live.parallel": 1,
                                        "slot0.param_byte1": 27, "slot1.param_byte1": 27}),
                dict(frame=1200, cc=22, value=127),
                dict(frame=2600, cc=21, value=127),
                dict(frame=3700, expect={"slot0.param_byte1": 48, "slot1.param_byte1": 27}),
                dict(frame=4600, scene=1),
                dict(frame=5700, expect={"fx_live.enabled": 2, "llp_edit.scene": 1}),
                dict(frame=6600, scene=2),
                dict(frame=7700, expect={"fx_live.enabled": 3, "llp_edit.scene": 2,
                                         "slot0.param_byte1": 48, "slot1.param_byte1": 27}),
                dict(frame=8300, cc=22, value=0),
            ])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--module", type=Path, default=ROOT / "build/modules/pedal-effects/env-shaper.llfx")
    args = parser.parse_args()
    out, firmware, effect = args.out.resolve(), args.firmware.resolve(), args.module.resolve()
    out.mkdir(parents=True, exist_ok=True)
    cases = [
        ("empty", [], {}),
        ("volume", [effect], {}),
        ("filter", [effect], {"0": {"MODE": 1}}),
        ("nam-volume", [MODULES / "NAM-DUAL.llfx", effect], {}),
        ("volume-filter", [effect, effect], {"1": {"MODE": 1}}),
    ]

    def run(case):
        dma, (name, files, params) = case
        return measure(firmware, out, name, dma, files, params)

    with ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(run, [(dma, case) for dma in (8, "minimal") for case in cases]))
    routing_and_controls(firmware, out, effect)


if __name__ == "__main__":
    main()
