# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the actual ADD path with stale SRAM and a veto on the exact graph."""
import argparse
import json
import math
from pathlib import Path
import struct
import subprocess
import wave

from dma_admission_compumulator import MODULES, ROOT, RATE, command, fixture, status
from midi_compumulator import service_frame


def editor(frame, op, index, payload=b""):
    body = struct.pack("<BIH", op, frame, index) + payload
    return dict(frame=frame, midi=service_frame(0x48, list(body)).hex())


def simulate(fw, out, spec, frames, mhz, *, overload=False):
    out.parent.mkdir(parents=True, exist_ok=True)
    source, scenario = out.with_suffix(".wav"), out.with_suffix(".json")
    with wave.open(str(source), "wb") as stream:
        stream.setparams((1, 2, RATE, 0, "NONE", ""))
        period = [round(4500 * math.sin(2 * math.pi * i / 240)) for i in range(240)]
        stream.writeframes(struct.pack("<240h", *period) * (frames // 240))
    scenario.write_text(json.dumps(spec))
    test = subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict", "--mhz", str(mhz),
                           "--firmware", fw.resolve(), "--input", source.resolve(),
                           "--scenario", scenario.resolve(), "--out", out.resolve()])
    r = json.loads((out/"report.json").read_bytes())
    if overload:
        assert test.returncode == 1 and not r["failure"] and r["diagnostics"] and r["late_blocks"]
        return r
    test.check_returncode()
    assert not r["failure"] and not r["diagnostics"]
    assert not r["late_blocks"] and not r["overwritten_blocks"] and not r["after"]["wet.misses"]
    return r


def history(fw, work, effect, mhz, baseline=False, prefix=()):
    files = [*prefix, effect]
    slot = len(prefix)
    spec = dict(dma="minimal", modules=list(map(str, files)), stale_dma_history=True,
                events=[dict(frame=1000, dma_veto=0xf8), command(2200, 10, slot),
                        dict(frame=5500, expect={"fx_live.enabled": (1 << slot) - 1}),
                        command(6800, 7, slot, effect)],
                allow_dma_gap_frames=500, transitions=[dict(start=2000, end=31000, allow=["masked", "amp"])])
    out = work / ("veto-" + str(slot) + "-" + effect.stem)
    r = simulate(fw, out, spec, 34800, mhz)
    before, after = r["before"], r["after"]
    assert before["timings.last_used"] == (165 if baseline else 0)
    assert before["fx_live.enabled"] == (2 << slot) - 1
    assert r["events"][0]["state"]["observing.probe_failed"] == 0xf8
    assert list(map(status, r["usb"]["midi_received"])) == [0, 6 if baseline else 0]
    assert after["dma_admission.attempts"] == before["dma_admission.attempts"] + int(not baseline)
    assert r["last_dma_frames"] == 8
    if baseline:
        assert after["fx_live.enabled"] == (1 << slot) - 1
        # Both release pairs use the same XIP origin in firmware/app.ld.
        pc = after["adaptive_reason"] - 0x02000120
        text = (fw.parent / "text.bin").read_bytes()
        assert 0 <= pc < len(text) and text[pc:].startswith(b"No compatible DMA\0")
        return r["events"][0]["history_record"]
    assert after["fx_live.enabled"] == before["fx_live.enabled"]
    assert after[f"slot{slot}.crc"] == before[f"slot{slot}.crc"]
    assert after["dma_admission.result"] == 7 and after["dma_admission.selected"] == 8
    assert after["dma_admission.blocks"] >= 6144 // 8
    assert 0 < after["dma_admission.peak"] <= after["dma_admission.interval"] * .90
    assert after["observing.qualified"] == 1 << 6
    for field in ("fault_mask", "budget", "probe_failed"):
        assert after["observing." + field] == 0xb8
    if before["wet.submitted"]:
        assert after["wet.submitted"] > before["wet.submitted"]
    blocks = list(map(json.loads, (out/"blocks.jsonl").read_text().splitlines()))
    muted = [b for b in blocks if not b["amp"] and b["end"] >= 6800]
    assert muted and blocks[-1]["amp"] and all(b["frames"] == 8 for b in muted)
    duration = muted[-1]["end"] - muted[0]["end"] + 8
    print(effect.stem, "muted ms", round(1000 * duration / RATE, 2), "probe frames",
          12000 + after["dma_admission.blocks"] * 8)
    return r["events"][0]["history_record"]


def restart_and_add(fw, work, effect, mhz, baseline, record):
    # Carry exactly one vetoed record across boot. No runtime injection.
    spec = dict(dma="minimal", modules=[], library_modules=[str(effect)], stale_dma_history=record,
                events=[command(2400, 7, 0, effect)], allow_dma_gap_frames=500,
                transitions=[dict(start=2400, end=8500, allow=["masked", "amp"])])
    r = simulate(fw, work/"restart", spec, 12000, mhz)
    assert not r["before"]["fx_live.enabled"]
    assert r["before"]["timings.last_used"] == int(baseline)
    assert list(map(status, r["usb"]["midi_received"])) == [6 if baseline else 0]
    assert r["after"]["fx_live.enabled"] == int(not baseline)
    assert r["after"]["dma_admission.attempts"] == 0 and r["last_dma_frames"] == 8
    print("PASS first ADD after residual graph record", effect.stem)


