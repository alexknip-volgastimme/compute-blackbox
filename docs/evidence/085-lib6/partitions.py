#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Separate SPL partition time from cumulative NAM jobs. Does not change the phase.py test."""

import hashlib
import json
import math
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, "tools/compumulator")
import pcm

if sys.argv[1] == "run":
    import cli

    import symbols

    symbols.WATCH.extend(["spl.offset", "spl.block", "spl.phase", "nam_lane.balance", "nam_lane.bank"])
    sys.exit(cli.main())

lab = Path(sys.argv[1])
dest = lab / "timing"
dest.mkdir(exist_ok=True, parents=True)
fw_a, fw_d = [next((Path(tree) / "build/m12-unified").glob("*.fwsc")) for tree in sys.argv[2:4]]
results = {}


def load(folder):
    report = json.loads((folder / "report.json").read_bytes())
    assert report["mode"] == "strict" and not report["failure"] and not report["diagnostics"]
    assert report["last_dma_frames"] == 8 and report["minimum_slack_us"] > 0
    return report


def run(fw, spec, out, audio=None):
    if not (out / "report.json").exists():
        cmd = [
            sys.executable,
            __file__,
            "run",
            "--mode",
            "strict",
            "--mhz",
            "360",
            "--firmware",
            fw,
            "--scenario",
            spec,
            "--out",
            out,
        ]
        if audio:
            cmd.extend(["--input", audio])
        subprocess.run(cmd, check=True)
    return load(out)


def position(report, when):
    s = report[when]
    return s["spl.sequence"] * s["spl.block"] + s["spl.offset"]


def diff(first, second, pad):
    a = pcm.read(first / "output.wav")
    d = pcm.read(second / "output.wav")[pad * 2 :]
    assert len(a) == len(d) == 24000
    delta = [abs(x - y) for x, y in zip(a, d)]
    rms = math.sqrt(sum(x * x for x in delta) / len(delta))
    return {
        "prefix": pad,
        "unequal": sum(x != 0 for x in delta),
        "peak_lsb": max(delta),
        "rms_dbfs": round(20 * math.log10(rms / (1 << 23)), 3) if rms else "-inf",
        "first_frame": next((i // 2 for i, x in enumerate(delta) if x), None),
    }


def compare(label, src, shifted, pad, out, fw, spec, audio, move_events, move_scene=0):
    assert 0 <= pad < 1024
    signal = pcm.read(src / "input.wav")
    assert signal == pcm.read(shifted / "input.wav")
    if move_events:
        config = json.loads(spec.read_bytes())
        for event in config["events"]:
            event["frame"] += pad
            if "scene" in event:
                event["frame"] += move_scene
        spec = out.with_suffix(".json")
        spec.write_text(json.dumps(config))
    pcm.wav(audio, [0] * (2 * pad) + list(signal))
    report = run(fw, spec, out, audio)
    assert report["provenance"]["firmware_sha256"] == load(shifted)["provenance"]["firmware_sha256"]
    assert report["provenance"]["di_pcm_sha256"] == hashlib.sha256(pcm.little(pcm.read(audio))).hexdigest()
    assert report["provenance"]["scenario_sha256"] == hashlib.sha256(spec.read_bytes()).hexdigest()
    results[label] = diff(src, out, pad)
    return report


drive = [lab / "heavy" / (stage + "-drive-8") for stage in "AD"]
watch = []
for fw, src in zip((fw_a, fw_d), drive):
    record = run(fw, src.with_suffix(".json"), dest / src.name)
    reference = load(src)
    assert record["output_sha256"] == reference["output_sha256"]
    for key in ("firmware_sha256", "scenario_sha256", "di_pcm_sha256"):
        assert record["provenance"][key] == reference["provenance"][key]
    watch.append(record)
    results[src.name] = {
        k: record["before"][k]
        for k in ("spl.sequence", "spl.block", "spl.offset", "nam_lane.jobs", "nam_lane.split")
    }

a, d = watch
delta = position(a, "before") - position(d, "before")
jobs = (a["before"]["nam_lane.jobs"] - d["before"]["nam_lane.jobs"]) * 8
results["drive-8-nam"] = diff(drive[0], lab / "phase/drive-8", jobs)
aligned = compare(
    "drive-8-spl",
    *drive,
    delta,
    dest / "aligned",
    fw_d,
    drive[1].with_suffix(".json"),
    dest / "padding.wav",
    False,
)
assert position(aligned, "after") == position(a, "after")
for name in ("scene-8", "scene-minimal"):
    src, changed = [lab / "more" / s / name for s in "AD"]
    prefix = (load(src)["before"]["nam_lane.jobs"] - load(changed)["before"]["nam_lane.jobs"]) * 8
    rep = compare(
        name,
        src,
        changed,
        prefix,
        dest / name,
        fw_d,
        changed.with_suffix(".json"),
        dest / (name + ".wav"),
        True,
    )
    assert rep["after"]["nam_lane.jobs"] == load(src)["after"]["nam_lane.jobs"]
    assert rep["after"]["llp_edit.scene"] == 1
    active = "slot0.budget_frames"
    reference = load(src)["after"][active]
    correction = rep["after"][active] - reference
    results[name].update(
        active_A=reference, active_D=load(changed)["after"][active], active_D_padded=rep["after"][active]
    )
    # Measure the foreground response to delaying just the command. Do
    # not pick a time from the rendered audio. Retain the mismatch above.
    edge = compare(
        name + "-edge",
        src,
        changed,
        prefix,
        dest / (name + "-edge"),
        fw_d,
        changed.with_suffix(".json"),
        dest / (name + ".wav"),
        True,
        correction,
    )
    step = rep["after"][active] - edge["after"][active]
    results[name + "-edge"].update(command_shift=correction, active_D=edge["after"][active], step=step)
    # Add whole CAB partitions of *silence* until the predicted switch
    # edge coincides, moving the DI and the command together.
    block = a["before"]["spl.block"]
    assert step > 0
    cycles = next(k for k in range(step + 1) if (k * block + correction) % step == 0)
    key = name + "-sync"
    synced = compare(
        key,
        src,
        changed,
        prefix + cycles * block,
        dest / key,
        fw_d,
        changed.with_suffix(".json"),
        dest / (key + ".wav"),
        True,
    )
    results[key].update(active_D=synced["after"][active], active_A=reference)
    # A full polling period can remain. Change only the command time
    # by the measured number of active frames, never the output samples.
    remaining = synced["after"][active] - reference
    assert remaining % step == 0
    exact = compare(
        name + "-active",
        src,
        changed,
        prefix + cycles * block,
        dest / (name + "-active"),
        fw_d,
        changed.with_suffix(".json"),
        dest / (key + ".wav"),
        True,
        remaining,
    )
    results[name + "-active"].update(
        command_shift=remaining, active_D=exact["after"][active], active_A=reference
    )
body = json.dumps(results, indent=2)
print(body)
Path(__file__).with_name("partitions.json").write_text(body + "\n")
assert results["drive-8-spl"]["unequal"] == 0
for key in ("scene-8-active", "scene-minimal-active"):
    assert results[key]["active_A"] == results[key]["active_D"] and results[key]["unequal"] == 0
