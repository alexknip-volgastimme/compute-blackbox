"""Qualify the packaged STRECKWERK DSP on the existing COMPUTE firmware."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import math
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/compumulator"))
import pcm


def probe():
    samples = []
    for frame in range(32768):
        at = frame % 8000
        hz = (82.41, 110., 147., 185., 220.)[frame // 8000]
        phase = frame * hz * (math.tau / 48000)
        gain = 2300000 * (.50 + .50 * math.exp(-at / 1700)) if at < 4150 else 0
        note = int(gain * (math.sin(phase) + .43 * math.sin(phase * 2)))
        samples += [note, int(.63 * note)]
    return samples


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="published FWSC next to matching ELF")
    parser.add_argument("module", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--di", type=Path, help="additional real DI PCM24 at 48 kHz")
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True)
    wave = out / "input.wav"
    signal = pcm.read(args.di) if args.di else probe()
    pcm.wav(wave, signal)
    held_wave = out / "held.wav"
    if not args.di:
        held = []
        for i in range(3 * 48000):
            sample = int(2097152 * math.sin(math.tau * 104 * i / 48000))
            held.extend((sample, sample))
        pcm.wav(held_wave, held)
    module = args.module.resolve()
    name = module.name

    def run(case):
        mode, dma = case
        sustained = mode.startswith("grain-body") and not args.di
        folder = out / f"{mode}-{dma}"
        config = {"dma": dma, "overclock": "off"}
        if mode != "raw":
            # Pin the original reference patch so factory-default changes do not
            # change the meaning of qualification comparisons.
            knobs = {"ENGINE": int(mode.startswith("grain")), "HOLD MODE": 1,
                     "INITIAL ATK": 0, "CAPTURE": 80, "STRETCH": 32,
                     "AMP ATTACK": 20, "AMP RELEASE": 250, "GRAIN SIZE": 40,
                     "DETUNE": 0, "POLY": 0, "SIZE RAND": 0, "STRCH RAND": 0,
                     "WINDOW RAND": 0, "XFADE": 35}
            if "-pad" in mode:
                knobs.update({"POLY": int("mono" not in mode), "CAPTURE": 40,
                              "AMP RELEASE": 3000, "XFADE": 63})
            if mode == "dry":
                knobs.update({"MIX": 0, "INITIAL ATK": 100})
            if mode.endswith("stress"):
                knobs.update({"CAPTURE": 80, "WINDOW RAND": 100, "CHANGE FADE": 100,
                              "XFADE": 63, "GRAIN SIZE": 5, "SIZE RAND": 100, "STRCH RAND": 100,
                              "RETRIG RATE": 122, "SPREAD": 100,
                              "DETUNE": 100})
            if mode == "loop-overlap":
                knobs.update({"XFADE": 63, "DETUNE": 100, "CAPTURE": 80, "SPREAD": 100, "WINDOW RAND": 100})
            if mode.startswith("grain-body"):
                knobs.update({"CAPTURE": 82, "GRAIN SIZE": 40, "STRETCH": 16,
                              "AMP ATTACK": 0, "AMP RELEASE": 0, "INITIAL ATK": 100,
                              "HOLD MODE": 0, "CHANGE FADE": 0,
                              "SIZE RAND": 100 if mode.endswith("-rand") else 0})
            if mode == "grain-window":
                knobs.update({"CAPTURE": 154, "GRAIN SIZE": 177, "STRETCH": 12, "DETUNE": 39, "STRCH RAND": 100, "SIZE RAND": 100})
            if mode == "grain-learn":
                # From PLAY, open the FX group and edit its first field.
                # PARA + MOD learns the next CC for ENGINE on the pedal.
                config.update(events=[
                    {"frame": 1500, "button": "fx", "action": "press"},
                    {"frame": 3500, "button": "fx", "action": "release"},
                    {"frame": 5500, "expect": {"page": 4}},
                    {"frame": 6200, "button": "push", "action": "press"},
                    {"frame": 8200, "button": "push", "action": "release"},
                    {"frame": 10000, "expect": {"page": 5}},
                    {"frame": 11200, "button": "push", "action": "press"},
                    {"frame": 13200, "button": "mod", "action": "press"},
                    {"frame": 15500, "button": "mod", "action": "release"},
                    {"frame": 17500, "button": "push", "action": "release"},
                    {"frame": 20000, "cc": 40, "value": 127},
                    {"frame": 24400, "cc": 40, "value": 0},
                ])
            if mode == "grain-edit":
                knobs.update({"RETRIG RATE": 1, "SYNC": 5, "PEDAL HOLD": 1})
                config.update(scenes=[1, 0, 1, 1], mappings=[[21, 0, 0, "stable"]],
                              events=[
                                  {"frame": 6000, "button": "up", "action": "press"},
                                  {"frame": 8000, "expect": {"slot0.held": 1}},
                                  {"frame": 10000, "cc": 21, "value": 0},
                                  {"frame": 11500, "button": "up", "action": "release"},
                                  {"frame": 12500, "expect": {"slot0.held": 0}},
                                  {"frame": 15000, "cc": 21, "value": 127},
                                  {"frame": 20000, "scene": 1},
                                  {"frame": 21000, "expect": {"fx_live.enabled": 0}},
                                  {"frame": 24000, "scene": 0},
                                  {"frame": 26000, "expect": {"fx_live.enabled": 1}},
                              ])
            config.update(modules=[str(module)], require_execution=[name],
                          parameters={"0": knobs})
        scenario = folder.with_suffix(".json")
        scenario.write_text(json.dumps(config))
        log = folder.with_suffix(".log")
        with log.open("w") as stream:
            result = subprocess.run([ROOT / "tools/compumulator.sh", "run", "--mode", "strict",
                                     "--firmware", args.firmware, "--input", held_wave if sustained else wave,
                                     "--scenario", scenario, "--out", folder],
                                    stdout=stream, stderr=subprocess.STDOUT)
        assert not result.returncode, log.read_text()
        report = json.loads((folder / "report.json").read_text())
        wanted_dma = 8 if dma == "minimal" else dma
        assert report["last_dma_frames"] == wanted_dma and report["clock_mhz"] == 360
        assert not report["diagnostics"] and report["minimum_slack_us"] > 0
        assert (report["late_blocks"], report["overwritten_blocks"], report["masked_blocks"]) == (0, 0, 0)
        if mode != "raw":
            assert report["after"]["fx_live.enabled"] == 1
            samples = pcm.read(folder / "output.wav")
            assert min(samples) > -8388608 and max(samples) < 8388607
            assert any(samples)
            if mode not in ("dry", "grain-edit") and not mode.startswith("grain-body"):
                assert not any(samples[:wanted_dma*4 + 960])
            assert report["frames"] == (len(held) if sustained else len(signal)) // 2
            if sustained:
                powers = [sum(x*x for x in samples[i:i+9600:2]) / 4800
                          for i in range(96000, len(samples)-9599, 9600)]
                assert min(powers) > 0 and max(powers) < 1.26 * min(powers)
        print(f"{mode:12} {str(dma):7} CPU0 {report['cpu0_irq_percent']:5.2f}%  "
              f"IRQ {report['irq_peak_us']:6.2f} µs  slack {report['minimum_slack_us']:6.2f} µs",
              flush=True)
        return report["output_sha256"]

    cases = [(mode, dma) for mode in ("raw", "loop", "loop-overlap", "grain", "grain-window", "grain-body", "grain-body-rand", "loop-stress", "grain-stress")
             for dma in (8, 16)]
    cases += [(engine + suffix, dma) for engine in ("loop", "grain")
              for suffix in ("-pad-mono", "-pad", "-pad-stress")
              for dma in (8, 16)]
    if args.di:
        cases = [(mode, dma) for mode in ("loop-pad", "grain-pad", "grain-body") for dma in (8, 16)]
    else:
        cases += [("dry", 8), ("grain-learn", 8), ("grain-edit", 8), ("grain-edit", 16), ("grain-stress", "minimal")]
        cases += [("grain-stress", dma) for dma in (32, 64, 128)]
    with ThreadPoolExecutor(args.jobs) as pool:
        hashes = dict(zip(cases, pool.map(run, cases)))
    if not args.di:
        for dma in (8, 16):
            raw = pcm.read(out / f"raw-{dma}/output.wav")
            pedal = pcm.read(out / f"grain-edit-{dma}/output.wav")
            # With INITIAL ATK at zero the note during capture is muted.
            # Idle notes before and after the press retain the stereo input.
            assert pedal[:2*5500] == raw[:2*5500]
            assert any(raw[2*8500:2*9500]) and not any(pedal[2*8500:2*9500])
            assert pedal[2*16000:2*19000] == raw[2*16000:2*19000]
            assert hashes["grain-body", dma] != hashes["grain-body-rand", dma]
        for engine in ("loop", "grain"):
            for dma in (8, 16):
                assert hashes[engine + "-pad", dma] != hashes[engine + "-pad-mono", dma]
        assert hashes["dry", 8] == hashes["raw", 8], "dry gained latency or changed PCM"
        unchanged = pcm.read(out / "grain-8/output.wav")
        learned = pcm.read(out / "grain-learn-8/output.wav")
        assert unchanged[:2*24400] == learned[:2*24400]
        assert unchanged[2*25400:] != learned[2*25400:], "learned CC did not change ENGINE"


if __name__ == "__main__":
    main()
