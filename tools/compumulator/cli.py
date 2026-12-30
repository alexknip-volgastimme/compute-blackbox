"""COMPUMULATOR headless Black Box test driver."""

import argparse
from array import array
from bisect import bisect_right
from collections import Counter
from hashlib import sha256
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave

from build import binary, BUILD, HERE, UPSTREAM
from fixture import prepare, PROFILES, unified_fixture
import diagnostics
import pcm
import scenario
import symbols


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2, allow_nan=False) + "\n")


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def symbolizer(funcs, ranges):
    funcs = sorted([*funcs, *((r["address"], r["code_bytes"], "LLFX/" + r["file"]) for r in ranges)])
    starts = [f[0] for f in funcs]

    def resolve(pc):
        i = bisect_right(starts, pc) - 1
        if i >= 0 and pc < starts[i] + funcs[i][1]:
            return funcs[i][2]
        return f"0x{pc:08x}"

    return resolve


def profile(hist, resolve, hz):
    totals, peak = Counter(), {}
    for pc, ticks in hist.items():
        pc = int(pc)
        name = resolve(pc)
        totals[name] += ticks
        if ticks > peak.get(name, (0, 0))[1]:
            peak[name] = (pc, ticks)
    return [
        {"function": name, "pc": hex(peak[name][0]), "sampled_us": ticks * 1e6 / hz}
        for name, ticks in totals.most_common()
    ]


