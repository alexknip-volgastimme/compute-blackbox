"""Run the released firmware at 360 MHz on the same impulse/pluck in both DMA modes."""
import argparse
import json
from pathlib import Path
import subprocess
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("firmware", type=Path)
parser.add_argument("package", type=Path)
parser.add_argument("--out", type=Path, default=Path("build/stereo-vcf"))
args = parser.parse_args()
root = args.out
root.mkdir(parents=True, exist_ok=True)
metrics = ("capture_clock_mhz", "clock_mhz", "last_dma_frames", "peak_dma_frames",
           "cpu0_irq_percent", "irq_peak_us", "minimum_slack_us", "late_blocks",
           "overwritten_blocks", "dma_gap_frames", "impulse_latency_frames",
           "peak_pcm24", "ram", "output_sha256")
for dma in ("minimal", 8):
    results = []
    for case, params in [
        ("empty", None), ("default", {}), ("wet", {"CUTOFF": 200}),
        ("mod", {"RES": 100, "ENV": 200, "LFO DEPTH": 100, "LFO TYPE": 4,
                 "WIDTH": 100, "SYNC": 1, "#11": 12, "DRY MIX": 25}),
    ]:
        dest = root / f"{dma}-{case}"
        script = dict(dma=dma)
        module = []
        if params is not None:
            module = ["--module", args.package]
            script.update(require_execution=[args.package.name],
                          parameters={"0": params})
        scenario = dest.with_suffix(".json")
        scenario.write_text(json.dumps(script))
        subprocess.run(["tools/compumulator.sh", "run", "--firmware", args.firmware, *module,
                        "--mode", "strict", "--mhz", "360", "--scenario", scenario,
                        "--out", dest], check=True)
        r = json.loads((dest / "report.json").read_text())
        print(dest, {k: r[k] for k in metrics}, flush=True)
        assert not r["diagnostics"] and not r["failure"]
        assert r["peak_dma_frames"] == r["last_dma_frames"] == 8
        assert r["clock_mhz"] == r["capture_clock_mhz"] == 360
        assert r["minimum_slack_us"] > 0 and r["peak_pcm24"] > 0
        assert not any(r[k] for k in ("late_blocks", "overwritten_blocks", "dma_gap_frames"))
        results.append(r)
    assert len({r["output_sha256"] for r in results}) == len(results)
    latency = results[0]["impulse_latency_frames"]
    assert latency is not None
    assert latency == results[2]["impulse_latency_frames"] == results[3]["impulse_latency_frames"]
