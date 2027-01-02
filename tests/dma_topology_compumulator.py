"""Protect under load and defer one MINIMAL topology recheck until input and mix settle."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import wave

from dma_admission_compumulator import MODULES, ROOT, RATE, command, status
from midi_compumulator import service_frame

DMA16, DMA8 = 5, 6  # active_mode indices in firmware/audio/mode.h


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    packages = json.loads(args.firmware.with_name("manifest.json").read_bytes())["packages"]
    profile, = (p["profile"] for p in packages if p["file"] == args.firmware.name)
    assert profile in ("Legacy", "Modern")
    modern = profile == "Modern"
    work = args.output.resolve()
    work.mkdir(parents=True, exist_ok=True)
    spec = work / "pressure.json"
    spec.write_text(json.dumps(dict(id="0x444d4101", version=1, name="PRESSURE",
                                    state_bytes=4, latency_frames=0, parameters=[
                                        dict(name="Stress", min=0, max=1, default=0, step=1)])))
    stress = spec.with_suffix(".llfx")
    subprocess.run(["python3", ROOT/"sdk/llfx/build.py", spec,
                    ROOT/"tests/fixtures/dma-admission/live-pressure.c", stress], check=True)
    source = work / "input.wav"
    with wave.open(str(source), "wb") as stream:
        stream.setparams((1, 2, RATE, 0, "NONE", ""))
        # Play through the two-second settle deadline. Then allow the
        # STRECKWERK release and 32 ms of quiet on both input and mix.
        tone = struct.pack("<hh", 4500, -4500)
        stream.writeframes(tone * (224000 // 2) + bytes(36000 * 2) + tone * (28000 // 2))

    comp, stretch = (MODULES/name for name in ("computressor.llfx", "STRECKWERK.llfx"))

    def run(name, events):
        scenario = work / (name + ".json")
        scenario.write_text(json.dumps(dict(dma="minimal", modules=[str(stress)],
            library_modules=[str(comp), str(stretch)], mappings=[[21, 0, 0]],
            events=events)))
        out = work/name
        # The synthetic overload and muted I2S handoffs are visible in strict mode.
        result = subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict",
            "--firmware", args.firmware.resolve(), "--input", source, "--scenario", scenario, "--out", out])
        report = json.loads((out/"report.json").read_bytes())
        assert result.returncode == 1 and not report["failure"]
        # Modern attaches immediately. Its first masked completion may
        # therefore be the graph edit, rather than Legacy's alignment.
        for item in report["diagnostics"]:
            frame = item["frame"]
            if modern and item["reason"] == "masked DMA completions":
                assert 50000 <= frame < 54000 or 74000 <= frame < 81000, item
            else:
                assert 10000 <= frame < 32000, item
        return report

    def editor(frame, op, index, payload=b""):
        body = struct.pack("<BIH", op, frame, index) + payload
        return dict(frame=frame, midi=service_frame(0x48, list(body)).hex())

    def check(frame, mode, pending):
        return dict(frame=frame, expect=dict(active_mode=mode, topology_check_pending=pending))

    # Obtain the real editor revision after the two installations.
    events = [dict(frame=10000,cc=21,value=127), dict(frame=32000,cc=21,value=0),
              check(45000, DMA16, 0), command(50000,7,1,comp), check(54000, DMA16, 1),
              command(74000,7,1,stretch), check(81000, DMA16, 1)]
    msg = run("get-revision", events+[editor(85000,35,0)])["usb"]["midi_received"][-1]
    wire = sum(x << (7*i) for i,x in enumerate(msg[1:-1])).to_bytes(256, "little")
    assert wire[6]==35 and wire[13]==0
    events += [editor(96000,38,17,wire[14:18]+bytes([1,2])), check(100000, DMA16, 1),
               command(120000,10,0), check(125000, DMA16, 1), check(215000, DMA16, 1),
               check(220000, DMA16, 1), check(230000, DMA16, 1),  # active input, then tail
               check(250000, DMA8, 0), check(275000, DMA8, 0)]  # quiet, then playing again
    report = run("all-edits", events)
    assert list(map(status,report["usb"]["midi_received"])) == [0]*4
    states = [e["state"] for e in report["events"] if "state" in e]
    for event in report["events"]:
        for key, expected in event["event"].get("check", {}).items():
            assert event["state"][key] == expected, (event["frame"], key)
    assert len({s["topology_edited_at"] for s in states[1:5]}) == 4
    assert len({s["topology_edited_at"] for s in states[4:]}) == 1
    assert not report["after"]["dma_recovery.pending"]
    # ac_eligible() requires legacy_analogue(). Modern also reopens I2S
    # at the quiet downshift, with a second full amplifier guard.
    starts = sum(report["after"][k]-v for k,v in report["before"].items() if k.endswith(".starts"))
    assert starts == 1 + modern
    assert report["after"]["dma5.starts"] - report["before"]["dma5.starts"] == 1
    assert report["after"]["dma6.starts"] - report["before"]["dma6.starts"] == int(modern)
    assert report["last_dma_frames"] == 8
    assert report["late_blocks"] and report["after"]["dma6.faults"] > report["before"]["dma6.faults"]
    first = {d["reason"]: d["frame"] for d in report["diagnostics"]}
    delay = first["unexpected hardware MUTE"] - first["late DMA block"]
    assert 0 < delay < 22000
    print(profile, "forced overload, first late to MUTE:", round(delay * 1000 / RATE, 2),
          "ms,", report["late_blocks"], "late blocks,", report["overwritten_blocks"], "overwritten")
    with wave.open(str(work/"all-edits"/"output.wav"), "rb") as stream:
        assert (stream.getnchannels(), stream.getsampwidth(), stream.getnframes()) == (2, 3, 288000)
        pcm = stream.readframes(288000)

    def silent(first, end):
        return not any(pcm[6*first:6*end])

    assert not silent(230000, 230016) and silent(250000, 250016) and not silent(275000, 275016)
    changes = []
    alignment = []
    modern_mutes = []
    modern_masks = []
    # The strict report lists the first occurrence of each problem. Inspect
    # every block as well so an expected fault cannot hide a later regression.
    previous = dict(late=0, overwritten=0, masked=0, end=0, frames=8)
    with (work/"all-edits"/"blocks.jsonl").open() as blocks:
        for block in map(json.loads, blocks):
            first = block["end"] - block["frames"]
            if not 10000 <= first < 32000:
                assert block["late"] == previous["late"]
                assert block["overwritten"] == previous["overwritten"]
                assert not any(key.endswith(".faults") for key in block["counter_changes"])
            size = block["frames"]
            changed = previous["frames"] != size
            if changed:
                changes.append((first, size))
                assert not alignment and silent(first, block["end"])
                # ac_observe measures two intervals over three edges.
                # start_align attaches at the next TX boundary. Only the
                # three intervening unacknowledged completions are expected.
                if modern:
                    assert not block["amp"] and not previous["amp"] and not block["irq_pc_sample"]
                    assert 0 <= first - previous["end"] <= 16
                    assert silent(first, first + 44 * RATE // 1000)
                    assert modern_mutes[-1] == [previous["end"] - previous["frames"]]
                    modern_mutes[-1].append(first)
                else:
                    alignment = [first + i*size for i in (1, 2, 3)]
                assert block["masked"] == previous["masked"]
                if size == 8:
                    assert 0 <= first - previous["end"] <= 16
                else:
                    assert not block["amp"]
            elif alignment:
                expected = alignment.pop(0)
                assert first == expected and silent(first, block["end"])
                assert block["masked"] == previous["masked"] + 1
                assert block["amp"] == (size == 8)
            elif not (50000 <= first < 54000 or 74000 <= first < 81000):
                assert block["masked"] == previous["masked"]
            if modern:
                if block["masked"] != previous["masked"]:
                    assert block["masked"] == previous["masked"] + 1 and not block["irq_pc_sample"]
                    modern_masks.append(first)
                if not block["amp"] and previous.get("amp", True):
                    modern_mutes.append([first])
                if block["amp"] and not previous.get("amp", True):
                    edge, restart = modern_mutes[-1]
                    assert 10 * RATE // 1000 <= first - restart <= 14 * RATE // 1000
                    modern_mutes[-1].append(first)
                assert changed or first == previous["end"]
            elif not 10000 <= first < 32000:
                assert block["amp"] and (first == previous["end"] or (changed and size == 8))
            previous = block
    assert previous["end"] >= 288000 and not alignment and len(changes) == 2, changes
    (up, larger), (down, smaller) = changes
    assert (larger, smaller) == (16, 8) and 10000 <= up < 32000 and 230000 <= down < 250000
    if modern:
        assert len(modern_mutes) == 2 and all(len(m) == 3 for m in modern_mutes)
        assert len(modern_masks) <= 3
        assert all(50000 <= f < 54000 or 74000 <= f < 81000 for f in modern_masks)
        assert silent(down, 260000) and not silent(up + 2208, up + 2256)
    print("PASS protective DMA8→16, four edits, DMA16 through the tail, one quiet DMA16→8", changes)


if __name__ == "__main__":
    main()
