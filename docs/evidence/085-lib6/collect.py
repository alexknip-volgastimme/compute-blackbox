#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Collect strict COMPUMULATOR evidence without silently excluding diagnostic rows."""

import argparse
import csv
import json
import math
import re
import sys

sys.path.insert(0, "tools/compumulator")
from pathlib import Path

import pcm

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent / "084-dma"))
from summarize import analyze

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("lab", type=Path)
parser.add_argument("--partial", action="store_true", help="inspect the matrix during a run")
args = parser.parse_args()
memory = json.loads((here / "memory.json").read_text())
engines = {}
raw = []
cases = {}
alerts = []


def save(name, rows):
    with (here / name).open("w", newline="") as fp:
        w = csv.DictWriter(fp, fieldnames=rows[0].keys(), lineterminator="\n")
        w.writeheader()
        w.writerows(rows)


def metrics(r):
    return dict(
        cpu0=round(r["cpu0_irq_percent"], 3),
        cpu1=round(r["cpu1_scheduled_percent"], 3),
        cpu1_work=round(r["cpu1_outside_dispatcher_percent"], 3),
        dma=r["last_dma_frames"],
        peak=round(r["irq_peak_us"], 3),
        slack=round(r["minimum_slack_us"], 3),
        late=r["late_blocks"],
        overwritten=r["overwritten_blocks"],
        gaps=r["dma_gap_frames"],
        masked=r["masked_blocks"],
        missing=r["after"].get("llp_missing"),
        startup=sum(r["before"].get(f"dma{i}.start_failures", 0) for i in range(8)),
        fault=r["failure"],
        diagnostics=" | ".join(d["reason"] for d in r["diagnostics"]),
        pcm=r["output_sha256"],
        latency=r.get("impulse_latency_frames", ""),
        jobs=r["before"].get("nam_lane.jobs", ""),
        warm=r["before"].get("slot0.budget_frames", ""),
        **r["sampled_stack_peak_bytes"],
    )


for stage in "ABCD":
    ids = {p: memory[stage + "-" + p]["digest"] for p in ("Legacy", "Modern")}
    counts = 0
    for report in sorted((args.lab / ("run" + stage)).glob("*/run/report.json")):
        path = report.parent.parent
        r = json.loads(report.read_bytes())
        assert r["mode"] == "strict"
        m = analyze(path, ids, engines)
        identity = tuple(
            r["provenance"][k] for k in ("di_pcm_sha256", "scenario_sha256", "patch_sha256", "usb_sie_ns")
        )
        assert cases.setdefault(path.name, identity) == identity, path
        epochs = r["image_epochs"][1:]
        spec = json.loads((path / "scenario.json").read_text())
        requests = [e["frame"] for e in spec["events"] if "preset" in e]
        t = "" if len(requests) != 1 or not epochs else round((epochs[0]["start"] - requests[0]) / 48, 3)
        crc = sum(a["sampled_us"] for a in r["profile"][0] if a["function"] == "fx_crc_update")
        m.update(image_ms=t, crc_sample_us=round(crc, 3), **r["sampled_stack_peak_bytes"])
        raw.append(dict(stage=stage, **m))
        counts += 1
    print(stage, counts)
    if not args.partial:
        assert counts == (34 if stage in "AD" else 14)
save("runs.csv", raw)
old = {r["case"]: r for r in raw if r["stage"] == "A"}
for line in raw:
    if line["stage"] == "A":
        continue
    base = old.get(line["case"])
    if not base:
        continue
    for name in [
        "late",
        "overwritten",
        "boot_start_failures",
        "faults",
        "misses",
        "alnk_underruns",
        "usb_underruns",
        "usb_out_lost",
        "rises",
        "failed_checks",
        "dma_end",
        "boot_faults",
    ]:
        if line[name] > base[name]:
            alerts.append((line["stage"], line["case"], name, base[name], line[name]))
    if line["diagnostics"] != base["diagnostics"]:
        alerts.append((line["stage"], line["case"], "diagnostics", line["diagnostics"]))
print("Differences to review", alerts)
extra = []
extra_meta = {}
waveforms = {}
deltas = []
for pattern in ("heavy/*/report.json", "extra/*/*/report.json", "more/*/*/report.json"):
    for path in sorted(args.lab.glob(pattern)):
        r = json.loads(path.read_bytes())
        name = path.parent.name if path.parent.name != "run" else path.parent.parent.name
        if path.parent.parent.name in ("A", "D"):
            name = path.parent.parent.name + "-" + name
        assert r["mode"] == "strict"
        stage = "A" if name.startswith("A-") else "D"
        assert r["provenance"]["firmware_sha256"] == memory[stage + "-Legacy"]["digest"]
        extra.append(dict(name=name, frames=r["frames"], **metrics(r)))
        if name.startswith(("A-", "D-")):
            k = name[2:]
            origin = r["provenance"]
            identity = tuple(
                origin[x]
                for x in ("di_pcm_sha256", "scenario_sha256", "patch_sha256", "usb_sie_ns", "warmup_ms")
            )
            assert extra_meta.setdefault(k, identity) == identity, (path, identity, extra_meta[k])
            waveforms[name] = path.parent / "output.wav"
for k in sorted(extra_meta):
    if any(stage + "-" + k not in waveforms for stage in "AD"):
        continue
    a, d = [pcm.read(waveforms[stage + "-" + k]) for stage in "AD"]
    assert len(a) == len(d) and len(a) % 2 == 0
    diff = [abs(x - y) for x, y in zip(a, d)]
    rms = math.sqrt(sum(i * i for i in diff) / len(a))
    deltas.append(
        {
            "case": k,
            "frames": len(a) // 2,
            "unequal": sum(v != 0 for v in diff),
            "peak_lsb": max(diff),
            "rms_lsb": round(rms, 5),
            "rms_dbfs": round(20 * math.log10(rms / (1 << 23)), 3) if rms else "-inf",
        }
    )
if deltas:
    save("pcm.csv", deltas)
if extra:
    save("additional.csv", extra)
if not args.partial:
    assert {r["case"] for r in raw if r["stage"] == "D"} == old.keys()
    assert len(deltas) == 20 and len(extra) == 42, (len(deltas), len(extra))
    full = []
    for stage in "AD":
        name = "full-" + stage
        path = args.lab / name
        line = re.search(
            r"^LLFX (\d+) pages 143 spares 1 nor ([\da-f]{64})$",
            path.with_suffix(".log").read_text(),
            re.MULTILINE,
        )
        assert line, name
        report = json.loads((path / "run/report.json").read_bytes())
        assert report["mode"] == "strict"
        origin = report["provenance"]
        row = analyze(path, {"Legacy": memory[stage + "-Legacy"]["digest"]}, engines)
        full.append(
            dict(
                modules=line[1],
                fixture=line[2],
                di=origin["di_pcm_sha256"],
                scenario=origin["scenario_sha256"],
                **row,
            )
        )
    for key in ("fixture", "di", "scenario", "modules"):
        assert full[0][key] == full[1][key]
    save("full.csv", full)
    for order in ("p", "q"):
        pair = [r for r in extra if r["name"] in ("A-" + order, "D-" + order)]
        assert len(pair) == 2 and pair[0]["pcm"] == pair[1]["pcm"], pair
    (here / "provenance.json").write_text(
        json.dumps(
            {
                "engines": engines,
                "extra_di_scenario": extra_meta,
                "case_di_scenario": {k: v[:2] for k, v in cases.items()},
            },
            indent=2,
        )
        + "\n"
    )
