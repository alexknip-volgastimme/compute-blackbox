"""Inject cost at the first note after silence, independently of any real LLFX."""

import argparse
import json
from pathlib import Path
import struct
import subprocess
import wave

from dma_admission_compumulator import RATE, ROOT


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    work = args.output.resolve()
    work.mkdir(parents=True, exist_ok=True)
    spec = work/"first.json"
    spec.write_text(json.dumps(dict(id="0x444d4199", version=1, name="FIRST",
                                    state_bytes=4, latency_frames=0, parameters=[
                                        dict(name="Stress", min=0, max=1, default=0, step=1)])))
    module = spec.with_suffix(".llfx")
    subprocess.run(["python3", ROOT/"sdk/llfx/build.py", spec,
                    ROOT/"tests/fixtures/dma-admission/first-attack.c", module], check=True)
    source = work/"input.wav"
    attack = RATE//4
    with wave.open(str(source), "wb") as stream:
        stream.setparams((1, 2, RATE, 0, "NONE", ""))
        stream.writeframes(bytes(2*attack) + struct.pack("<hh", 4500, -4500)*(2*RATE))
    scenario = work/"onset.json"
    scenario.write_text(json.dumps(dict(dma="minimal", modules=[module.name], events=[])))
    out = work/"run"
    result = subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict",
                             "--firmware", args.firmware, "--input", source,
                             "--scenario", scenario, "--out", out])
    r = json.loads((out/"report.json").read_bytes())
    # Intentional deadline failure. Account for the whole capture, including
    # every block after the first occurrence of each diagnostic.
    assert result.returncode == 1 and not r["failure"]
    assert r["before"]["active_mode"] == 6 and r["last_dma_frames"] == 16
    assert not r["after"]["dma_admission.attempts"]
    assert r["after"]["dma6.faults"] > r["before"]["dma6.faults"]
    assert r["after"]["dma5.faults"] == r["before"]["dma5.faults"]
    assert sum(r["after"][k]-v for k, v in r["before"].items() if k.endswith(".starts")) == 1
    assert all(attack <= d["frame"] < attack+RATE//5 for d in r["diagnostics"])
    prev = dict(late=0, overwritten=0, masked=0, end=0)
    with (out/"blocks.jsonl").open() as blocks:
        for b in map(json.loads, blocks):
            first = b["end"]-b["frames"]
            if not attack <= first < attack+RATE//5:
                assert b["amp"] and first == prev["end"]
                assert all(b[k] == prev[k] for k in ("late", "overwritten", "masked"))
                assert not any(k.endswith(".faults") for k in b["counter_changes"])
            prev = b
    with wave.open(str(out/"output.wav"), "rb") as audio:
        audio.setpos(RATE*4)
        assert any(audio.readframes(1024))
    print("PASS first note overload, one DMA8 to DMA16 promotion and sustained output")


if __name__ == "__main__":
    main()
