#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Summarize strict PI32 reports without waiving any diagnostic. Run with A, C and D directories."""
import csv
import json
from pathlib import Path
import sys
import wave

DMA = {6: 8, 5: 16, 4: 32, 3: 64, 7: 128}


def analyze(path, packages=None, engines=None):
    report = json.loads((path / "run/report.json").read_bytes())
    spec = json.loads((path / "scenario.json").read_bytes())
    if packages is not None:
        profile = "Modern" if path.name.startswith("modern-") else "Legacy"
        origin = report["provenance"]
        assert origin["firmware_sha256"] == packages[profile], path
        engine = tuple(origin[key] for key in ("emulator_sha256", "patch_sha256", "usb_sie_ns"))
        assert engines.setdefault(profile, engine) == engine, path
    before, after = report["before"], report["after"]
    requests = [e["frame"] for e in spec["events"] if "preset" in e]
    checks = [e for e in report["events"] if "check" in e["event"]]
    failed = sum(any(e["state"].get(k) != n for k, n in e["event"]["check"].items()) for e in checks)
    assert len(checks) == sum("expect" in e for e in spec["events"])
    if path.name.endswith("-spill"):
        masks = [e["state"]["sync_tails.ringing"] for e in checks]
        assert not masks[0] and masks[1] and masks[2]
    assert (
        not report["failure"]
        and not failed
        and after["preset_epoch"] - before["preset_epoch"] == len(requests)
    )
    # Masked, late and overwritten counters are cumulative. Preserve both
    # startup errors and observations between first and last captured frame.
    prev = DMA[before["active_mode"]]
    rises = falls = last_mask = skipped = 0
    resume = []
    end = 0
    ticks_per_us = report["ticks_per_second"] / 1e6
    steady = []
    with (path / "run/blocks.jsonl").open() as f:
        for line in f:
            b = json.loads(line)
            size = b["frames"]
            if not size:
                continue
            rises += size > prev
            falls += size < prev
            prev = size
            delta = b["masked"] - last_mask
            end = b["end"]
            if delta:
                skipped += delta * size
            elif end > (requests[-1] if requests else 0) + 12000 and b["previous_irq_ticks"]:
                steady.append(b["previous_irq_ticks"] / ticks_per_us)
            if delta or (resume and resume[-1][1] is None):
                if delta and not (resume and resume[-1][1] is None):
                    resume.append([end - size, None])
                if not delta:
                    resume[-1][1] = end
            last_mask = b["masked"]
    assert last_mask == report["masked_blocks"]

    def count(s, field):
        return sum(s.get(f"dma{i}.{field}", 0) for i in range(8))

    # Approximation of restart only, includes command processing before park.
    # A master fade or DSP latency can delay sound after that.
    resume_ms = []
    signal_ms = []
    with wave.open(str(path / "run/output.wav")) as audio:
        assert (audio.getframerate(), audio.getnchannels(), audio.getsampwidth()) == (48000, 2, 3)
        output = audio.readframes(audio.getnframes())
    for i, t in enumerate(requests):
        upto = requests[i + 1] if i + 1 < len(requests) else end
        stop = [b for a, b in resume if t <= a < upto and b is not None]
        if stop:
            resume_ms.append(round((max(stop) - t) / 48, 3))
            # First sample above -60 dBFS on either channel after unmask.
            # This also depends on the input, Gate and LLFX state.
            hit = next(
                (
                    j // 6
                    for j in range(6 * max(stop), 6 * upto, 3)
                    if abs(int.from_bytes(output[j : j + 3], "little", signed=True)) > 8388
                ),
                None,
            )
            signal_ms.append(round((hit - t) / 48, 3) if hit is not None else "-")
    steady.sort()
    usb = report["usb"]
    return dict(
        case=path.name,
        mhz=after["clock_domain"],
        frames=report["frames"],
        loads=len(requests),
        failed_checks=failed,
        dma_start=DMA[before["active_mode"]],
        dma_end=report["last_dma_frames"],
        rises=rises,
        falls=falls,
        probes=after["dma_admission.attempts"] - before["dma_admission.attempts"],
        cpu0_irq_pct=round(report["cpu0_irq_percent"], 3),
        cpu0_display_pct=report["cpu0_firmware_percent"],
        cpu1_sched_pct=round(report["cpu1_scheduled_percent"], 3),
        cpu1_work_pct=round(report["cpu1_outside_dispatcher_percent"], 3),
        irq_us=round(report["irq_peak_us"], 3),
        min_slack_us=round(report["minimum_slack_us"], 3),
        tail_p99_us=round(steady[len(steady) * 99 // 100], 3) if steady else "",
        tail_peak_us=round(max(steady), 3) if steady else "",
        masked_blocks=last_mask,
        masked_ms=round(skipped / 48, 3),
        request_to_irq_ms="/".join(map(str, resume_ms)),
        request_to_signal_ms="/".join(map(str, signal_ms)),
        gap_frames=report["dma_gap_frames"],
        late=report["late_blocks"],
        overwritten=report["overwritten_blocks"],
        boot_faults=count(before, "faults"),
        boot_start_failures=count(before, "start_failures"),
        faults=count(after, "faults") - count(before, "faults"),
        misses=after["runtime_deadline_misses"] - before["runtime_deadline_misses"],
        alnk_underruns=count(after, "underruns") - count(before, "underruns"),
        usb_underruns=usb["underruns"],
        usb_out_lost=usb["out_lost"],
        diagnostics=" | ".join(x["reason"] for x in report["diagnostics"]),
        output_sha256=report["output_sha256"],
    )


if __name__ == "__main__":
    writer = None
    engines = {}
    manifests = {
        "A": "0.8.3-fix/manifest.json",
        "C": "0.8.4-dma/manifest-3e319356a2ed.json",
        "D": "0.8.4-dma/manifest.json",
    }
    for label, folder in zip(manifests, sys.argv[1:], strict=True):
        manifest = json.loads((Path("web/firmware") / manifests[label]).read_bytes())
        packages = {p["profile"]: p["sha256"] for p in manifest["packages"]}
        seen = set()
        for fn in sorted(Path(folder).glob("*/run/report.json")):
            row = dict(series=label, **analyze(fn.parents[1], packages, engines))
            seen.add(row["case"])
            if not writer:
                writer = csv.DictWriter(sys.stdout, fieldnames=row, lineterminator="\n")
                writer.writeheader()
            writer.writerow(row)
        if label == "A":
            reference = seen
            assert len(reference) == 34, reference
        else:
            assert seen == reference, reference ^ seen
