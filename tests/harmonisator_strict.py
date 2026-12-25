# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the published LLFX in COMPUTE at 360 MHz on fixed DMA8."""
import argparse
import cmath
from concurrent.futures import ThreadPoolExecutor
import json
import math
from pathlib import Path
import struct
import subprocess
import wave

ROOT = Path(__file__).resolve().parents[1]
BANK = ROOT / "web/modules/pedal-effects-v1"
AMP, CAB, REVERB = (BANK / n for n in ("PV52-AMP.llfx", "CAB-IR.llfx", "schwarzloch.llfx"))
IR = BANK / "ir/Atlanta.llir"
RATE = 48000


def write_wav(path, duration, signal):
    with wave.open(str(path), "wb") as stream:
        stream.setparams((2, 2, RATE, 0, "NONE", ""))
        samples = bytearray()
        for i in range(round(duration * RATE)):
            value = round(32767 * signal(i / RATE))
            samples += struct.pack("<hh", value, value)
        stream.writeframes(samples)
    return path


def tone(freq, t):
    return math.sin(math.tau * freq * t)


def pluck(t, start, duration):
    age = t - start
    return max(0, min(1, age / .003, (duration - age) / .004))


def make_case(files, pitch=None, **extra):
    case = dict(modules=list(map(str, files)), require_execution=[p.name for p in files],
                events=[dict(frame=128, expect={"fx_live.enabled": (1 << len(files)) - 1})])
    if CAB in files:
        case.update(ir=str(IR), parameters={str(files.index(CAB)): {"Long": 0}})
    if pitch is not None:
        slot = next(i for i, path in enumerate(files) if path.stem in ("harmonisator", "h910"))
        case.setdefault("parameters", {})[str(slot)] = pitch
    additional_events = extra.pop("events", [])
    case["events"] += additional_events
    return case | extra


def build_cases(module, work):
    chords = write_wav(work / "chords.wav", .64, lambda t: sum(
        .12 * pluck(t, start, .24) * (tone(110, t) + .65 * tone(164.81, t) + .4 * tone(277.18, t))
        for start in (.045, .195, .38)))
    probe = write_wav(work / "tone.wav", .46, lambda t: .22 * pluck(t, .04, .40) * tone(440, t))
    bass = write_wav(work / "bass.wav", .46, lambda t: .22 * pluck(t, .04, .40) * tone(110, t))
    taps = write_wav(work / "taps.wav", .62, lambda t: .25 * pluck(t, .05, .047) * tone(400, t))
    picks = write_wav(work / "picks.wav", .80, lambda t: tone(400, t) * (1 + .08 * tone(5, t)) *
                      sum(a * pluck(t, start, 1) for a, start in ((.09, .055), (.16, .29), (.30, .51))))
    oscillation = write_wav(work / "seed.wav", 6, lambda t: .25 * pluck(t, .09, .11) * tone(400, t))
    active = {"PITCH B": 0, "TRIG": 1, "GLIDE": 33}
    yield "empty", make_case([]), chords
    yield "factory", make_case([module]), chords
    yield "amp-cab", make_case([AMP, CAB]), chords
    yield "amp-to-h910-to-cab", make_case([AMP, module, CAB], active), chords
    yield "amp-cab-reverb", make_case([AMP, CAB, REVERB]), chords
    yield "amp-cab-h910-reverb", make_case([AMP, CAB, module, REVERB], active), chords
    for name, position in (("minus8", 20), ("plus8", 34), ("octave", 54), ("fifth", 49)):
        yield name, make_case([module], {"PITCH A": position, "DELAY": 0, "MIX": 100, "FEEDBACK": 0}), probe
    yield "bass-octave", make_case([module], {"PITCH A": 0, "DELAY": 0, "MIX": 100, "FEEDBACK": 0}), bass
    for name, position in (("fifths", 49), ("octaves-down", 0)):
        yield name, make_case([module], {"PITCH A": position, "DELAY": 80, "MIX": 100, "FEEDBACK": 78}), taps
    yield "raw-trigger", make_case([module], {"PITCH A": 0, "PITCH B": 54, "DELAY": 0,
                                              "MIX": 100, "FEEDBACK": 0, "TRIG": 1}), picks
    yield "edits", make_case([module], {"PITCH A": 0, "PITCH B": 54, "DELAY": 80, "MIX": 100,
                                        "FEEDBACK": 120, "TRIG": 1, "GLIDE": 102, "SENS": 100},
                             mappings=[[21, 0, 1], [22, 0, 3], [23, 0, 7], [24, 0, 2], [25, 0, 0]],
                             events=[dict(frame=frame, cc=cc, value=value) for frame, cc, value in
                                     [(5000,21,0), (5300,21,127), (5600,21,65), (6200,22,0),
                                      (8000,22,127), (9000,23,0), (11000,24,0), (12000,25,127),
                                      (15000,24,127), (16000,23,127)]]), chords
    yield "oscillation", make_case([module], {"PITCH A": 27, "DELAY": 80,
                                               "MIX": 100, "FEEDBACK": 120}), oscillation


