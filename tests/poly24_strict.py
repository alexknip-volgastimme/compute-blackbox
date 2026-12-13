"""Run POLY24 in the firmware using the same excitation as the PCM parity tests."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import wave

from poly24 import FULL_BANK, GLIDE_BANK, ROOT, bank_excitation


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
        for case, values in (("default", {}), ("post", FULL_BANK), ("glide", GLIDE_BANK),
                             ("pre", {**FULL_BANK, "position": 0, "q": 4, "drift_wave": 0})):
            # COMPUMULATOR addresses the on-device LCD labels.
            overrides = {name.replace("_", " ").upper(): value for name, value in values.items()}
            if "TRANSRELEASE" in overrides:
                overrides["TRANSREL"] = overrides.pop("TRANSRELEASE")
            for dma in ("minimal", 8, 16):
                dest = work / f"{case}-{dma}"
                scenario = dest.with_suffix(".json")
                scenario.write_text(json.dumps(dict(dma=dma, modules=[str(image)],
                                                    parameters={"0": overrides})))
                subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict",
                                "--firmware", args.firmware, "--input", source,
                                "--scenario", scenario, "--out", dest], check=True)
                report = json.loads((dest/"report.json").read_bytes())
                assert report["after"]["fx_live.enabled"] == 1, (case, dma, "slot inactive")
                assert report["last_dma_frames"] == (8 if dma == "minimal" else dma)
                assert any(m["crc32"] == crc for m in report["module_ranges"])
                assert not report["late_blocks"] and not report["overwritten_blocks"]
                assert not report["diagnostics"]
                print(f"{case} {dma}: {report['cpu0_irq_percent']:.2f}% CPU0, "
                      f"{report['irq_peak_us']:.2f} µs peak", flush=True)


if __name__ == "__main__":
    main()
