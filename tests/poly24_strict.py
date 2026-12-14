"""Run POLY24 in the firmware using the same excitation as the PCM parity tests."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import wave

from poly24 import FULL_BANK, GLIDE_BANK, ROOT, SPEC, SPREAD_BANK, bank_excitation


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("module", type=Path)
    args = parser.parse_args()
    image = args.module.resolve()
    crc = int.from_bytes(image.read_bytes()[-4:], "little")
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        source = work / "bank.wav"
        with wave.open(str(source), "wb") as stream:
            stream.setparams((2, 2, 48000, 0, "NONE", ""))
            pcm = bank_excitation()
            stream.writeframes(struct.pack(f"<{len(pcm)}h", *(v//256 for v in pcm)))
        # Address descriptors directly. Some LCD names are abbreviated.
        fields = {d["name"].lower().replace(" ", "_"): f"#{i}"
                  for i, d in enumerate(SPEC["parameters"])}
        matrix = (("default", {}), ("post", FULL_BANK), ("glide", GLIDE_BANK),
                  ("stereo", dict(FULL_BANK, q=4, drift_wave=0)),
                  ("spread", SPREAD_BANK), ("random", dict(GLIDE_BANK, drift_wave=2, width=56, spread=80)),
                  ("edit", GLIDE_BANK))
        for case, values in matrix:
            overrides = {fields[name]: value for name, value in values.items()}
            modes = ("minimal", 8, 16, 32)
            if case in ("spread", "random"):
                modes = (8,)
            elif case == "edit":
                modes = ("minimal", 8)
            for dma in modes:
                dest = work / f"{case}-{dma}"
                scenario = dest.with_suffix(".json")
                spec = dict(dma=dma, modules=[str(image)], parameters={"0": overrides})
                if case == "edit":
                    spec["mappings"] = [[21, 0, 13], [22, 0, 7], [23, 0, 14], [24, 0, 4], [25, 0, 19]]
                    spec["events"] = [
                        dict(frame=1000*(i+1), cc=21+i%5,
                             value=(127 if i%10 == 1 else 0) if i%5 == 1 else (i*17)%128)
                        for i in range(63)
                    ]
                scenario.write_text(json.dumps(spec))
                subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict",
                                "--firmware", args.firmware, "--input", source,
                                "--scenario", scenario, "--out", dest], check=True)
                report = json.loads((dest/"report.json").read_bytes())
                assert report["after"]["fx_live.enabled"] == 1, (case, dma, "slot inactive")
                assert report["last_dma_frames"] == (8 if dma == "minimal" else dma)
                assert any(m["crc32"] == crc for m in report["module_ranges"])
                assert not report["late_blocks"] and not report["overwritten_blocks"]
                assert report["peak_dma_frames"] == report["last_dma_frames"]
                assert report["minimum_slack_us"] > 0
                assert len(report["events"]) == len(spec.get("events", []))
                for key in ("dma6.faults", "runtime_deadline_misses"):
                    assert report["after"][key] == report["before"][key], (case, dma, key)
                assert not report["diagnostics"]
                print(f"{case} {dma}: {report['cpu0_irq_percent']:.2f}% CPU0, "
                      f"{report['irq_peak_us']:.2f} µs peak, {report['minimum_slack_us']:.2f} µs slack", flush=True)


if __name__ == "__main__":
    main()
