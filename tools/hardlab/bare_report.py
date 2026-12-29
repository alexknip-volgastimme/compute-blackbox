# SPDX-License-Identifier: GPL-3.0-only
"""Compare three runs of the same Legacy bare package. Times in TIMER4 ticks."""
import argparse
import csv
import json
from pathlib import Path
import statistics
import sys


def compare(hardware, baseline, probe):
    runs = [hardware, baseline, probe]
    meta = hardware["meta"]
    for run in runs:
        m = run["meta"]
        if (len(run["rows"]) != 84 or not m["done"] or m["rc"] or m["changed"] != 3
                or m["rx"] < 4 or m["tx"] < 4 or abs(m["mhz"] - 360) > 3
                or any(m[k] != meta[k] for k in ("firmware", "sink", "size"))):
            raise ValueError("Incomplete sweep or different image, clock or worker result")
    for i, ref in enumerate(hardware["rows"]):
        row = dict(build=meta["firmware"]["build"], stage=(1, 2, 2, 2, 3, 4, 5)[i//12],
                   group=ref["group"], kernel=ref["kernel"], code=hex(ref["code"]),
                   data=hex(ref["data"]), check=ref["samples"][0]["check"])
        for name, run in zip(("hw", "base", "probe"), runs):
            r = run["rows"][i]
            samples = r["samples"]
            if (any(r[k] != ref[k] for k in ("group", "kernel", "code", "data")) or
                    len(samples) != 4 or any(s["check"] != row["check"] or not s["ticks"] for s in samples)):
                raise ValueError(f"{name} row {i} differs")
            warm = [s["ticks"] for s in samples[1:] if not s["irqs"] and (i < 72 or s["overlap"])]
            for key in ("ticks", "timer", "irqs", "handler", "overlap"):
                row[name+"_"+key] = " ".join(str(int(s[key])) for s in samples)
            row[name+"_median"] = statistics.median(warm) if warm else None
            if name != "hw":
                h, e = row["hw_median"], row[name+"_median"]
                row[name+"_absTicks"] = abs(h-e) if h and e else None
                row[name+"_relPct"] = round(100*(e-h)/h, 5) if h and e else None
        yield row


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("hardware", "baseline", "probe"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    rows = list(compare(*(json.loads(path.read_bytes()) for path in vars(args).values())))
    writer = csv.DictWriter(sys.stdout, fieldnames=rows[0], lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)
