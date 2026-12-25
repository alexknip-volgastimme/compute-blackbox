# SPDX-License-Identifier: GPL-3.0-only
"""Compare the compiled LLFX running on COMPUMULATOR with NAMCore's reference."""
import argparse
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile
import wave

from dma_admission_compumulator import status

ROOT = Path(__file__).resolve().parents[1]
GOLD = ROOT / "tests/fixtures/nam"


def floats(path):
    return [v for v, in struct.iter_unpack("<f", path.read_bytes())]


def pcm(path):
    with wave.open(str(path)) as wav:
        assert wav.getparams()[:3] == (2, 3, 48000)
        data = wav.readframes(wav.getnframes())
    samples = [int.from_bytes(data[i:i+3], "little", signed=True) for i in range(0, len(data), 3)]
    assert samples[::2] == samples[1::2]
    return samples[::2]


def run(folder, firmware, module, dma, extra):
    script = folder / f"scenario-{dma}.json"
    script.write_text(json.dumps({"dma": dma, "overclock": "auto",
                                 "require_execution": [module.name], **extra}))
    out = folder / f"capture-{dma}"
    subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict", "--firmware", firmware,
                    "--module", module, "--input", folder/"di.wav", "--scenario", script, "--out", out], check=True)
    report = json.loads((out/"report.json").read_text())
    assert report["late_blocks"] == report["overwritten_blocks"] == report["masked_blocks"] == 0
    return out, report


def live_add(folder, firmware):
    # Install the production image in library flash while A1 remains empty.
    # Let COMPUMULATOR construct the correct LIB2/LIB4 directory for the
    # selected firmware. A hand-spliced LIB2 NOR fails before M12 can boot.
    module = ROOT/"web/modules/pedal-effects-v1/NAM-DUAL.llfx"
    # LLFX ACTIVATE, token 01 02 03 04, factory ID, generation 1, serial slot 0.
    activate = "f00032210a0100400301040c20000000224d02390a0000000000003406f7"
    scenario = {"library_modules": [str(module)], "dma": "minimal",
                "require_cpu1_jobs": True, "allow_dma_gap_frames": 320,
                "transitions": [{"start": 512, "end": 2048, "allow": ["amp", "masked"]}],
                "events": [{"frame": 32, "expect": {"fx_live.enabled": 0}},
                           {"frame": 512, "midi": activate},
                           {"frame": 8192, "expect": {"fx_live.enabled": 1, "clock_domain": 360,
                                                       "nam_lane.misses": 0}}]}
    script = folder/"activate.json"
    script.write_text(json.dumps(scenario))
    out = folder/"live-add"
    subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict", "--firmware", firmware,
                    "--input", folder/"di.wav", "--scenario", script,
                    "--out", out], check=True)
    report = json.loads((out/"report.json").read_text())
    assert [status(msg) for msg in report["usb"]["midi_received"]] == [0]
    # The larger v4 image masked 29 DMA8 completions in the Legacy
    # fixture. Keep a bound of 256 frames inside the existing NOR window.
    # Strict still rejects masking outside the window or any late/overwrite.
    limit=32 if module.read_bytes()[33]==7 else 26
    assert report["masked_blocks"] <= limit and report["dma_gap_frames"] <= 320
    if "cpu1_boot.ready" in report["after"]:
        for name in ("cpu1_boot.ready", "cpu1_before.ready", "cpu1_after.ready"):
            assert report["after"][name] == 1, name
        assert report["after"]["cpu1_after.barred"] == report["after"]["cpu1_trip.status"] == 0
    assert report["last_dma_frames"] == 8
    # NOR reads park the old route. All gaps must belong to that activation.
    end = 0
    for line in (out/"blocks.jsonl").read_text().splitlines():
        block = json.loads(line)
        start = block["end"] - block["frames"]
        if start > end:
            assert 512 <= end < start <= 2048
        end = block["end"]


# The model boots at Master position 50, unity range. The squared Master law
# scales codec PCM to 1/4 and truncates signed samples toward zero (raw.c).
def codec_sample(sample):
    return int(sample / 4)


audio = [round(x*2**23) for x in floats(GOLD/"input.f32")]
golden = floats(GOLD/"output.f32")
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("--gain-only", action="store_true", help="run the audio and level fixtures only")
    args = parser.parse_args()
    firmware = args.firmware.resolve()
    folder = Path(tempfile.mkdtemp(prefix="nam-", dir=ROOT/"build"))
    bank = folder / "test-bank.llfx"
    subprocess.run(["node", ROOT/"tests/nam.mjs", bank], check=True)
    with wave.open(str(folder/"di.wav"), "wb") as w:
        w.setparams((1, 3, 48000, 0, "NONE", ""))
        w.writeframes(b"".join(x.to_bytes(3, "little", signed=True) for x in audio*3))
    for dma in (8, "minimal"):
        extra = {} if dma == "minimal" else {
            "mappings": [[21, 0, 0], [22, 0, 8], [23, 0, 1], [24, 0, 2]],
            "events": [{"frame": 3200, "cc": 21, "value": 127},
                       {"frame": 4650, "cc": 23, "value": 0},
                       {"frame": 5900, "cc": 24, "value": 0},
                       {"frame": 6400, "cc": 24, "value": 127},
                       {"frame": 7100, "cc": 22, "value": 0},
                       {"frame": 7000, "expect": {"fx_live.enabled": 1}},
                       {"frame": 8200, "expect": {"fx_live.enabled": 0}},
                       {"frame": 9000, "expect": {"fx_live.enabled": 0}}]}
        out, report = run(folder, firmware, bank, dma, extra)
        assert report["before"]["fx_live.enabled"] == 1
        delay = report["last_dma_frames"] * 2 + 8
        y = pcm(out/"output.wav")
        error = sum((y[i+delay]*4/2**23-v)**2 for i, v in enumerate(golden))
        esr = 10*math.log10(error/sum(v*v for v in golden))
        assert esr < -85, esr
        print(f"DMA {dma}, {report['capture_clock_mhz']} MHz, {delay} codec frames, ESR {esr:.2f} dB")
        if dma == 8:
            for i in range(4200,4500):
                assert abs(4*y[i] - (2**20 + audio[(i-delay)%len(audio)])) < 8, "Model control"
            assert all(v == codec_sample(2**20) for v in y[5400:5700]), "Input Gain"
            assert all(v == 0 for v in y[6150:6350]), "Output Level"
            assert all(v == codec_sample(2**21) for v in y[6750:7000]), "Output Level boost"
            assert y[8300:9000] == [codec_sample(audio[(i-delay+8)%len(audio)]) for i in range(8300,9000)], "bypass PCM"
            active, bypass_begin, bypass_end = [
                event["state"]["nam_lane.jobs"] for event in report["events"] if "state" in event]
            assert active > report["before"]["nam_lane.jobs"], "NAM inference did not start"
            assert bypass_begin == bypass_end, "inference still running in bypass"
    if not args.gain_only:
        live_add(folder, firmware)
    print(f"COMPUMULATOR reports: {folder}")


if __name__ == "__main__":
    main()
