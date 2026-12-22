#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Cold boot and short strict captures for one LIB5 image at 360 MHz."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess

from dma_admission_compumulator import MODULES, ROOT
from dma_bypass_compumulator import editor
from dma_fixed_nam_compumulator import scenario, verify
from midi_compumulator import service_frame


PAIR = ["NAM-DUAL", "CAB-IR"]
CHAINS = {
    "empty": [],
    "drive": ["RED-LLAMA-v2", *PAIR],
    "heavy": [*PAIR, "ddly", "schwarzloch"],
    "split": ["KENTAUR", "elady"],
    "scene": ["RED-LLAMA-v2", *PAIR],
    "preset": ["stereotool"],
    "usb": ["RED-LLAMA-v2"],
    "ble": [],
}
# Op 58, a shared snapshot token, and the legacy, full, RF and link pages.
BT_PAGES = {0: 56, 1: 136, 2: 128, 29: 32}


def bt_header(page):
    return bytes([58, 2, 0, 0, 0, page, 0])


def fixture(case, dma):
    if case == "ble":
        return dict(dma=dma, usb_attach_ms=1100, events=[
            dict(frame=1000 + 2500*i, midi=service_frame(0x48, bt_header(page)).hex())
            for i, page in enumerate(BT_PAGES)
        ])
    files = [MODULES / (name + ".llfx") for name in CHAINS[case]]
    if "NAM-DUAL" in CHAINS[case]:
        return scenario(files, dma, case == "scene")
    mask = (1 << len(files)) - 1
    expect = {"fx_live.enabled": mask, "llp_missing": 0}
    events = [dict(frame=128, expect=expect)]
    spec = dict(dma=dma, modules=list(map(str, files)),
                require_execution=[p.name for p in files], events=events)
    if case == "split":
        spec.update(parallel=[0, 1, 2, 50], slot0_warmup_frames=51200)
        expect["fx_live.parallel"] = 1
    if case == "usb":
        spec.update(usb_attach_ms=1100)
        events.append(editor(2000, 9, 0))
    if case == "preset":
        spec.update(presets=[dict(index=1, scenes=[1]*4)], allow_dma_gap_frames=500,
                    transitions=[dict(start=t, end=t+4000, allow=["masked", "amp"])
                                 for t in (2000, 7000)])
        events.extend([dict(frame=2000, preset=1), dict(frame=6500, expect={"llp_active": 1}),
                       dict(frame=7000, preset=0), dict(frame=11500, expect={"llp_active": 0})])
    return spec


def check(report, case, spec):
    assert report["mode"] == "strict" and not report["failure"] and not report["diagnostics"]
    assert report["clock_mhz"] == report["capture_clock_mhz"] == 360
    assert report["last_dma_frames"] == report["peak_dma_frames"] == 8
    assert not report["late_blocks"] and not report["overwritten_blocks"]
    assert report["minimum_slack_us"] > 0
    before, after = report["before"], report["after"]
    for i in range(8):
        key = f"dma{i}.faults"
        assert before[key] == after[key], key
    assert not report["dma_gap_frames"]
    for key in ("runtime_deadline_misses", "fm1_cpu1_fault.count", "fm1_cpu1_mb.rejected",
                "nam_lane.misses", "spl.misses", "spl.drops", "spl.overruns", "wet.misses"):
        assert before[key] == after[key], key
    if case != "preset":
        assert not report["masked_blocks"]
    if case == "ble":
        assert not after["bt.mode"] and not after["bt.failure"]
        frames = report["usb"]["midi_received"]
        assert len(frames) == len(BT_PAGES)
        for (page, size), frame in zip(BT_PAGES.items(), frames):
            bits = sum(v << (7*i) for i, v in enumerate(frame[1:-1]))
            body = bits.to_bytes((len(frame)-2)*7//8, "little")[6:-1]
            assert body[:8] == bt_header(page) + bytes(1) and len(body) == 8 + size
            assert service_frame(0x49, body) == bytes(frame)
    if case in ("scene", "drive", "heavy"):
        verify(report, case, spec["modules"], spec["dma"], case == "scene")
    if case == "split":
        assert before["slot0.budget_frames"] == spec["slot0_warmup_frames"]
    if case == "usb":
        usb = report["usb"]
        assert usb["rate"] == 48000 and usb["packets"] and usb["out_packets"]
        assert not usb["out_lost"] and not usb["underruns"]
        assert len(usb["midi_received"]) == 1 and not usb["midi_pending"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="FWSC beside the corresponding compute.elf")
    parser.add_argument("output", type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--case", action="append", choices=CHAINS)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)

    def run(job):
        case, dma = job
        dest = args.output / f"{case}-{dma}"
        spec = fixture(case, dma)
        path = dest.with_suffix(".json")
        path.write_text(json.dumps(spec))
        cmd = [ROOT / "tools/compumulator.sh", "run", "--mode", "strict", "--mhz", "360",
               "--firmware", args.firmware, "--scenario", path, "--out", dest]
        if case == "usb":
            cmd.extend(["--usb-playback", "--usb-capture"])
        subprocess.run(cmd, check=True)
        check(json.loads((dest / "report.json").read_bytes()), case, spec)

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = [pool.submit(run, (case, dma)) for case in args.case or CHAINS for dma in (8, "minimal")]
        for job in futures:
            job.result()


if __name__ == "__main__":
    main()
