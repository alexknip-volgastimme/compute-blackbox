# SPDX-License-Identifier: GPL-3.0-only
"""Compare two NAM DUAL LLFX images on the same PI32 firmware from reset."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile
import wave

from nam import ROOT, pcm


def render(folder, firmware, image, dma, label):
    out = folder / f"{label}-{dma}"
    # A nonzero, block-periodic input makes the first convolution observable
    # even if the two scene changes reach the audio IRQ one block apart.
    scenario = {"dma": dma, "overclock": "off", "scenes": [0, 1, 1, 1],
                "require_execution": [image.name], "require_cpu1_jobs": True,
                "events": [{"frame": 512, "scene": 1},
                           {"frame": 1024, "expect": {"fx_live.enabled": 1, "clock_domain": 360}}]}
    script = out.with_suffix(".json")
    script.write_text(json.dumps(scenario))
    subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict",
                    "--firmware", firmware, "--warmup-ms", "700", "--module", image,
                    "--input", folder/"di.wav", "--scenario", script, "--out", out], check=True)
    report = json.loads((out/"report.json").read_bytes())
    assert report["last_dma_frames"] == dma and report["after"]["nam_lane.misses"] == 0
    assert report["before"]["nam_lane.jobs"] == 0
    assert not any(report[k] for k in ("late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames"))
    # Align to the firmware's job counter, never by searching for matching PCM.
    samples = pcm(out/"output.wav")
    start = len(samples) - 8*report["after"]["nam_lane.jobs"]
    assert 512 <= start < 1024 and start % dma == 0, start
    # The scene transition includes the host crossfade from the dry route.
    return samples[start:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("previous", type=Path)
    parser.add_argument("current", type=Path, nargs="?",
                        default=ROOT/"web/modules/pedal-effects-v1/NAM-DUAL.llfx")
    args = parser.parse_args()
    folder = Path(tempfile.mkdtemp(prefix="nam-ab-", dir=ROOT/"build"))
    print(folder, flush=True)
    with wave.open(str(folder/"di.wav"), "wb") as w:
        w.setparams((1, 3, 48000, 0, "NONE", ""))
        block = (57813, -22316, 817390, -330095, 0, 83042, -580238, 38146)
        w.writeframes(b"".join(v.to_bytes(3, "little", signed=True) for v in block)*768)
    for dma in (8, 16):
        old = render(folder, args.firmware.resolve(), args.previous.resolve(), dma, "old")
        new = render(folder, args.firmware.resolve(), args.current.resolve(), dma, "new")
        count = min(len(old), len(new))
        assert count >= 5120 and any(old[2*dma:2*dma+128])
        assert new[:count] == old[:count], next(i for i in range(count) if old[i] != new[i])
        print(f"PASS DMA{dma}, {count} identical frames from activation", flush=True)


if __name__ == "__main__":
    main()
