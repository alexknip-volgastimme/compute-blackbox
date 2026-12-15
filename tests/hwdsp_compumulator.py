#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the diagnostic via stock USB SysEx on the Black Box board model."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import wave

from midi_compumulator import service_frame


def request(page, *args):
    return service_frame(0x48, [65, 1, 0, 0, 0, page & 255, page >> 8, *args]).hex()


def decode(message):
    if message[0] != 0xf0 or message[-1] != 0xf7:
        return None
    bits = sum(value << (7*i) for i, value in enumerate(message[1:-1]))
    data = bits.to_bytes((7 * (len(message)-2)) // 8, "little")
    if data[:3] != bytes([0, 0x59, 0x49]) or data[6] != 65:
        return None
    size = int.from_bytes(data[3:5], "little")
    assert len(data) == 7+size and sum(data[6:]) & 255 == 255, data.hex()
    page, status = struct.unpack_from("<HB", data, 11)
    assert status == 0, (page, status)
    return page, data[14:-1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--dma", type=int, choices=(8, 16), default=8)
    parser.add_argument("--isolated", action="store_true")
    parser.add_argument("--module", type=Path)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    # ALL, including the three concurrent units. Isolated targets the EQ family.
    row_count = 9 if args.isolated else 82
    read_at = 14400
    events = [{"frame": 240, "midi": request(0, 3 if args.isolated else 5, int(args.isolated))}]
    for index, page in enumerate([1, 2, 3, *range(16, 16+row_count)]):
        events.append({"frame": read_at+index*144, "midi": request(page)})
    scenario = args.out / "scenario.json"
    script = {"events": events}
    if args.isolated:
        script.update(allow_dma_gap_frames=read_at, transitions=[
            {"start": 240, "end": read_at, "allow": ["masked", "amp"]}
        ])
    else:
        script["latency_impulse_frame"] = 4800
    scenario.write_text(json.dumps(script))
    signal = args.out / "input.wav"
    with wave.open(str(signal), "wb") as wav:
        wav.setparams((2, 2, 48000, 0, "NONE", ""))
        samples=bytearray(4*(events[-1]["frame"]+960))
        struct.pack_into("<hh",samples,4800*4,8192,-8192)
        wav.writeframes(samples)
    result = args.out / "capture"
    cli = ["tools/compumulator.sh", "run", "--firmware", str(args.firmware),
           "--mode", "strict", "--input", str(signal), "--scenario", str(scenario),
           "--out", str(result), "--dma", str(args.dma), "--mhz", "360"]
    if args.module:
        cli += ["--module", str(args.module)]
    proc = subprocess.run(cli, check=False)
    report = json.loads((result / "report.json").read_text())
    pages = dict(reply for msg in report["usb"]["midi_received"] if (reply := decode(msg)))
    header = struct.unpack("<11I", pages[1])
    assert header[:7] == (1, 4, row_count, 0, args.dma, 48000, 360), header
    assert header[9] == 0 and pages[0] == b"", pages
    windows = {name: struct.unpack("<12I", pages[i]) for i, name in ((2, "baseline"), (3, "diagnostic"))}
    assert not any(windows["diagnostic"][6:7]), windows
    if not args.isolated:
        assert proc.returncode == 0 and windows["diagnostic"][7] > 0, report["diagnostics"]
        assert report["impulse_latency_frames"] is not None, report["diagnostics"]
        if args.module:
            assert windows["diagnostic"][5] > 0, windows
    rows = [struct.unpack("<8I4i2I", pages[16+i]) for i in range(row_count)]
    for row in rows:
        assert row[3] == int(row[:3] == (1, 32, 1)), row
    (args.out / "hwdsp.json").write_text(json.dumps({
        "evidence": "COMPUMULATOR model", "dma": args.dma, "isolated": args.isolated,
        "header": header, "windows": windows, "rows": rows,
        "impulse_latency_frames": report.get("impulse_latency_frames"),
        "late_blocks": report["late_blocks"], "dma_gap_frames": report["dma_gap_frames"],
    }, indent=2)+"\n")
    print(f"PASS Hardware DSP USB MIDI, DMA{args.dma}, {len(rows)} cases")


if __name__ == "__main__":
    main()