def capture(args):
    # The paired packages share the library format but boot at different XIP offsets.
    # Select the board before building, including runs with a saved NOR.
    firmware = args.firmware.read_bytes()
    markers = firmware[47:960:48]
    product = bytes((b-i-1) & 255 for i, b in enumerate(markers) if b != 125)
    script = json.loads(args.scenario.read_text()) if args.scenario else {}
    base = args.scenario.resolve().parent if args.scenario else Path.cwd()
    modules = [p.resolve() for p in args.module] or [
        (base / path).resolve() for path in script.get("modules", [])
    ]
    library_modules = [(base / path).resolve() for path in script.get("library_modules", [])]
    dma = args.dma or script.get("dma")
    if dma is not None and dma not in (*PROFILES, "minimal"):
        raise ValueError(f"expected minimal or DMA in {PROFILES}")
    elf = args.elf
    if elf is None:
        sibling = args.firmware.parent / "compute.elf"
        manifest = args.firmware.parent / "manifest.json"
        if sibling.is_file() and manifest.is_file():
            packages = json.loads(manifest.read_bytes())["packages"]
            if not any(row["file"] == args.firmware.name and
                       row["sha256"] == sha256(firmware).hexdigest() for row in packages):
                raise ValueError(f"{args.firmware}: local ELF belongs to a different build; use a matching --elf")
            elf = sibling
    exe = binary(modern=product in (b"BlackBox_975",b"BlackBox_977"))
    funcs, watches, memory, stacks = [], {}, [], []
    samples = pcm.read(args.input) if args.input else pcm.probe()
    samples.extend(array("i", [0]) * (2 * scenario.integer(script.get("tail_frames", 0), 0, 48000 * 600)))
    frames = len(samples) // 2
    if args.out:
        out = args.out.resolve()
        out.mkdir(parents=True, exist_ok=True)
        if any(out.iterdir()):
            raise ValueError(f"output directory already contains files: {out}")
    else:
        out = Path(tempfile.mkdtemp(prefix="run-", dir=BUILD))
    print(f"COMPUMULATOR {out}", flush=True)
    if args.input is None:
        pcm.wav(out / "input.wav", samples[: 2 * (frames - script.get("tail_frames", 0))])
    with tempfile.TemporaryDirectory(dir=out) as t:
        tmp = Path(t)
        job = {
            "mode": args.mode,
            "dma": dma,
            "warmup_ms": args.warmup_ms,
            "slot0_warmup_frames": scenario.integer(script.get("slot0_warmup_frames",0),0,480000),
            "dma_warmup_transfers": scenario.integer(script.get("dma_warmup_transfers",0),0,480000),
            "firmware": str(args.firmware.resolve()),
            "frames": frames,
            "pcm": str(tmp / "input.pcm"),
            "modules": [{"file": str(p), "name": p.name} for p in dict.fromkeys([*modules, *library_modules])],
            "usb_capture": args.usb_capture,
            "usb_playback_open_ms": scenario.integer(script.get("usb_playback_open_ms",0),0,args.warmup_ms),
            "usb_attach_ms": scenario.integer(script.get("usb_attach_ms",0),0,args.warmup_ms),
            "usb_rate": args.usb_rate,
            "usb_playback": args.usb_playback or args.reamp,
            "reamp": args.reamp,
        }
        if args.mhz and "overclock" in script:
            raise ValueError("choose either --mhz or scenario overclock")
        policy = script.get("overclock", "on" if args.mhz == 396 else "off")
        if args.flash_in:
            layout_fields = {"bindings", "scenes", "mappings", "parallel", "parameters", "presets",
                             "overclock", "ir", "long_tap_mute", "midi_bpm", "dsp_limit"}
            if args.nor or args.legacy_preset or args.mhz or layout_fields.intersection(script):
                raise ValueError("--flash-in uses the presets in the image; omit initial fixture settings")
            # Modules identify resident binaries for profiling. DMA selects the
            # expected capture size, as the guest has already stored its preset.
            job["dma"] = 0 if dma == "minimal" else dma
        elif dma or modules or library_modules or args.reamp or args.mhz or "overclock" in script or "ir" in script:
            bindings = script.get("bindings")
            if bindings is not None and (
                len(bindings) != len(modules) or any(type(v) != int or not 0 <= v < 64 for v in bindings)
            ):
                raise ValueError("bindings must contain one six-button mask per slot")
            modern_bank = False
            if product in (b"BlackBox_976",b"BlackBox_977"):
                # Identify the storage ABI from the application, including standalone FWSCs.
                sys.path.insert(0,str(HERE.parent))
                from pxpkg import sfc, KEY
                start = 1024+20+(0x6000 if product.endswith(b"7") else 0x4000)
                region = bytearray(firmware[start:start+0x4d000])
                sfc(region,0,len(region),0,KEY)
                modern_bank = b"|LIB6|1.6|" in region
            fixture = prepare(
                modules,
                dma or 16,
                script.get("scenes"),
                script.get("mappings", []),
                script.get("parallel", False),
                bindings,
                args.reamp,
                script.get("parameters"),
                script.get("presets", []),
                args.legacy_preset,
                policy,
                base / script["ir"] if "ir" in script else None,
                script.get("long_tap_mute", True),
                script.get("midi_bpm", False),
                library_modules,
                scenario.integer(script.get("dsp_limit",90),50,90),
                llp6=modern_bank,
            )
            if product in (b"BlackBox_976",b"BlackBox_977"):
                from fixture import lib6_fixture
                fixture = lib6_fixture(fixture, modern_bank)
            elif product in (b"BlackBox_973", b"BlackBox_974", b"BlackBox_975"):
                fixture = unified_fixture(fixture, expanded=product != b"BlackBox_973",
                                          packed=(b"FELUCCA-LOADER-1UFS5" in firmware or
                                                  b"FELUCCA-LOADER-1UFS6" in firmware))
            (tmp / "nor").write_bytes(fixture)
            job["fixture"] = str(tmp / "nor")
            job["dma"] = 0 if dma == "minimal" else dma or 16
        if elf:
            segments, funcs, watches, memory, stacks = symbols.load(elf)
            image = bytearray()
            for addr, data in sorted(segments):
                if addr != 0x2000120 + len(image):
                    raise ValueError("unexpected ELF load address")
                image.extend(data)
            (tmp / "image").write_bytes(image)
            job["elf_image"] = str(tmp / "image")
        if args.nor:
            if job.get("fixture"):
                raise ValueError(
                    "--nor supplies the complete fixture; choose it without --dma/--module/--reamp"
                )
            if args.nor.stat().st_size not in (0x5B000,0x61000,0x63000,0xb3000,0xb5000,0xa9000):
                raise ValueError("expected 0x5b000, 0x61000, 0x63000, 0xb3000 0xb5000 or 0xa9000 bytes of M6/LLP/panel NOR data")
            job["fixture"] = str(args.nor.resolve())
        if args.flash_in:
            if args.flash_in.stat().st_size != 1 << 20:
                raise ValueError("--flash-in requires a 1 MiB physical NOR")
            import flash
            physical = args.flash_in.read_bytes()
            (tmp / "physical.nor").write_bytes(physical)
            job["flash_in"] = str(tmp / "physical.nor")
            try:
                flash.boot_profile(physical)
            except ValueError:
                job["verified_spl"] = False  # package-generated SPL placeholders must match byte for byte
            else:
                job["verified_spl"] = True
        cut = args.flash_cut
        if cut is None and "FM1_FLASH_CUT" in os.environ:
            cut = int(os.environ["FM1_FLASH_CUT"])
        if cut is not None:
            scenario.integer(cut, 1, 0xffffffff)
        if args.save_flash or cut is not None:
            job["flash_out"] = str(out / "physical.nor")
        if args.trace_flash:
            job["flash_trace"] = str(out / "flash.jsonl")
        if args.save_nor:
            job["save_nor"] = str(out / "settings.nor")
        job["stacks"] = stacks
        job["watch"] = watches
        job["stale_dma_history"] = script.get("stale_dma_history", False)
        job["events"] = scenario.events(script.get("events", []), frames, watches)
        job["needs_usb"] = args.usb_capture or job["usb_playback"] or any("midi" in e for e in job["events"])
        (tmp / "input.pcm").write_bytes(pcm.little(samples))
        write_json(tmp / "job", job)
        env = os.environ.copy()
        if cut is not None:
            env["FM1_FLASH_CUT"] = str(cut)
        subprocess.run([exe, tmp / "job"], check=True, cwd=out, env=env)
    r = json.loads((out / "machine.json").read_text())
    timing = os.environ.get("COMPUMULATOR_PI32", "")
    if timing and (r.get("pi32_timing") != timing or
                   r.get("alnk_ticks") != int(os.getenv("COMPUMULATOR_ALNK_TICKS", "80"))):
        raise ValueError("Selected emulator did not apply the requested PI32 model")
    raw = out / "output.pcm"
    output = pcm.words(raw.read_bytes())
    pcm.wav(out / "output.wav", output)
    raw.unlink()
    if args.usb_capture and (out / "usb.pcm").exists():
        usb = out / "usb.pcm"
        if r["usb"]["rate"] and usb.stat().st_size:
            with wave.open(str(out / "usb.wav"), "wb") as w:
                w.setparams((2, 2, r["usb"]["rate"], 0, "NONE", ""))
                w.writeframes(usb.read_bytes())
        usb.unlink()
    resolve = symbolizer(funcs, r["module_ranges"])
    by_core = [{}, {}]
    epochs = r.pop("epochs")
    for epoch in epochs:
        names = symbolizer(funcs, epoch["ranges"])
        for core, hist in enumerate(epoch.pop("ticks")):
            for row in profile(hist, names, r["ticks_per_second"]):
                entry = by_core[core].setdefault(row["function"], dict(row, sampled_us=0))
                entry["sampled_us"] += row["sampled_us"]
    r["profile"] = [sorted(hist.values(), key=lambda row: -row["sampled_us"]) for hist in by_core]
    r["image_epochs"] = epochs
    if elf and r["capture_ticks"]:
        active_us = sum(x["sampled_us"] for x in r["profile"][1] if x["function"] != "fm1_cpu1_main")
        r["cpu1_outside_dispatcher_percent"] = (
            100 * active_us * r["ticks_per_second"] / (1e6 * r["capture_ticks"])
        )
    r["elf_load_segments"] = memory
    live_images = [v for k, v in r["after"].items() if k.startswith("slot") and k.endswith(".image")]
    end_images = epochs[-1]["ranges"]
    r["ram"] = {
        "elf_reserved_main_sram_bytes": sum(
            m["reserved_bytes"] for m in memory if 0x1C00000 <= m["address"] < 0x1C80000
        ),
        "resident_llfx_image_bytes": sum(m["image_bytes"] for m in end_images),
        "live_llfx_declared_state_bytes": (
            sum(
                m["state_bytes_per_instance"]
                for ptr in live_images
                for m in end_images
                if m["image_address"] == ptr
            )
            if elf and "fx_live.enabled" in watches
            else None
        ),
    }
    r["cpu0_firmware_percent"] = r["after"].get("cpu0_percent")
    if r["cpu0_firmware_percent"] is not None and r["cpu0_firmware_percent"] > 100:
        r["cpu0_firmware_percent"] = None
    r["requested_dma"] = job["dma"]
    r["provenance"] = {
        "upstream": UPSTREAM,
        "emulator_sha256": digest(exe),
        "warmup_ms": args.warmup_ms,
        "physical_input_sha256": sha256(physical).hexdigest() if args.flash_in else None,
        "physical_output_sha256": digest(out / "physical.nor") if "flash_out" in job else None,
        "flash_cut": cut,
        "nor_sha256": digest(args.nor) if args.nor else None,
        "reamp": args.reamp,
        "usb_capture": args.usb_capture,
        "usb_playback": job["usb_playback"],
        "usb_rate": args.usb_rate,
        "ir_sha256": digest(base / script["ir"]) if "ir" in script else None,
        "usb_sie_ns": os.getenv("FM1_USB_SIE_NS", "1000"),
        "patch_sha256": digest(HERE / "blackbox.patch"),
        "firmware_sha256": digest(args.firmware),
        "elf_sha256": digest(elf) if elf else None,
        "di_pcm_sha256": sha256(pcm.little(samples)).hexdigest(),
        "scenario_sha256": digest(args.scenario) if args.scenario else None,
        "modules": [[p.name, digest(p)] for p in modules],
    }
    r["frames"] = len(output) // 2
    r["output_sha256"] = digest(out / "output.wav")
    r["peak_pcm24"] = max(map(abs, output), default=0)
    problems = []
    if args.mhz and r["capture_clock_mhz"] != args.mhz:
        problems.append((0, f"preset requested {args.mhz} MHz, PLL2 at {r['capture_clock_mhz']} MHz"))
    if cut is not None and not r["power_cut"]:
        problems.append((0, f"requested NOR cut at operation {cut} was not reached"))
    if r["failure"]:
        problems.append((0, r["failure"]))
    if r["frames"] != frames or not r["irqs"]:
        problems.append((0, "incomplete DMA/IRQ capture"))
    if args.usb_capture and r["usb"]["rate"] != args.usb_rate:
        problems.append((0, "USB capture rate differs from requested rate"))
    if args.usb_capture and not (out / "usb.wav").is_file():
        problems.append((0, "USB capture did not deliver audio"))
    if job["usb_playback"] and (not r["usb"]["out_packets"] or r["usb"]["out_lost"]):
        problems.append((0, "USB playback did not deliver all requested packets"))
    if r["usb"]["underruns"]:
        problems.append((0, "USB IN token encountered an empty endpoint"))
    if r["usb"]["midi_pending"]:
        problems.append((frames - 1, "MIDI messages still queued at capture end"))
    if r["frames"] and not r["peak_pcm24"] and any(samples) and not script.get("expect_silence", False):
        problems.append((0, "entire output is silent with active DI"))
    for name in sorted({p.name for p in modules}):
        if not any(m["file"] == name for m in r["module_ranges"]):
            problems.append((0, "firmware did not load " + name + " into executable SRAM"))
    for event in r["events"]:
        for field, expected in event["event"].get("check", {}).items():
            actual = event["state"].get(field)
            if actual != expected:
                problems.append((event["frame"], f"{field} expected {expected}, got {actual}"))
    for name in script.get("require_execution", []):
        if not any(f["function"] == "LLFX/" + name for core in r["profile"] for f in core):
            problems.append((0, "no execution sample for " + name))
    if script.get("require_cpu1_jobs") and r["after"].get("fm1_cpu1_mb.jobs", 0) <= r["before"].get(
        "fm1_cpu1_mb.jobs", 0
    ):
        problems.append((0, "CPU1 completed no DSP jobs"))
    trace = out / "blocks.jsonl"
    problems.extend(diagnostics.timing_failures(trace, r, script))
    problems.extend(pcm.inspect(output, script.get("pcm", [])))
    if not args.input or "latency_impulse_frame" in script:
        origin = script.get("latency_impulse_frame", 64)
        hit = next(
            (
                i
                for i in range(origin, min(origin + 416, len(output) // 2))
                if max(abs(output[2 * i]), abs(output[2 * i + 1])) >= 1024
            ),
            None,
        )
        r["impulse_latency_frames"] = None if hit is None else hit - origin
    r["diagnostics"] = []
    context = diagnostics.contexts(trace, (frame for frame, _ in problems))
    for i, (frame, why) in enumerate(problems):
        nearby = context[frame]
        epoch = next((ep for ep in epochs if ep["start"] <= frame < ep["end"]), epochs[-1])
        resolve = symbolizer(funcs, epoch["ranges"])
        d = {
            "frame": frame,
            "reason": why,
            "nearby_blocks": nearby,
            "functions": sorted(
                {
                    resolve(b[k])
                    for b in nearby
                    for k in ("irq_pc_sample", "cpu0_irq_hot_pc", "cpu1_hot_pc", "cpu0_pc", "cpu1_pc")
                    if b[k]
                }
            ),
        }
        if output and i < 16:
            lo = max(0, min(frame - 480, r["frames"] - 960))
            d["wav"] = f"problem-{i+1}.wav"
            pcm.wav(out / d["wav"], output[2 * lo : 2 * (lo + 1440)])
        r["diagnostics"].append(d)
    write_json(out / "report.json", r)
    (out / "machine.json").unlink()
    print(
        f"{r['frames']} frames, {r['irqs']} IRQ, peak {r['irq_peak_us']:.2f} µs, "
        f"minimum slack {r['minimum_slack_us']} µs, {len(problems)} diagnostics"
    )
    return 1 if problems else 0


def compare(args):
    a, b = [json.loads(p.read_text()) for p in (args.reference, args.candidate)]
    for key in ("di_pcm_sha256", "scenario_sha256", "reamp", "usb_capture", "warmup_ms"):
        if a["provenance"][key] != b["provenance"][key]:
            raise ValueError("incompatible test input or scenario")
    for key in ("physical_input_sha256", "nor_sha256", "flash_cut"):
        if a["provenance"].get(key) != b["provenance"].get(key):
            raise ValueError("incompatible initial NOR or flash cut")
    if a["provenance"].get("usb_rate", 48000) != b["provenance"].get("usb_rate", 48000):
        raise ValueError("incompatible USB sample rates")
    for key in ("usb_playback", "ir_sha256"):
        default = a["provenance"]["reamp"] if key == "usb_playback" else None
        if a["provenance"].get(key, default) != b["provenance"].get(key, default):
            raise ValueError("incompatible USB playback or cabinet IR")
    if any(a.get(k) != b.get(k) for k in ("mode", "requested_dma", "frames", "rate", "capture_clock_mhz", "clock_mhz")):
        raise ValueError("timing mode and CPU clock must agree")
    metrics = (
        "irq_peak_us",
        "minimum_slack_us",
        "late_blocks",
        "overwritten_blocks",
        "cpu0_irq_percent",
        "cpu1_scheduled_percent",
        "dma_gap_frames",
        "impulse_latency_frames",
    )
    failed = bool(b["diagnostics"])
    delta = {k: b[k] - a[k] for k in metrics if a.get(k) is not None and b.get(k) is not None}
    same = a["output_sha256"] == b["output_sha256"]
    if args.max_peak_increase_us is not None and delta["irq_peak_us"] > args.max_peak_increase_us:
        failed = True
    result = {
        "reference_dma": a["last_dma_frames"],
        "candidate_dma": b["last_dma_frames"],
        "delta": delta,
        "same_pcm": same,
        "diagnostics": b["diagnostics"],
    }
    for core in range(2):
        old = {f["function"]: f["sampled_us"] for f in a["profile"][core]}
        new = {f["function"]: f["sampled_us"] for f in b["profile"][core]}
        diffs = [(name, new.get(name, 0) - old.get(name, 0)) for name in sorted(old.keys() | new.keys())]
        result[f"cpu{core}_largest_changes_us"] = sorted(diffs, key=lambda p: -abs(p[1]))[:10]
    if args.exact_pcm and not same:
        left, right = [pcm.read(p.parent / "output.wav") for p in (args.reference, args.candidate)]
        pos = next(
            (i // 2 for i, (x, y) in enumerate(zip(left, right)) if x != y),
            min(len(left), len(right)) // 2,
        )
        result["first_changed_frame"] = pos
        target = Path(tempfile.mkdtemp(prefix="regression-", dir=args.candidate.parent))
        result["evidence"] = str(target.resolve())
        for path, data, label in [
            (args.reference, left, "reference"),
            (args.candidate, right, "candidate"),
        ]:
            pcm.wav(target / f"{label}.wav", data[2 * max(0, pos - 480) : 2 * (pos + 960)])
            with (path.parent / "blocks.jsonl").open() as trace:
                result[label + "_block"] = next(
                    (b for line in trace if (b := json.loads(line))["end"] > pos), None
                )
        write_json(target / "comparison.json", result)
    print(json.dumps(result, indent=2))
    return int(failed or (args.exact_pcm and not same))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)
    sub.add_parser("build")
    p = sub.add_parser("run")
    p.add_argument("--firmware", required=True, type=Path)
    p.add_argument("--elf", type=Path, help="matching compute.elf (auto-detected beside package)")
    p.add_argument("--module", action="append", default=[], type=Path)
    p.add_argument("--input", type=Path, help="48 kHz DI WAV (default: deterministic impulse/pluck)")
    p.add_argument("--scenario", type=Path)
    p.add_argument("--dma", type=int, choices=PROFILES)
    p.add_argument("--out", type=Path)
    p.add_argument(
        "--legacy-preset", action="store_true", help="encode initial presets in the older LLP1 format"
    )
    p.add_argument("--flash-in", type=Path, help="restore the whole physical 1 MiB chip before boot")
    p.add_argument("--save-flash", action="store_true", help="export physical.nor on completion or guest failure")
    p.add_argument("--trace-flash", action="store_true", help="write SPI0 read/program/erase transactions to flash.jsonl")
    p.add_argument("--flash-cut", type=int, help="cut upstream NOR mutation N in half and export the chip")
    p.add_argument("--nor", type=Path, help="initial library, LLP and panel sectors from --save-nor")
    p.add_argument(
        "--save-nor", action="store_true", help="save resulting settings.nor in output directory"
    )
    p.add_argument("--warmup-ms", type=int, default=1500)
    p.add_argument(
        "--mhz",
        type=int,
        choices=(360, 396),
        help="request this frequency in the initial preset (default 360)",
    )
    p.add_argument(
        "--mode",
        choices=("fast", "strict"),
        default="strict" if os.getenv("FM1_STRICT") == "1" else "fast",
    )
    p.add_argument(
        "--reamp", action="store_true", help="feed WAV via USB EP4 OUT and select preset reamp"
    )
    p.add_argument("--usb-rate", type=int, choices=(44100, 48000), default=48000, help="host UAC rate in Hz")
    p.add_argument("--usb-playback", action="store_true", help="stream EP4 OUT while processing guitar input")
    p.add_argument("--usb-capture", action="store_true")
    c = sub.add_parser("compare")
    c.add_argument("reference", type=Path)
    c.add_argument("candidate", type=Path)
    c.add_argument("--exact-pcm", action="store_true")
    c.add_argument("--max-peak-increase-us", type=float)
    f = sub.add_parser("flash-check", help="check physical ranges (default: recovery-protected sectors)")
    f.add_argument("before", type=Path)
    f.add_argument("after", type=Path)
    f.add_argument("--preserve", action="append", metavar="START:END", help="end exclusive, repeatable")
    f.add_argument("--trace", type=Path, help="also reject transient writes in the protected ranges")
    args = parser.parse_args()
    if args.cmd == "flash-check":
        import flash
        return flash.check(args)
    if args.cmd == "build":
        print(binary())
        return 0
    if args.cmd == "compare":
        return compare(args)
    scenario.integer(args.warmup_ms, 0, 600000)
    return capture(args)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError, wave.Error) as e:
        sys.exit(f"COMPUMULATOR: {e}")
