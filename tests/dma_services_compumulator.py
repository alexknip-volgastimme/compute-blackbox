# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the LIB5 Master EQ panel and live duplex streaming at 360 MHz."""

import argparse
import json
from pathlib import Path
import subprocess

from dma_admission_compumulator import MODULES, ROOT
import master_eq_compumulator as eq


def check(report):
    assert report["mode"] == "strict" and not report["failure"] and not report["diagnostics"]
    assert report["clock_mhz"] == report["capture_clock_mhz"] == 360
    assert not report["dma_gap_frames"] and not report["late_blocks"]
    assert not report["overwritten_blocks"] and not report["masked_blocks"]
    assert report["minimum_slack_us"] > 0
    for key in ("runtime_deadline_misses", "fm1_cpu1_fault.count", "fm1_cpu1_mb.rejected",
                *(f"dma{i}.faults" for i in range(8))):
        assert report["after"][key] == report["before"][key], key


def master(fw, out):
    panel = eq.Panel()
    panel.open()
    panel.turn(1)
    panel.check(**{"master_eq_prefs.selected": 1, "master_eq.left": 0})
    panel.hold()
    for steps, field, delta in [(3, 3, 4), (1, 4, -4)]:
        panel.turn(steps)
        panel.hold()
        panel.check(master_eq_field=field, master_eq_edit=1)
        panel.turn(delta)
        if field == 3:
            panel.hold()
    panel.check(**{"master_eq_prefs.selected": 1, "master_eq.left": 0, "nam_lane.misses": 0})
    nor = eq.fixture(out / "master.nor", eq.NAM_CAB, eq.SLOTS, overclock="off")
    report, _ = eq.render(out, "master", fw, nor, panel.events, panel.at + 1024)
    check(report)
    eq.dma_check(report, 2)


def usb_scenes():
    modules = ["poly24.llfx", "organoid.llfx", "nebelmaschine.llfx"]
    return {
        "dma": 32, "dsp_limit": 80, "usb_attach_ms": 2200,
        "modules": [str(MODULES / name) for name in modules], "require_execution": modules,
        "parameters": {
            "0": {"DRIVE": 90, "Q": 40, "FLATTEN": 97, "ATTACK": 0, "RELEASE": 600,
                  "DRIFT": 100, "DRIFT RATE": 56, "DRY": 0, "WET": 49, "LOWER": 69, "UPPER": 78},
            "1": {"16'": 50, "THRESHOLD": 25},
            "2": {"SPREAD": 2, "WIDTH": 0, "FEEDBACK": 28},
        },
        "scenes": [7, 5, 7, 5],
        "events": [
            {"frame": 128, "expect": {"fx_live.enabled": 7}},
            {"frame": 5000, "scene": 1},
            {"frame": 8000, "expect": {"fx_live.enabled": 5}},
            {"frame": 12000, "scene": 2},
            {"frame": 18000, "expect": {"fx_live.enabled": 7}},
        ],
    }


def duplex(fw, out, di, name, scenario):
    spec = out / (name + ".json")
    spec.write_text(json.dumps(scenario))
    subprocess.run([ROOT / "tools/compumulator.sh", "run", "--mode", "strict", "--firmware", fw,
                    "--input", di, "--scenario", spec, "--out", out / name,
                    "--usb-capture", "--usb-playback", "--warmup-ms", "3200"], check=True)
    report = json.loads((out / name / "report.json").read_bytes())
    check(report)
    assert report["last_dma_frames"] == report["peak_dma_frames"] == scenario["dma"]
    assert report["after"]["adaptive_services"] == 12
    usb = report["usb"]
    assert usb["rate"] == 48000 and usb["packets"] == usb["out_packets"] > 0
    assert not usb["out_lost"] and not usb["underruns"]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("di", type=Path, help="48 kHz WAV with at least 18001 frames")
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    master(args.firmware.resolve(), args.out.resolve())
    drive = "RED-LLAMA-v2.llfx"
    duplex(args.firmware, args.out, args.di, "usbdrive", {
        "usb_attach_ms": 2200, "dma": 8, "modules": [str(MODULES / drive)],
        "require_execution": [drive],
        "events": [{"frame": 128, "expect": {"fx_live.enabled": 1, "llp_missing": 0}}],
    })
    duplex(args.firmware, args.out, args.di, "usb", usb_scenes())
