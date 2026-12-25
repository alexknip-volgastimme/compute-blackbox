"""Measure production LLFX in COMPUMULATOR. See sdk/llfx/GAIN-STAGING.md."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/compumulator"))
import pcm

sys.path.insert(0, str(ROOT / "sdk/llfx"))
import ir

FS = 1 << 23
REFERENCE_COMMIT = "291f30e131f19d4033da7863ce0b218d5c36afbe"
# Silent frames actually processed before the original nominal capture.
# Starting at the same wall time changes the grain/LFO phase after a boot change.
REFERENCE_PREROLL = {
    1380275780: 50728,  # REVERSE DELAY
    1161956106: 50728,  # BARITONE
    1161956108: 50632,  # TAPE FLUTE
}


def rms(x):
    return math.sqrt(sum(v * v for v in x) / len(x))


def db(ratio):
    return 20 * math.log10(max(1.0e-12, ratio))


def stimulus():
    signal = []
    for frame in range(24576):
        phase = frame * 2 * math.pi / 48000
        chord = sum(
            a * math.sin(phase * f)
            for a, f in [(1, 110), (0.55, 164.81), (0.29, 329.63), (0.17, 941)]
        )
        signal.append(chord * (0.36 + 0.64 * math.exp(-(frame % 6144) / 2800)))
    scale = FS * 10 ** (-18 / 20) / rms(signal)
    return [round(x * scale) for x in signal for _ in range(2)]


def reference_gains():
    # Use the original sweep of this exact nominal probe. Later circuit
    # experiments updated individual CSV rows with their own stimuli.
    def historical(path):
        return subprocess.check_output(
            ["git", "show", f"{REFERENCE_COMMIT}:{path}"], cwd=ROOT, text=True)

    measured = json.loads(historical("web/modules/catalog.json"))["modules"]
    gains = {row["name"]: float(row["default_gain_db"])
             for row in csv.DictReader(historical("docs/evidence/llfx-gain.csv").splitlines())}
    return {(m["id"], m["sha256"]): gains[m["name"]] for m in measured if m["name"] in gains}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="FWSC beside matching ELF")
    parser.add_argument("out", type=Path, help="new directory for captures")
    parser.add_argument("--library", type=Path, default=ROOT / "web/modules")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--only", choices=["catalog", "routes"])
    parser.add_argument(
        "--module", action="append", help="limit catalog measurements to a named module"
    )
    parser.add_argument(
        "--di", type=Path, help="additional 48 kHz WAV at nominal level"
    )
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    library = args.library.resolve()
    catalog = json.loads((library / "catalog.json").read_text())["modules"]
    paths = {m["name"]: library / m["file"] for m in catalog}
    names_by_id = {m["id"]: m["name"] for m in catalog}
    wave = out / "nominal.wav"
    samples = pcm.read(args.di) if args.di else stimulus()
    pcm.wav(wave, samples)
    master_settle = 0
    preroll = {}

    def capture(label, names, input_file=wave, dma=8, warmup_ms=None, **settings):
        script = {
            "dma": dma,
            "modules": [str(paths[n]) for n in names],
            "parameters": {str(i): {} for i in range(len(names))},
            "require_execution": [paths[n].name for n in dict.fromkeys(names)],
            **settings,
        }
        if "CAB IR" in names:
            script.setdefault("ir", str(paths["CAB IR"].parent / "ir/Atlanta.llir"))
        if master_settle:
            if input_file not in preroll:
                padded = input_file.with_name(input_file.stem + "-master.wav")
                pcm.wav(padded, [0] * (2 * master_settle) + list(pcm.read(input_file)))
                preroll[input_file] = padded
            input_file = preroll[input_file]
            script["events"] = [{"frame": 0, "master_adc": 1023}]
        config = out / (label + ".json")
        config.write_text(json.dumps(script))
        folder = out / label
        warmup = ["--warmup-ms", str(warmup_ms)] if warmup_ms is not None else []
        with (out / (label + ".log")).open("w") as log:
            status = subprocess.run(
                [
                    ROOT / "tools/compumulator.sh",
                    "run",
                    "--mode",
                    "strict",
                    "--firmware",
                    args.firmware,
                    "--scenario",
                    config,
                    "--input",
                    input_file,
                    "--out",
                    folder,
                    *warmup,
                ],
                stdout=log,
                stderr=subprocess.STDOUT,
            ).returncode
        report_path = folder / "report.json"
        if not report_path.is_file():
            raise RuntimeError((out / (label + ".log")).read_text())
        report = json.loads(report_path.read_text())
        assert not status, (label, [d["reason"] for d in report["diagnostics"]])
        assert report["frames"] == len(pcm.read(input_file)) // 2, label
        assert (
            report["after"]["fx_live.enabled"]
            == script.get("scenes", [(1 << len(names)) - 1])[0]
        ), label
        if dma != "minimal":
            assert report["last_dma_frames"] == dma, label
        return pcm.read(folder / "output.wav")[2 * master_settle:], report

    if args.only != "routes":
        dry, _ = capture("catalog-dry", [])
        dry_rms = rms(dry)
        references = reference_gains() if not args.di else {}

        def measure(m):
            name = m["name"]
            path = paths[name]
            assert hashlib.sha256(path.read_bytes()).hexdigest() == m["sha256"], name
            config = {"dma": "minimal", "overclock": "on"} if m["id"] == 1312902468 else {}
            reference = references.get((m["id"], m["sha256"]))
            silent_frames = REFERENCE_PREROLL.get(m["id"]) if reference is not None else None
            if silent_frames is not None:
                # Boot first, then let COMPUMULATOR wait on the slot frame counter.
                config.update(warmup_ms=1100, slot0_warmup_frames=silent_frames)
            audio, report = capture(path.stem, [name], **config)
            if silent_frames is not None:
                assert report["before"]["slot0.budget_frames"] == silent_frames, name
            peak = max(map(abs, audio))
            gain = db(rms(audio) / dry_rms)
            rails = sum(x in (-FS, FS - 1) for x in audio)
            assert peak > 0, name
            if reference is not None:
                assert abs(gain - reference) < 0.6, (
                    name,
                    gain,
                    reference,
                )
            return (
                name,
                round(gain, 2),
                round(db(peak / FS), 2),
                rails,
                report["last_dma_frames"],
                round(report["cpu0_irq_percent"], 2),
                round(report["minimum_slack_us"], 2),
            )

        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            selected = [
                m for m in catalog if not args.module or m["name"] in args.module
            ]
            if args.module and set(args.module) != {m["name"] for m in selected}:
                parser.error("unknown module name")
            pending = [(m["name"], pool.submit(measure, m)) for m in selected]
            failures, rows = [], []
            for name, result in pending:
                try:
                    rows.append(result.result())
                except (AssertionError, KeyError, RuntimeError, ValueError, OSError) as error:
                    print(f"FAIL {name}: {error}", flush=True)
                    failures.append(name)
        with (out / "levels.csv").open("w") as f:
            writer = csv.writer(f)
            writer.writerow(
                (
                    "name",
                    "default_gain_db",
                    "peak_dbfs",
                    "rail_samples",
                    "dma",
                    "cpu0_irq_pct",
                    "slack_us",
                )
            )
            writer.writerows(rows)
        clipped = [(r[0], r[3]) for r in rows if r[3]]
        assert not clipped, clipped
        assert not failures, failures
        print(f"{len(rows)} catalog modules rendered", flush=True)

    if args.only == "catalog":
        return
    # The current firmware boots with the Master knob at its midpoint.
    # Set unity and let the gain ramp settle before the route probes.
    master_settle = 16000
    # Unequal stereo, odd PCM values and opposite polarity expose both mono
    # collapse and low-bit loss. Keep a quiet tail around the DMA pipeline.
    signal = [0] * 256
    for i in range(12000):
        signal += [
            int(0.79 * FS * math.sin(i * 0.031)) + 1,
            int(-0.61 * FS * math.sin(i * 0.047)) - 1,
        ]
    signal += [0] * 512
    hot, quiet = out / "hot.wav", out / "quiet.wav"
    pcm.wav(hot, signal)
    pcm.wav(quiet, [x // 4 for x in signal])
    ref, _ = capture("raw", [], hot)
    assert list(ref[32:]) == signal[:-32], "DMA8 raw stereo unity/latency"

    for name in ("5 BAND", "GRAPHIC 5", "GRAPHIC 10", "PARAMETRIC EQ", "STUDIO EQ"):
        audio, _ = capture("flat-" + paths[name].stem, [name], hot)
        assert audio == ref, name
    for name in ("OPTO TREMOLO", "HARMONIC TREM", "SLICER"):
        audio, _ = capture(
            "neutral-" + paths[name].stem, [name], hot, parameters={"0": {"DEPTH": 0}}
        )
        assert audio == ref, name
    for label, names, settings in [
        ("bypass", [names_by_id[0x424d5341], "CAB OPEN"], {"scenes": [0] * 4, "require_execution": []}),
        ("parallel-unity", ["GRAPHIC 5", "GRAPHIC 10"], {"parallel": True}),
        ("dry-chorus", ["CE CHORUS"], {"parameters": {"0": {"MIX": 0}}}),
        ("dry-crusher", ["BITCRUSHER"], {"parameters": {"0": {"MIX": 0}}}),
        ("dry-cab", ["CAB OPEN"], {"parameters": {"0": {"Cabinet": 6}}}),
    ]:
        audio, _ = capture(label, names, hot, **settings)
        assert audio == ref, label

    # +12 followed by -12. A PCM24 boundary would flatten both crests.
    audio, _ = capture(
        "boost-cut",
        ["GRAPHIC 5", "STUDIO EQ"],
        hot,
        parameters={"0": {"VOLUME": 24}, "1": {"VOLUME": 0}},
    )
    assert max(abs(x - y) for x, y in zip(audio, ref)) <= 12, "serial guard bits"

    audio, _ = capture(
        "sampler-dry",
        ["GRAPHIC 5", "GLITSCHMASCHINE", "STUDIO EQ"],
        hot,
        parameters={"0": {"VOLUME": 24}, "1": {"MIX": 0}, "2": {"VOLUME": 0}},
    )
    assert max(abs(x - y) for x, y in zip(audio, ref)) <= 12, (
        "packed sampler dry headroom"
    )

    # Compare against a separately rendered, 12 dB quieter, linear oracle.
    # This catches clipping inside either cabinet, in its tail or at the EQ.
    unit_ir = out / "unit.llir"
    unit_ir.write_bytes(ir.encode([1.0], 0, "Unity"))
    unity, _ = capture("unit-ir", ["CAB IR"], hot, ir=str(unit_ir))
    mid = [(l + r) // 2 for l, r in zip(ref[::2], ref[1::2])]
    assert list(unity[::2]) == mid and list(unity[1::2]) == mid
    for name, long in [("CAB OPEN", 0), ("CAB IR", 0), ("CAB IR", 1)]:
        key = paths[name].stem + ("-long" if long else "")
        names = ["GRAPHIC 5", name, "PARAMETRIC EQ"]
        params = {
            "0": {"VOLUME": 24},
            "1": {"Long": 1} if long else {},
            "2": {"VOLUME": 0},
        }
        a, _ = capture(key + "-hot", names, hot, parameters=params)
        b, _ = capture(key + "-quiet", names, quiet, parameters=params)
        # Exclude only physical DAC overload. The following cut leaves margin
        # on this stimulus. Integer truncation and CAB tail block quantization
        # account for small amplitude-proportional errors.
        assert max(map(abs, a)) < FS - 1
        assert max(abs(x - 4 * y) for x, y in zip(a, b)) < 2400, key
    # Opposite branch gain excursions meet at the mix before the codec.
    # Compare a half-sum of independently calculated +6 and -12 dB branches.
    a, _ = capture(
        "parallel-gain",
        ["GRAPHIC 5", "GRAPHIC 10"],
        hot,
        parallel=True,
        parameters={"0": {"VOLUME": 18}, "1": {"VOLUME": 0}},
    )
    expected = [
        max(-FS, min(FS - 1, int(x * (10 ** (0.3) + 10 ** (-0.6)) * 0.5))) for x in ref
    ]
    assert max(abs(x - y) for x, y in zip(a, expected)) < 16
    # Four coherent, centered voices exceed full scale before the final EQ.
    # An output waveshaper or a saturated accumulator fails the ratio check.
    voices = {"DRY": 0}
    for letter in "ABCD":
        voices.update({letter + " VOL": 56, "VOICE " + letter: 25, letter + " PAN": 10})
    config = {"0": voices, "1": {"VOLUME": 0}}
    chord = [
        x for i in range(12000) for x in [round(0.8 * FS * math.sin(i * 0.031))] * 2
    ]
    pcm.wav(out / "voices.wav", chord)
    pcm.wav(out / "voices-quarter.wav", [x // 4 for x in chord])
    chain = ["QUADRAMASCHINE", "GRAPHIC 5"]
    a, _ = capture("voices", chain, out / "voices.wav", parameters=config)
    b, _ = capture(
        "voices-quarter", chain, out / "voices-quarter.wav", parameters=config
    )
    assert (
        max(map(abs, a)) > 0.50 * FS and max(abs(x - 4 * y) for x, y in zip(a, b)) < 60
    )

    # Compare the first two repeats of the actual CPU1 wet lane, leaving
    # enough silence to distinguish the dry endpoint and the loop gain.
    pulse = [0] * 20000
    pulse[1024:1056] = [FS // 2] * 32
    pcm.wav(out / "pulse.wav", pulse)
    paths["legacy-delay"] = ROOT / "archive/llfx/digital-delay/DIGITAL-DELAY-TEMPO.llfx"
    repeats, _ = capture(
        "delay-feedback",
        ["legacy-delay"],
        out / "pulse.wav",
        parameters={"0": {"TIME": 20, "FDBK": 60, "WET": 61, "DRY": 0}},
    )
    left = repeats[::2]
    assert not any(left[:1400]), "dry leak or early repeat"
    first = max(map(abs, left[1400:2000]))
    second = max(map(abs, left[2350:2950]))
    assert first > 0.3 * FS and 0.10 * first < second < 0.8 * first, (first, second)
    paths["RITMIK AMP"] = ROOT / "archive/llfx/ritmik-amp/RITMIK-AMP-v6.llfx"
    for key in ["CAB IR", "CAB OPEN"]:
        names = ["KENTAUR", "RITMIK AMP", key, "POLYPITCH"]
        audio, r = capture("auto-" + paths[key].stem, names, dma="minimal")
        assert r["last_dma_frames"] == 8 and max(map(abs, audio)) < FS - 1
    print(
        "PASS bypass, flat EQ, dry endpoints, series, parallel and CAB head/tail headroom"
    )


if __name__ == "__main__":
    main()
