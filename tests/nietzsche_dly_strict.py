# SPDX-License-Identifier: GPL-3.0-or-later
"""Strict COMPUMULATOR acceptance for NIETZSCHE DLY at 360 MHz and DMA8."""
import argparse
import ctypes as ct
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import wave

from nietzsche_dly import ROOT, params, rms, sine, time_index

BANK = ROOT / "web/modules/pedal-effects-v1"
PLATFORM = BANK / "PLATFORM-v1.llfx"
CABINET = BANK / "CABINET.llfx"
NAM = BANK / "NAM-DUAL.llfx"
CAB_IR = BANK / "CAB-IR.llfx"
SCHWARZLOCH = BANK / "schwarzloch.llfx"
IR = BANK / "ir/Atlanta.llir"


def make_case(files, params=None, events=(), **attrs):
    mask = (1 << len(files))-1
    return dict(dma=8, modules=list(map(str, files)), require_execution=[p.name for p in files],
                parameters=params or {}, events=[dict(frame=128, expect={"fx_live.enabled": mask}),
                                                 *events], **attrs)


def cases(module):
    all_heads = {"HEADS": 14, "MOD RATE": 140, "MOD DEPTH": 100}
    yield "empty", make_case([])
    yield "ddly", make_case([BANK/"ddly.llfx"],
                           {"0": {"#0": 310, "FEEDBACK": 38, "WET": 51,
                                  "HI CUT": 6500, "LO CUT": 120}})
    yield "factory", make_case([module])
    yield "maximum", make_case([module], {"0": {"TIME": time_index(1200), "WET": 61, "DRY": 0,
                                              "FEEDBACK": 150, "FB MODE": 1, **all_heads}},
                              pcm=[dict(start=58000, end=61000, min_rms=70)])
    yield "short", make_case([module], {"0": {"TIME": time_index(.5), "FEEDBACK": 95, **all_heads}},
                            mappings=[[21, 0, 0, time_index(.5), time_index(20)]], events=[
                                dict(frame=2000, cc=21, value=127),
                                dict(frame=7000, cc=21, value=0),
                            ])
    yield "storage", make_case([module], {"0": {"TIME": time_index(795), "WET": 61, "DRY": 0,
                                               "FEEDBACK": 0, **all_heads}},
        mappings=[[21, 0, 0, time_index(795), time_index(1200)], [22, 0, 18, 0, 18]],
        events=[
            dict(frame=48000, cc=21, value=5),   # 805 ms
            dict(frame=60000, cc=21, value=2),   # 800 ms
            dict(frame=72000, cc=21, value=127), # 1200 ms
            dict(frame=96000, cc=21, value=0),   # 795 ms
            dict(frame=122000, cc=22, value=21), # 1/4 straight
            dict(frame=142000, cc=22, value=106),# 1/4 dotted
            dict(frame=162000, cc=22, value=63), # 1/4 triplet
            dict(frame=180000, cc=22, value=0),
        ], pcm=[dict(start=i, end=i+2000, min_rms=50) for i in
                (40000, 50000, 61000, 74000, 98000, 125000, 145000, 165000, 183000)])
    for mode in (0, 1):
        for gain in (95, 100, 150):
            yield f"{'sum' if mode else 'last'}-{gain}", make_case([module], {"0": {
                "TIME": time_index(5), "FEEDBACK": gain, "FB MODE": mode, "HEADS": 3,
                "LOW CUT": 0, "HIGH CUT": 106, "MOD DEPTH": 0, "WET": 61, "DRY": 0,
            }})
    for name, tails in (("bypass", 1), ("bypass-no-tails", 0)):
        yield name, make_case([module], {"0": {
            "TIME": time_index(5), "FEEDBACK": 150, "HEADS": 3, "LOW CUT": 0,
            "HIGH CUT": 106, "MOD DEPTH": 0, "WET": 61, "DRY": 0, "TAILS": tails,
        }}, mappings=[[21, 0, 8]], events=[
            dict(frame=7000, cc=21, value=0),
            dict(frame=8000, expect={"fx_live.enabled": 0}),
            dict(frame=98000, cc=21, value=127),
            dict(frame=100000, expect={"fx_live.enabled": 1}),
        ])
    yield "platform-cabinet", make_case([PLATFORM, CABINET, module])
    for name, files in [("nam-cab-short", [NAM, CAB_IR, module]),
                        ("nam-cab-short-schwarzloch", [NAM, CAB_IR, module, SCHWARZLOCH])]:
        yield name, make_case(files, {"1": {"Long": 0}}, ir=str(IR), require_cpu1_jobs=True)


