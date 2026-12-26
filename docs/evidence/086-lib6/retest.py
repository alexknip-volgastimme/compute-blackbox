# SPDX-License-Identifier: GPL-3.0-only
"""Collect pinned native measurements and strict replay evidence, with no pedal data."""

import csv
import hashlib
import json
import re
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
sys.path[:0] = ["tools", str(here.parent / "084-dma")]
from agent_checks import agent_limits, native_layout
from summarize import analyze

root = Path(sys.argv[1])
profiles = {"unified": "Legacy", "modern": "Modern"}


def read(path):
    return json.loads(path.read_bytes())


def save(name, rows):
    with (here / (name + ".csv")).open("w") as fp:
        writer = csv.DictWriter(fp, list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def measure(stage, model):
    tree = root / ("C1" if stage == "C" else stage)
    folder = tree / "build" / ("m12-" + model)
    meta = read(folder / "manifest.json")
    fw = folder / meta["packages"][0]["file"]
    digest = sha(fw)
    assert meta["packages"][0]["sha256"] == digest
    (app,) = folder.glob("COMPUTE*.bin")
    linked = (folder / "compute.map").read_text()
    xip = int(re.search(r"^XIP\s+0x\w+\s+(0x\w+)\s", linked, re.M)[1], 16)

    def symbol(name):
        return int(re.search(r"^\s*(0x\w+)\s+" + name + " =", linked, re.M)[1], 16)

    sizes = {
        name: int(n, 16)
        for name, n in re.findall(
            r"^\s*\d+\s+(\.\w+)\s+([0-9A-Fa-f]+)\s+\w+ (?:BSS|TEXT|DATA)",
            (folder / "app-sections.txt").read_text(),
            re.M,
        )
    }
    size = app.stat().st_size
    assert size == sum(sizes[n] for n in (".text", ".ram_text", ".data"))
    metrics = dict(
        appBytes=size, flashFreeBytes=xip - size, packageBytes=fw.stat().st_size
    )
    metrics.update({"SRAM" + k: v for k, v in sizes.items() if k != ".text"})
    budget = native_layout(fw, metrics)
    capture = read(root / f"ci-{stage}-{model}/report.json")
    assert (
        capture["mode"] == "strict"
        and capture["provenance"]["firmware_sha256"] == digest
    )
    assert capture["frames"] == 12000 and capture["last_dma_frames"] == 16
    assert not capture["diagnostics"] and not capture["failure"]
    row = dict(
        stage=stage,
        profile=profiles[model],
        build=meta["build"],
        **budget,
        ram=symbol("_effect_storage_end") - symbol("_effect_storage"),
        ble=0x3F00 - sizes[".ble"],
        noinit=0x3D50 - sizes[".noinit"],
        ramtext=sizes[".ram_text"],
        states=sizes[".fx_states"],
        dsp=sizes[".fx_pool"],
        audioXip=hex(int(re.search(r"^\s*(0x\w+)\s+isr_alnk0$", linked, re.M)[1], 16)),
        appSHA=sha(app),
        fwSHA=digest,
    )
    if stage in ("C", "D"):
        assert row["dsp"] == 253952 and row["llfxBanksBytes"] >= 67072
        assert row["ble"] >= 876 and row["noinit"] >= 1008 and row["ram"] >= 4096
    return row, metrics, capture


data = {(s, m): measure(s, m) for s in ("main", "A", "B", "C", "D") for m in profiles}
save("revision", [r for r, _, _ in data.values()])
for s in "BCD":
    assert data[s, "modern"][0]["appSHA"] == data[s, "unified"][0]["appSHA"]
limits = agent_limits.limits_for(Path("tools/agent_limits.json"))
strict, changes = [], []
for (s, m), (row, metrics, r) in data.items():
    strict.append(
        dict(
            stage=s,
            profile=profiles[m],
            **{
                k: r[k]
                for k in (
                    "clock_mhz",
                    "irqs",
                    "cpu0_irq_percent",
                    "cpu1_scheduled_percent",
                    "cpu0_firmware_percent",
                    "irq_peak_us",
                    "minimum_slack_us",
                    "capture_start_tick",
                    "output_sha256",
                )
            },
            **r["sampled_stack_peak_bytes"],
        )
    )
    a = data["main", m][2]["provenance"]
    b = r["provenance"]
    assert all(
        a[k] == b[k]
        for k in ("di_pcm_sha256", "patch_sha256", "emulator_sha256", "warmup_ms")
    )
    assert r["output_sha256"] == data["main", m][2]["output_sha256"]
    if s == "D":
        for old in ("main", "A", "B", "C"):
            _, baseline, reference = data[old, m]
            checks = agent_limits.memory_checks(
                {m: baseline}, {m: metrics}, limits
            ) + agent_limits.timing_checks(reference, r, limits)
            changes.extend(
                {
                    "from": old,
                    "profile": profiles[m],
                    **{
                        key: c[key]
                        for key in (
                            "metric",
                            "base",
                            "head",
                            "increase",
                            "limit",
                            "passed",
                        )
                    },
                }
                for c in checks
            )
save("revision-dma16", strict)
save("revision-delta", changes)
if "--static" in sys.argv:
    sys.exit(0)

cases = []
for s in "ABCD":
    for m in profiles:
        for case in (
            ["pq", "qp"] if s == "C" else ["p", "q", "pq", "qp", "read", "f8", "usb"]
        ):
            d = root / ("run" + s) / (m + "-" + case)
            r = read(d / "run/report.json")
            assert r["provenance"]["firmware_sha256"] == data[s, m][0]["fwSHA"]
            assert r["mode"] == "strict" and not r["failure"]
            baseline = read(root / "runA" / d.name / "run/report.json")
            assert all(
                r["provenance"][k] == baseline["provenance"][k]
                for k in (
                    "di_pcm_sha256",
                    "modules",
                    "usb_sie_ns",
                    "emulator_sha256",
                    "patch_sha256",
                )
            )
            cases.append(dict(stage=s, **analyze(d), **r["sampled_stack_peak_bytes"]))
save("revision-audio", cases)

# Compare the same cold-start event, then move only the capture window.
phases = []
for s in ("main", "A", "B", "C", "D"):
    for delay in (0, 1500, 1517):
        path = root / (f"ci-{s}-unified" if delay == 1500 else f"ms{delay}-{s}")
        r = read(path / "report.json")
        assert r["provenance"]["firmware_sha256"] == data[s, "unified"][0]["fwSHA"]
        assert r["provenance"]["warmup_ms"] == delay and r["mode"] == "strict"
        assert not r["diagnostics"] and not r["failure"]
        phases.append(
            dict(
                stage=s,
                warmup=delay,
                boot_ms=r["boot_ms"],
                start_ms=round(
                    1000 * r["capture_start_tick"] / r["ticks_per_second"], 6
                ),
                cpu0_irq_percent=r["cpu0_irq_percent"],
                cpu1_scheduled_percent=r["cpu1_scheduled_percent"],
                peak_us=r["irq_peak_us"],
                pcm=r["output_sha256"],
            )
        )
save("revision-phase", phases)

pcm = []
for case in ("q", "p"):
    for s, folder in [
        ("A", root / "same" / ("unified-" + case)),
        ("B", root / "runB" / ("unified-" + case)),
        ("D", root / ("match-" + case)),
    ]:
        r = read(folder / "run/report.json")
        assert r["provenance"]["firmware_sha256"] == data[s, "unified"][0]["fwSHA"]
        observed = (r["before"]["slot0.budget_frames"], r["output_sha256"])
        if s == "A":
            expect = observed
            origin = r["provenance"]
        assert observed == expect
        assert all(
            origin[k] == r["provenance"][k]
            for k in (
                "di_pcm_sha256",
                "modules",
                "usb_sie_ns",
                "emulator_sha256",
                "patch_sha256",
            )
        )
        pcm.append(
            dict(
                case=case,
                stage=s,
                budget=observed[0],
                digest=observed[1],
                peak_us=r["irq_peak_us"],
            )
        )
save("revision-pcm", pcm)

traces = []
for s in ("main", "A", "B", "D"):
    for case in ["ci"] if s == "main" else ["ci", "pq"]:
        folder = root / f"xip-{s}-{case}"
        if case == "pq":
            folder /= "run"
        r = read(folder / "report.json")
        assert r["provenance"]["firmware_sha256"] == data[s, "unified"][0]["fwSHA"]
        ref = (
            data[s, "unified"][2]
            if case == "ci"
            else read(root / f"run{s}/unified-pq/run/report.json")
        )
        # The interpreter also attaches its new counter to diagnostic context.
        for diag in r["diagnostics"]:
            for block in diag["nearby_blocks"]:
                block.pop("previous_xip")
        assert all(
            r[k] == ref[k]
            for k in (
                "cpu0_irq_percent",
                "irq_peak_us",
                "minimum_slack_us",
                "output_sha256",
                "diagnostics",
            )
        )
        with (folder / "blocks.jsonl").open() as fp:
            peak = max(map(json.loads, fp), key=lambda x: x["previous_irq_ticks"])
        scale = r["ticks_per_second"] / 1e6
        irq = peak["previous_irq_ticks"] / scale
        assert abs(irq - r["irq_peak_us"]) < 1e-6
        stall = peak["previous_xip"] / scale
        traces.append(
            dict(
                stage=s,
                case=case,
                peak_frame=peak["end"],
                irq_us=round(irq, 6),
                xip_us=stall,
                residual_us=round(irq - stall, 6),
                all_xip_us=r["xip_ticks"] / scale,
                irq_pct=r["cpu0_irq_percent"],
            )
        )
save("revision-xip", traces)

suite = []
for folder, model, s, count in [
    ("heavy", "unified", "A", 10),
    ("heavy", "unified", "D", 10),
    ("covered", "modern", "D", 16),
]:
    prefix = (s + "-") if folder == "heavy" else ""
    files = sorted((root / folder).glob(prefix + "*/report.json"))
    assert len(files) == count
    for p in files:
        r = read(p)
        assert r["provenance"]["firmware_sha256"] == data[s, model][0]["fwSHA"]
        assert r["mode"] == "strict" and not r["failure"]
        if folder == "heavy" and s == "D":
            baseline = read(p.parent.parent / ("A-" + p.parent.name[2:]) / p.name)
            for k in (
                "di_pcm_sha256",
                "scenario_sha256",
                "modules",
                "ir_sha256",
                "emulator_sha256",
                "patch_sha256",
                "warmup_ms",
            ):
                assert r["provenance"][k] == baseline["provenance"][k], (p, k)
        suite.append(
            dict(
                stage=s,
                profile=profiles[model],
                case=p.parent.name.removeprefix(prefix),
                **{
                    k: r[k]
                    for k in (
                        "last_dma_frames",
                        "cpu0_irq_percent",
                        "cpu1_scheduled_percent",
                        "irq_peak_us",
                        "minimum_slack_us",
                        "late_blocks",
                        "overwritten_blocks",
                        "masked_blocks",
                        "output_sha256",
                    )
                },
                diagnostics=" | ".join(x["reason"] for x in r["diagnostics"]) or "—",
                usb_out_lost=r["usb"]["out_lost"],
                usb_underruns=r["usb"]["underruns"],
                misses=r["after"]["runtime_deadline_misses"]
                - r["before"]["runtime_deadline_misses"],
                **r["sampled_stack_peak_bytes"],
            )
        )
save("revision-stress", suite)

# These deliberate overloads must remain separate from normal music replays.
if "--live" in sys.argv:
    live = []
    for model, profile in profiles.items():
        for case in ("editor", "transient", "sustained"):
            for s in "D" if case == "editor" else "BD":
                path = root / (("rise-" if s == "B" else "") + model + "-" + case)
                r = read(
                    path / ("editor-live" if case == "editor" else case) / "report.json"
                )
                assert not r["failure"] and r["mode"] == "strict"
                origin = r["provenance"]
                assert origin["firmware_sha256"] == data[s, model][0]["fwSHA"]
                if s == "B":
                    old = origin
                elif case != "editor":
                    for k in (
                        "di_pcm_sha256",
                        "modules",
                        "emulator_sha256",
                        "patch_sha256",
                        "warmup_ms",
                    ):
                        assert origin[k] == old[k], (k, case)

                def delta(k):
                    return r["after"][k] - r["before"][k]

                live.append(
                    dict(
                        stage=s,
                        profile=profile,
                        case=case,
                        frames=r["frames"],
                        replies=len(r["usb"]["midi_received"]),
                        dma=r["last_dma_frames"],
                        late=r["late_blocks"],
                        overwritten=r["overwritten_blocks"],
                        misses=delta("runtime_deadline_misses"),
                        faults8=delta("dma6.faults"),
                        faults16=delta("dma5.faults"),
                        irq_peak_us=r["irq_peak_us"],
                        slack_us=r["minimum_slack_us"],
                        cpu0_irq_percent=r["cpu0_irq_percent"],
                        cpu1_scheduled_percent=r["cpu1_scheduled_percent"],
                        **r["sampled_stack_peak_bytes"],
                        diagnostics=" | ".join(
                            sorted(set(x["reason"] for x in r["diagnostics"]))
                        )
                        or "—",
                    )
                )
    save("revision-live", live)