def new_and_add(fw, work, effect, mhz, cycles, empty=False):
    # Read a real ED_STATE revision, then replay on the same initial NOR.
    spec = dict(dma="minimal", modules=[] if empty else [str(MODULES/"computressor.llfx")],
                library_modules=[str(effect)], events=[editor(1200, 35, 0)])
    probe = simulate(fw, work/"revision", spec, 4800, mhz)
    msg, = probe["usb"]["midi_received"]
    wire = sum(x << (7*i) for i, x in enumerate(msg[1:-1])).to_bytes(256, "little")
    assert wire[6] == 35 and wire[13] == 0
    events = [editor(1200, 38, 24, wire[14:18]), dict(frame=6500, expect={"fx_live.enabled": 0})]
    windows = [dict(start=1200, end=6400, allow=["masked", "amp"])]
    for i in range(cycles):
        frame = 7200 + 9600*i
        events.extend([command(frame, 7, 0, effect), dict(frame=frame+4200, expect={"fx_live.enabled": 1}),
                       command(frame+4800, 10, 0), dict(frame=frame+8800, expect={"fx_live.enabled": 0})])
        windows.extend(dict(start=t, end=t+3900, allow=["masked", "amp"]) for t in (frame, frame+4800))
    spec.update(events=events, allow_dma_gap_frames=500, transitions=windows)
    r = simulate(fw, work/"new-add", spec, 9600 * (cycles+1), mhz)
    assert list(map(status, r["usb"]["midi_received"])) == [0] * (1+2*cycles)
    assert r["last_dma_frames"] == 8 and r["after"]["dma_admission.attempts"] == 0
    print("PASS NEW and", cycles, "ADD/REMOVE cycles")


def retry_overload(fw, work):
    work.mkdir(parents=True, exist_ok=True)
    bad = fixture(work.resolve(), "OVERLOAD", 1, "0x444d4102")
    gate = MODULES/"HARD-GATE.llfx"
    def unchanged(frame, attempts):
        return dict(frame=frame, expect={"fx_live.enabled": 3, "dma_admission.attempts": attempts})
    spec = dict(dma="minimal", modules=[str(MODULES/f) for f in ("computressor.llfx", "poly-octave.llfx")],
                library_modules=[str(bad), str(gate)], allow_dma_gap_frames=500,
                events=[command(5000, 7, 1, bad), unchanged(80000, 1),
                        command(85000, 7, 1, bad), unchanged(114000, 1),
                        command(136000, 7, 1, bad), unchanged(219000, 2),
                        command(222000, 7, 2, gate)],
                transitions=[dict(start=t, end=t+n, allow=["masked", "amp"]) for t,n in
                             [(5000,74000), (85000,5000), (136000,81000), (222000,6500)]])
    out = work/"retry"
    r = simulate(fw, out, spec, 232800, 360, overload=True)
    assert list(map(status, r["usb"]["midi_received"])) == [6, 6, 6, 0]
    assert r["after"]["fx_live.enabled"] == 7 and r["last_dma_frames"] == 8
    assert r["after"]["dma_admission.attempts"] == 2 and r["after"]["dma_admission.faults"]
    for field in ("slot0.crc", "slot0.state", "slot1.crc", "slot1.state"):
        assert r["before"][field] == r["after"][field]
    windows = [(5000,79000), (136000,217000)]
    for d in r["diagnostics"]:
        assert any(lo <= d["frame"] < hi for lo,hi in windows), d["reason"]
    blocks = list(map(json.loads, (out/"blocks.jsonl").read_text().splitlines()))
    assert blocks[-1]["amp"] and all(b["amp"] for b in blocks if 80000 <= b["end"] < 136000)
    for prev, b in zip(blocks, blocks[1:]):
        if any(b[k] != prev[k] for k in ("late", "overwritten")):
            assert not b["amp"] and any(lo <= b["end"] < hi for lo,hi in windows)
    print("PASS muted overload, cooldown, remeasurement, rollback and subsequent ADD")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--module", type=Path, default=MODULES/"HARD-GATE.llfx")
    parser.add_argument("--mhz", type=int, choices=[360,396], default=360)
    parser.add_argument("--baseline", action="store_true")
    parser.add_argument("--empty", action="store_true", help="also exercise NEW from a cold empty chain")
    parser.add_argument("--stress", action="store_true", help="also force two real deadline failures at 360 MHz")
    parser.add_argument("--cycles", type=int, default=1)
    args = parser.parse_args()
    record = history(args.firmware, args.output, args.module.resolve(), args.mhz, args.baseline)
    restart_and_add(args.firmware, args.output, args.module.resolve(), args.mhz, args.baseline, record)
    if args.empty:
        new_and_add(args.firmware, args.output/"empty", args.module.resolve(), args.mhz, 1, empty=True)
    if not args.baseline:
        new_and_add(args.firmware, args.output, args.module.resolve(), args.mhz, args.cycles)
        history(args.firmware, args.output, args.module.resolve(), args.mhz, prefix=[MODULES/"computressor.llfx"])
        if args.stress:
            retry_overload(args.firmware, args.output)