def write_pcm(path, samples):
    with wave.open(str(path), "wb") as stream:
        stream.setparams((2, 2, 48000, 0, "NONE", ""))
        stream.writeframes(struct.pack(f"<{len(samples)}h", *(v//256 for v in samples)))


def verify(name, spec, report, out):
    before, after = report["before"], report["after"]
    assert report["mode"] == "strict" and not report["failure"] and not report["diagnostics"], name
    assert report["clock_mhz"] == report["capture_clock_mhz"] == 360, name
    assert report["peak_dma_frames"] == report["last_dma_frames"] == 8, name
    assert all(not report[k] for k in ("late_blocks", "overwritten_blocks", "masked_blocks",
                                       "dma_gap_frames")), name
    assert report["minimum_slack_us"] > 0, name
    mask = (1 << len(spec["modules"]))-1
    assert after["fx_live.enabled"] == mask and not after["llp_missing"], name
    assert after["runtime_deadline_misses"] == before["runtime_deadline_misses"], name
    if "slot0_warmup_frames" in spec:
        assert before["slot0.budget_frames"] == spec["slot0_warmup_frames"], name
    if name in ("short", "storage"):
        frames = {e["frame"]: e["state"]["slot0.budget_frames"]
                  for e in report["events"] if "state" in e}
        for event in spec["events"]:
            if "cc" in event:
                # The per-slot budget counter restarts on parameter edits.
                assert 0 < frames[event["frame"]+96] <= 96, (name, event)
    if name.startswith("nam-"):
        assert after["spl.bound"] and not after["spl.long_on"], name
        assert after["nam_lane.jobs"] > before["nam_lane.jobs"], name
        for key in ("nam_lane.misses", "spl.misses", "spl.drops", "spl.overruns", "fm1_cpu1_fault.count"):
            assert after[key] == before[key], (name, key)
    if name.startswith("bypass"):
        with wave.open(str(out/"output.wav"), "rb") as stream:
            assert stream.getsampwidth() == 3
            data = stream.readframes(stream.getnframes())
        def samples(start, end):
            return [int.from_bytes(data[i:i+3], "little", signed=True)
                    for i in range(start*6,end*6,3)]
        assert rms(samples(5000,6900)) > 250000, "regeneration before bypass"
        during = rms(samples(8000, 10500))
        if name == "bypass":
            assert during > 10000, "spillover audible on bypass"
        else:
            assert during < 32, "TAILS OFF must stop wet audio at bypass"
        assert rms(samples(86000,97000)) < 32, "spillover must fall quiet"
        assert rms(samples(100000,103000)) < 32, "no stale tail on reactivation"
    print(f"{name}: {report['cpu0_irq_percent']:.2f}% CPU0 IRQ, "
          f"{report['irq_peak_us']:.2f} µs peak, {report['minimum_slack_us']:.2f} µs slack",
          flush=True)


def native_entry(image, work):
    from pedal_effects import interpreted

    work.mkdir()
    data = image.read_bytes()
    size, length, entry = struct.unpack_from("<HHH", data, 26)
    start = (68+24*data[32]+int.from_bytes(data[64:68], "little")+15) & ~15
    return interpreted(data[start:start+length], entry, work, size, None), ct.create_string_buffer(size)


def compare_native(reference, candidate):
    # Drive both PI32 images on the same DMA boundary. Live USB edits can
    # reach different blocks even with exactly matched LFO warmup.
    with tempfile.TemporaryDirectory() as tmp:
        entries = [native_entry(reference, Path(tmp)/"before"),
                   native_entry(candidate, Path(tmp)/"after")]
        source = sine(48000, 311)
        active = {"HEADS": 14, "MOD RATE": 140, "MOD DEPTH": 100, "FEEDBACK": 95}
        moving = {**active, "HEADS": 6, "WIDTH": 18, "LOW CUT": 0, "HIGH CUT": 106,
                  "FB MODE": 1, "HEAD 4": 42, "WET": 60, "DRY": 41}
        changes = [
            (48000, params()), (2000, params(.5, **active)), (5000, params(20, **active)),
            (5000, params(.5, **active)), (48000, params(795, **active)),
            (12000, params(805, **active)), (12000, params(800, **active)),
            (48000, params(1200, **active)), (48000, params(795, **active)),
            (160, params(795, **moving)), (160, params(20, **moving)),
            (160, params(20, sync_frames=24000, **moving)),
            (24000, params(20, sync_frames=16000, **moving)), (24000, params(20, **moving)),
            (8192, params(5, **{**moving, "MOD DEPTH": 0, "FEEDBACK": 150})),
            (8192, params(5, **{**moving, "MOD SHAPE": 1, "FEEDBACK": 0})),
            (8192, params(5, **{**moving, "MOD SHAPE": 0, "FEEDBACK": 150})),
        ]
        block = ct.c_int32*16
        frame = 0
        for count, values in changes:
            port = (ct.c_uint8*128).from_buffer_copy(bytes(values).ljust(128, b"\0"))
            port[72] = 1  # PI32 RAW INPUT presence, independent of host pointer size.
            for _ in range(count//8):
                offset = 2*(frame % 48000)
                sample = source[offset:offset+16]
                outputs = []
                for process, state in entries:
                    audio = block(*sample)
                    process(state, port, audio, 8)
                    outputs.append(bytes(audio))
                assert outputs[0] == outputs[1], f"PI32 PCM mismatch at frame {frame}"
                frame += 8
        print(f"PASS {frame} frames of bit-identical PI32 output with sample-aligned edits")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("module", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--case", action="append", default=[])
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--reference", type=Path, help="compare PI32 output to a package with the same control layout")
    args = parser.parse_args()
    if args.reference:
        compare_native(args.reference, args.module)
    args.out.mkdir(parents=True, exist_ok=True)
    capture = dict(cases(args.module.resolve()))
    names = args.case or list(capture)
    sources = {}
    if "storage" in names:
        sources["storage"] = args.out/"input-storage.wav"
        write_pcm(sources["storage"], sine(192000, 80))
    if "maximum" in names:
        sources["maximum"] = args.out/"input-maximum.wav"
        write_pcm(sources["maximum"], sine(12000, 220)+[0]*(2*55000))
    if any(name.startswith("bypass") for name in names):
        source = args.out/"input-bypass.wav"
        write_pcm(source, sine(2048, 420)+[0]*(2*103000))
        sources.update(bypass=source)
        sources["bypass-no-tails"] = source

    def run(name):
        spec = capture[name]
        # Loading a smaller LLFX changes the number of silent blocks before
        # capture. Align the free-running LFO to compare PCM across builds.
        if spec["modules"] and spec["modules"][0] == str(args.module.resolve()):
            spec["slot0_warmup_frames"] = 52800
        # Allow the foreground 2 ms to deliver each MIDI edit.
        if name in ("short", "storage"):
            edits = [e["frame"] for e in spec["events"] if "cc" in e]
            for frame in edits:
                spec["events"].append(dict(frame=frame+96, expect={"fx_live.enabled": 1}))
        out = args.out/name
        config = out.with_suffix(".json")
        config.write_text(json.dumps(spec, indent=2))
        command = [ROOT/"tools/compumulator.sh", "run", "--mode", "strict", "--mhz", "360",
                   "--firmware", args.firmware, "--scenario", config, "--out", out]
        if name in sources:
            command.extend(["--input", sources[name]])
        subprocess.run(command, check=True)
        verify(name, spec, json.loads((out/"report.json").read_bytes()), out)

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        list(pool.map(run, names))


if __name__ == "__main__":
    main()
