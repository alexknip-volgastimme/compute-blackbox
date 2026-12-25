# SPDX-License-Identifier: GPL-3.0-only
"""Run the MULTIGATE chain matrix and check strict PCM against the host."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import math
from pathlib import Path
import subprocess
import sys

from multigate import host, render

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/compumulator"))
import pcm

LIB = ROOT / "web/modules/pedal-effects-v1"
GATE = ROOT / "build/modules/pedal-effects/multigate.llfx"
JVM, RECTO, NAM, CAB, DRIVE, DELAY, REV, HARD = [
    LIB / (name + ".llfx") for name in
    ("JVM-AMP-v4", "RECTO-AMP", "NAM-DUAL", "CAB-IR", "RED-LLAMA-v2", "ddly", "room", "HARD-GATE")]
CHAINS = {"empty": [], "gate": [GATE], "jvm": [GATE, JVM, CAB],
          "recto": [GATE, RECTO, CAB], "nam": [GATE, NAM, CAB],
          "full": [GATE, DRIVE, JVM, CAB, DELAY, REV],
          "drive": [DRIVE], "separate": [DRIVE, GATE], "nam-idle": [NAM, CAB]}


def measure(args, case):
    dma, name, signal, *startup = case
    cold = bool(startup)
    files = CHAINS[name]
    suffix = "-cold" if cold else ""
    prefix = args.out / f"{name}-{signal}-{dma}{suffix}"
    enabled = {"fx_live.enabled": (1 << len(files)) - 1, "llp_missing": 0}
    spec = dict(dma=dma, overclock="off", modules=list(map(str, files)),
                require_execution=[p.name for p in files], require_cpu1_jobs=NAM in files,
                events=[dict(frame=128, expect=enabled)], expect_silence=signal in ("closed","zero"))
    if CAB in files:
        spec.update(ir=str(LIB / "ir/Atlanta.llir"), parameters={str(files.index(CAB)): {"Long": 0}})
        enabled.update({"spl.bound": 1, "spl.long_on": 0})
    if GATE in files:
        enabled[f"slot{files.index(GATE)}.latency_frames"] = 0
    script = prefix.with_suffix(".json")
    script.write_text(json.dumps(spec, indent=2) + "\n")
    with prefix.with_suffix(".log").open("w") as log:
        process = subprocess.run([ROOT / "tools/compumulator.sh", "run", "--mode", "strict",
                                  "--firmware", args.firmware, "--scenario", script, "--out", prefix,
                                  "--input", args.out / (signal + ".wav"),
                                  "--warmup-ms", "0" if cold else "1500"], stdout=log, stderr=subprocess.STDOUT)
    assert process.returncode == 0, prefix.with_suffix(".log").read_text()
    validate(prefix, files, signal)


def validate(prefix, files, signal):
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
    if signal == "closed" and GATE in files and NAM not in files:
        assert not r["peak_pcm24"], prefix
    print(prefix.name, *(round(r[k], 3) for k in
          ("cpu0_irq_percent", "irq_peak_us", "minimum_slack_us")), flush=True)


def strict_parity(lib, out, kind, samples, dma):
    # The empty chain confirms the fixture's Master gain and two DMA banks.
    for name in ("empty", "gate"):
        output = pcm.read(out / f"{name}-{kind}-{dma}/output.wav")
        reference = samples if name == "empty" else render(lib.llfx_process, samples, samples)
        expected = [0]*32 + [int(v/4) for v in reference[:-32]]
        assert output.tolist() == expected, (dma, name, kind, next(
            (i, a, b) for i, (a, b) in enumerate(zip(output, expected)) if a != b))


def di_comparison(args):
    # One cut from the authorized DI and an explicit stopped-string section
    # with a low hum and a high whistle at the analog input.
    di = pcm.read(args.di)[24000:43200]
    di.extend(int(3000*math.sin(math.tau*50*(i//2)/48000) +
                  5200*math.sin(math.tau*5500*(i//2)/48000)) for i in range(9600))
    pcm.wav(args.out / "di.wav", di)
    CHAINS.update({"di-amp": [RECTO], "di-gate": [GATE, RECTO], "di-hard": [HARD, RECTO]})
    with ThreadPoolExecutor(max_workers=3) as pool:
        list(pool.map(lambda n: measure(args, (8, n, "di")), ("di-amp", "di-gate", "di-hard")))
    for name in ("di-amp", "di-gate", "di-hard"):
        wet = pcm.read(args.out / f"{name}-di-8/output.wav")
        for a,b in ((800,8000), (11200,14400)):
            window = wet[2*a:2*b]
            print(name, a, b, "RMS counts", round(math.sqrt(sum(v*v for v in window)/len(window)), 2),
                  "peak", max(map(abs, window)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--di", type=Path)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    signals = {}
    for kind in ("open", "closed", "switch"):
        samples = []
        for i in range(7680):
            on = kind == "open" or (kind == "switch" and i % 960 < 240)
            level = int(sum(math.cos(math.tau*f*i/48000) for f in (93, 650, 5400))*250000) if on else 8000
            samples.extend([level, level//2])
        pcm.wav(args.out / (kind + ".wav"), samples)
        signals[kind] = samples
    jobs = [(dma, name, kind) for kind in signals for dma in (8, "minimal")
            for name in ("empty", "gate", "jvm", "recto", "nam", "full")]
    pcm.wav(args.out / "zero.wav", [0]*15360)
    jobs += [(8, name, kind) for name in ("drive", "separate") for kind in signals]
    jobs += [(dma, "nam-idle", "zero") for dma in (8, "minimal")]
    jobs += [(dma, name, "open", "cold") for dma in (8, "minimal")
             for name in ("empty", "gate", "jvm", "recto", "nam", "full")]
    with ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(lambda case: measure(args, case), jobs))
    if args.di:
        di_comparison(args)
    lib = host(args.out)
    for dma in (8, "minimal"):
        for kind, samples in signals.items():
            strict_parity(lib, args.out, kind, samples, dma)
    print("Standalone and empty-chain strict PCM match host exactly")
    for dma in (8, "minimal"):
        gated = pcm.read(args.out / f"nam-closed-{dma}/output.wav")
        idle = pcm.read(args.out / f"nam-idle-zero-{dma}/output.wav")
        assert gated[-2048:] == idle[-2048:], dma


if __name__ == "__main__":
    main()
