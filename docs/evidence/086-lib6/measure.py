# SPDX-License-Identifier: GPL-3.0-only
"""Timing of the same P→Q recall and QQ, including panel debounce."""

import csv
import json
import sys
import wave
from pathlib import Path

here = Path(__file__).resolve().parent
root = Path(sys.argv[1])
memory = json.loads((here / "memory.json").read_bytes())


def measure(folder):
    spec = json.loads((folder / "scenario.json").read_bytes())
    events = spec["events"]
    path = folder / "run"
    r = json.loads((path / "report.json").read_bytes())
    assert r["provenance"]["firmware_sha256"] == memory["E-Legacy"]["digest"]
    assert r["mode"] == "strict" and not r["failure"]
    assert r["after"]["preset_epoch"] == r["before"]["preset_epoch"] + 1
    assert not r["after"]["llp_missing"]
    panel = folder.name.endswith("panel")
    if panel:
        push = [e for e in events if e.get("button") == "push"][-1]
        requested = push["frame"] + push["duration"]
        assert r["before"]["bank_active"] == 0 and r["after"]["bank_active"] == 1
    else:
        requested = next(e["frame"] for e in events if "preset" in e)
    pending = masked = frames = begin = resume = 0
    for line in (path / "blocks.jsonl").read_text().splitlines():
        b = json.loads(line)
        if not b["frames"]:
            continue
        delta = b["masked"] - masked
        masked = b["masked"]
        if delta:
            frames += delta * b["frames"]
            if not begin:
                begin = b["end"] - b["frames"]
        elif pending:
            resume = b["end"]
        pending = delta
    assert masked == r["masked_blocks"] and resume >= begin >= requested
    with wave.open(str(path / "output.wav")) as audio:
        assert (audio.getframerate(), audio.getnchannels(), audio.getsampwidth()) == (
            48000,
            2,
            3,
        )
        output = audio.readframes(audio.getnframes())
    hit = next(
        j // 6
        for j in range(6 * resume, len(output), 3)
        if abs(int.from_bytes(output[j : j + 3], "little", signed=True)) > 8388
    )

    def ms(n):
        return round(n / 48, 3)

    return {
        "case": folder.name,
        "start": requested,
        "debounce_and_dispatch_ms": ms(begin - requested),
        "masked_ms": ms(frames),
        "irq_ms": ms(resume - requested),
        "signal_ms": ms(hit - requested),
        "peak_irq_us": round(r["irq_peak_us"], 3),
        "late": r["late_blocks"],
        "overwritten": r["overwritten_blocks"],
        "diagnostics": " / ".join(d["reason"] for d in r["diagnostics"]),
    }


if __name__ == "__main__":
    cases = [root / "runI/unified-pq"] + [
        root / "placement" / ("unified-" + k)
        for k in ("cross", "full", "same", "panel")
    ]
    entries = [measure(p) for p in cases]
    with (here / "placement.csv").open("w", newline="") as out:
        writer = csv.DictWriter(out, list(entries[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(entries)
