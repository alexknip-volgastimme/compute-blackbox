# SPDX-License-Identifier: GPL-3.0-only
"""Decode ALNK bank observations bracketing the IRQ capture. All times in TIMER4 ticks."""
import csv
import json
from pathlib import Path
import statistics
import sys


def delta(a, b):
    return ((a-b+2**31) % 2**32)-2**31


def edges(page):
    if page[24:26] != [12, 12]:
        raise ValueError("Incomplete bank capture")
    rx, tx = page[:12], page[12:24]
    period = statistics.median(delta(b, a) for v in (rx, tx) for a, b in zip(v, v[1:]))
    if period <= 0:
        raise ValueError("Invalid bank period")
    phase = [(delta(t, r)+period/2) % period - period/2 for r, t in zip(rx, tx)]
    return period, phase


def decode(data):
    meta, rows = data["meta"], data["rows"]
    if not meta["done"] or meta["size"] or len(rows) != meta["changed"]*3:
        raise ValueError("Not a finished ALNK capture")
    for j in range(0, len(rows), 3):
        first, irq, last = rows[j:j+3]
        frames, method, cpu1, startup = first[28:]
        period, a = edges(first)
        _, b = edges(last)
        samples = [(irq[i], irq[i+1] & 3, irq[i+1] >> 8) for i in range(0, 2*irq[24], 2)]
        gaps = [delta(y[0], x[0]) for x, y in zip(samples, samples[1:]) if delta(y[0], x[0]) < period/2]
        dispatch = [t for _, _, t in samples]
        yield dict(run=j//3, frames=frames, method=["sdk", "pair", "gate", "tx-first", "rx-first", "paired-stop", "tx-stop"][method],
                   worker=cpu1, enableTicks=startup, period=period,
                   phaseStart=statistics.median(a), phaseEnd=statistics.median(b),
                   minPhase=min(a+b), maxPhase=max(a+b), maxPollStep=max(first[26], last[26]),
                   simultaneous=first[27]+last[27], irq=irq[24], rx=irq[25], tx=irq[26],
                   events="".join("?TRB"[m] for _, m, _ in samples),
                   entryGap=statistics.median(gaps) if gaps else None,
                   handlerMedian=statistics.median(dispatch) if dispatch else None,
                   faultsCumulative=irq[27])


if __name__ == "__main__":
    result = list(decode(json.loads(Path(sys.argv[1]).read_bytes())))
    writer = csv.DictWriter(sys.stdout, fieldnames=result[0], lineterminator="\n")
    writer.writeheader()
    writer.writerows(result)
