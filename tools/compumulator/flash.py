"""Offline byte and SPI0 mutation checks on two physical Black Box images."""
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from device_recovery import BLOCK, PROTECTED, SIZE, boot_profile


def interval(text):
    lo, hi = (int(field, 0) for field in text.split(":"))
    if not 0 <= lo < hi <= SIZE:
        raise ValueError(f"invalid physical range {text}")
    return lo, hi


def overlaps(address, length, lo, hi):
    end = address + length
    return length > 0 and ((address < hi and lo < end) or end - SIZE > lo)


def check(args):
    before, after = [path.read_bytes() for path in (args.before, args.after)]
    if not len(before) == len(after) == SIZE:
        raise ValueError("flash-check needs two complete 1 MiB images")
    ranges = [interval(text) for text in args.preserve] if args.preserve else PROTECTED
    changed = [i for i in range(0, SIZE, BLOCK) if before[i:i+BLOCK] != after[i:i+BLOCK]]
    differences = [
        {"start": lo, "end": hi, "first_difference": next(
            i for i in range(lo, hi) if before[i] != after[i])}
        for lo, hi in ranges if before[lo:hi] != after[lo:hi]
    ]
    first_write = None
    if args.trace:
        with args.trace.open() as stream:
            for line in stream:
                op = json.loads(line)
                if op["op"] in ("erase", "program") and any(
                    overlaps(op["address"], op["completed"], lo, hi) for lo, hi in ranges
                ):
                    first_write = op
                    break
    print(json.dumps({"changed_sectors": changed, "preserve": ranges, "differences": differences,
                      "first_protected_write": first_write}, indent=2))
    return int(bool(differences or first_write))