def read_pcm(path):
    with wave.open(str(path), "rb") as stream:
        assert stream.getsampwidth() == 3 and stream.getnchannels() == 2
        pcm = stream.readframes(stream.getnframes())
    return [int.from_bytes(pcm[i:i+3], "little", signed=True) for i in range(0, len(pcm), 6)]


def crossing_frequency(pcm, start, end):
    crossings = [i - pcm[i] / (pcm[i+1] - pcm[i]) for i in range(round(start*RATE), round(end*RATE))
                 if pcm[i] <= 0 < pcm[i+1]]
    return (len(crossings) - 1) * RATE / (crossings[-1] - crossings[0])


def level(pcm, t, width, hz):
    frame, count = round(t * RATE), round(width * RATE)
    rotation = cmath.exp(-1j * math.tau * hz / RATE)
    acc = 0j
    for i, sample in enumerate(pcm[frame:frame+count]):
        acc = acc * rotation + sample * (1 - math.cos(math.tau*i/count))
    return abs(acc) / count


def verify_sound(case, pcm):
    intervals = {"minus8": -8, "plus8": 8, "octave": 1200, "fifth": 700, "bass-octave": -1200}
    if case in intervals:
        measured = crossing_frequency(pcm, .15, .32)
        source = 110 if case == "bass-octave" else 440
        error = 1200 * math.log2(measured / source) - intervals[case]
        assert abs(error) < 3.0, (case, measured, error)
        print(f"{case}: {measured:.3f} Hz ({error:+.3f} cent)")
    if case == "raw-trigger":
        for start, freq in ((.19, 800), (.43, 200), (.65, 800)):
            assert level(pcm, start, .045, freq) > 5 * level(pcm, start, .045, 160000/freq), (case, start)
    if case in ("fifths", "octaves-down"):
        ratio = 2 ** (7/12) if case == "fifths" else .5
        for i in (1, 2, 3):
            freq = 400 * ratio ** i
            # The moving read delay shifts the exact arrival of each 47 ms burst.
            starts = [(.05 + .08*i + .005*j) for j in range(5*i+5)]
            target = max(level(pcm, start, .022, freq) for start in starts)
            original = max(level(pcm, start, .022, 400) for start in starts)
            assert target > 5000 and target > 2 * original, (case, i, freq, target, original)
    if case == "oscillation":
        window = pcm[-RATE:]
        rms = math.sqrt(sum(x*x for x in window) / RATE)
        assert rms > 10000 and max(map(abs, window)) < .95 * (1 << 23), (case, rms)
        print(f"{case}: {20*math.log10(rms/(1 << 23)):.1f} dBFS RMS in the sixth second")


def run(case, scenario, source, args):
    settings = args.out / f"{case}.json"
    settings.write_text(json.dumps(scenario))
    out = args.out / case
    subprocess.run([ROOT / "tools/compumulator.sh", "run", "--mode", "strict", "--mhz", "360",
                    "--dma", "8", "--firmware", args.firmware, "--input", source, "--scenario", settings,
                    "--out", out], check=True)
    report = json.loads((out / "report.json").read_bytes())
    before, after = report["before"], report["after"]
    assert report["capture_clock_mhz"] == 360 and report["last_dma_frames"] == report["peak_dma_frames"] == 8
    assert not any(report[k] for k in ("diagnostics", "late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames"))
    assert report["minimum_slack_us"] > 0 and not after["llp_missing"]
    assert after["fx_live.enabled"] == (1 << len(scenario["modules"])) - 1
    assert after["runtime_deadline_misses"] == before["runtime_deadline_misses"]
    assert after["fm1_cpu1_mb.jobs"] == before["fm1_cpu1_mb.jobs"]
    if "ir" in scenario:
        assert after["spl.bound"] and not after["spl.long_on"]
    pcm = read_pcm(out / "output.wav")
    verify_sound(case, pcm)
    if case == "edits":
        for event in report["events"]:
            if "midi" not in event["event"]:
                continue
            frame = event["frame"]
            window = pcm[frame-8:frame+20*48]
            assert max(abs(b-a) for a, b in zip(window, window[1:])) < (1 << 17), event
    print(f"{case}: {report['cpu0_irq_percent']:.2f}% CPU0 IRQ, {report['irq_peak_us']:.2f} µs peak, "
          f"{report['minimum_slack_us']:.2f} µs slack", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("module", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--case", action="append", default=[])
    parser.add_argument("--jobs", type=int, default=3)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    cases = {name: (spec, source) for name, spec, source in build_cases(args.module.resolve(), args.out)}
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = [pool.submit(run, name, *cases[name], args) for name in (args.case or cases)]
        for future in futures:
            future.result()


if __name__ == "__main__":
    main()
