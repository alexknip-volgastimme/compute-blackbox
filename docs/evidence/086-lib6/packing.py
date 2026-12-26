# SPDX-License-Identifier: GPL-3.0-only
"""Replay stage one with actual editor plans. Run from repository root."""

import csv
import io
import json
import subprocess
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent / "085-lib6"))
import model as m


def old(path):
    return subprocess.check_output(["git", "show", "18b5aa89:web/" + path])


def original(path):
    return [
        (x["name"], old(str(Path(path).parent / x["file"])))
        for x in json.loads(old(path))["modules"]
    ]


def plan(entries):
    sizes = [len(x) for _, x in entries]
    ids = json.loads(
        subprocess.check_output(
            [
                "node",
                "--input-type=module",
                "-e",
                "import {planPacking} from './web/packing.js'; console.log(JSON.stringify(planPacking("
                + json.dumps(sizes)
                + ")))",
            ]
        )
    )
    assert sorted(ids) == list(range(len(entries)))
    return [entries[i] for i in ids]


def cost(entries, mode):
    half = mode == "2x1920"
    unit = 1920 if half else 3840
    full = programs = erases = moved = 0
    bins = []
    for _, data in entries:
        n, t = divmod(len(data), unit)
        full += n
        t = (t + 15) & ~15
        if not t:
            continue
        options = [(b, i) for i, b in enumerate(bins) if b + t <= unit]
        v, i = (
            (options[0] if mode == "first" else max(options))
            if options
            else (0, len(bins))
        )
        if v:
            bins.pop(i)
        bins.append(v + t)
        moved += v
        programs += (v + t + 255) // 256
        erases += 1
    pages = (len(bins) + full + int(half)) // (1 + half)
    if mode == "merge":
        while len(bins) > 1:
            bins.sort()
            if bins[0] + bins[1] > unit:
                break
            bins.append(bins.pop(0) + bins.pop(0))
            pages -= 1
            erases += 1
            programs += (bins[-1] + 255) // 256
    if mode in ("current", "editor"):
        lib = m.Library(m.pages(48), mutable=True).fill(entries)
        assert len(lib.used) == pages
        assert lib.lost == len(bins) * unit - sum(bins)
    # Count page commands for sequential inserts incl. A/B; half sectors are a lower bound only.
    a = full + erases + len(entries)
    p = full * 15 + programs + len(entries) * 14
    return (
        pages,
        pages * 3840 - sum(len(x) for _, x in entries),
        pages * 3840 - (full * unit + sum(bins)),
        a if not half else "-",
        p if not half else "-",
    )


out = io.StringIO()
w = csv.writer(out, lineterminator="\n")
w.writerow(
    [
        "sample",
        "count",
        "mode",
        "sectors",
        "slack_incl_padding",
        "holes",
        "erase",
        "program",
    ]
)
for tag, read in [("085", original), ("086", m.read)]:
    basic = read("basic/manifest.json")
    modules = sorted(read("modules/catalog.json"), key=lambda x: len(x[1]))
    for name, entries in [
        ("basic", basic),
        ("small", modules[:124]),
        ("mixed", basic + m.named_resources()[1:2] + m.named_resources()[3:]),
    ]:
        for mode in ("current", "first", "editor", "merge", "2x1920"):
            sample = plan(entries) if mode == "editor" else entries
            values = cost(sample, mode)
            w.writerow([tag + name, len(entries), mode, *values])
            if tag + name == "085small" and mode == "current":
                assert values[0] == 142 and values[2] == 26192
(here / "packing.csv").write_text(out.getvalue())
print(out.getvalue())
