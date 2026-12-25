# SPDX-License-Identifier: GPL-3.0-only
"""360 MHz strict matrix. Pass the Legacy FWSC and a fresh output directory."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/compumulator"))
import pcm
from hard_gate import host, render

LIB = ROOT / "web/modules/pedal-effects-v1"
GATE = ROOT / "build/modules/pedal-effects/hard-gate.llfx"
JVM, RECTO, NAM, CAB, DRIVE, DELAY, REV = [
    LIB / (name + ".llfx") for name in
    ("JVM-AMP-v5", "RECTO-AMP", "NAM-DUAL", "CAB-IR", "RED-LLAMA-v2", "ddly", "room")]
CHAINS = {"empty": [], "gate": [GATE], "jvm": [JVM, GATE, CAB],
          "recto": [RECTO, GATE, CAB], "nam": [NAM, GATE, CAB],
          "full": [DRIVE, JVM, GATE, CAB, DELAY, REV]}


def measure(args, case):
    dma, name, signal = case
    files = CHAINS[name]
    prefix = args.out / f"{name}-{signal}-{dma}"
    expected = {"fx_live.enabled": (1 << len(files)) - 1, "llp_missing": 0}
    spec = dict(dma=dma, overclock="off", modules=list(map(str, files)),
                require_execution=[p.name for p in files], require_cpu1_jobs=NAM in files,
                events=[dict(frame=128, expect=expected)], expect_silence=signal == "closed")
    if CAB in files:
        spec.update(ir=str(LIB / "ir/Atlanta.llir"), parameters={str(files.index(CAB)): {"Long": 0}})
        expected.update({"spl.bound": 1, "spl.long_on": 0})
    if GATE in files:
        expected[f"slot{files.index(GATE)}.latency_frames"] = 0
    script = prefix.with_suffix(".json")
    script.write_text(json.dumps(spec, indent=2))
    with prefix.with_suffix(".log").open("w") as log:
        subprocess.run([ROOT / "tools/compumulator.sh", "run", "--mode", "strict",
                        "--firmware", args.firmware, "--scenario", script, "--out", prefix,
                        "--input", args.out / (signal + ".wav")], stdout=log, stderr=subprocess.STDOUT,
                       check=True)
    r = json.loads((prefix / "report.json").read_text())
    assert r["mode"] == "strict" and not r["failure"] and not r["diagnostics"], prefix
    assert r["clock_mhz"] == r["capture_clock_mhz"] == 360
    assert r["last_dma_frames"] == r["peak_dma_frames"] == 8, prefix
    assert r["minimum_slack_us"] > 0
    for field in ("late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames"):
        assert not r[field], (prefix, field)
    for field in ("runtime_deadline_misses", "fm1_cpu1_fault.count", "nam_lane.misses",
                  "spl.misses", "spl.drops", "spl.overruns", "wet.misses"):
        assert r["before"][field] == r["after"][field], (prefix, field)
    if NAM in files:
        assert r["after"]["nam_lane.jobs"] > r["before"]["nam_lane.jobs"]
    if signal == "closed" and files:
        assert not r["peak_pcm24"], prefix
    print(prefix.name, *(round(r[k], 3) for k in
          ("cpu0_irq_percent", "irq_peak_us", "minimum_slack_us")), flush=True)


def sidechain(firmware, out):
    # Expose the upstream room tail only while the scene bypasses HARD GATE.
    from env_shaper_compumulator import measure as run_probe
    run_probe(firmware, out, "tail", 8, [DRIVE, REV, GATE], {},
              tail_frames=14400, scenes=[7, 3, 7, 7],
              events=[dict(frame=128, expect={"fx_live.enabled": 7}),
                      dict(frame=14336, scene=1),
                      dict(frame=16500, expect={"fx_live.enabled": 3}),
                      dict(frame=19000, scene=2),
                      dict(frame=22000, expect={"fx_live.enabled": 7})],
              pcm=[dict(start=500, end=11000, min_rms=100),
                   dict(start=13400, end=14300, max_peak=0),
                   dict(start=16500, end=18700, min_rms=100),
                   dict(start=22000, end=25000, max_peak=0)])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    signals = {}
    for kind in ("open", "closed", "switch"):
        # Nonzero even between strikes so the decay is visible at the DAC.
        samples = []
        for i in range(7680):
            on = kind == "open" or (kind == "switch" and i % 960 < 240)
            level = (800000 if on else 8000) * (1 if i % 192 < 96 else -1)
            samples.extend([level, -level // 2])
        pcm.wav(args.out / (kind + ".wav"), samples)
        signals[kind] = samples
    with ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(lambda case: measure(args, case),
                      [(dma, name, signal) for signal in signals
                       for dma in (8, "minimal") for name in CHAINS]))
    # Master at 25, truncated toward zero. Two banks of pipeline latency,
    # verified independently on the empty chain.
    lib = host(args.out)
    for dma in (8, "minimal"):
        for kind, samples in signals.items():
            for name in ("empty", "gate"):
                output = pcm.read(args.out / f"{name}-{kind}-{dma}/output.wav")
                y = samples if name == "empty" else render(lib, samples, samples)
                expected = [0]*32 + [int(v/4) for v in y[:-32]]
                assert output.tolist() == expected, (dma, name, kind, next(
                    (i, a, b) for i, (a, b) in enumerate(zip(output, expected)) if a != b))
    print("Standalone and empty-chain strict PCM match host exactly")
    sidechain(args.firmware, args.out)


if __name__ == "__main__":
    main()
