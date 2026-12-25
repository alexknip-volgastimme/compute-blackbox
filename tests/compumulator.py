"""Boot production pi32v2 binaries, exercise actual IRQs and compare repeat runs."""

from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools/compumulator.sh"
sys.path.insert(0, str(ROOT / "tools/compumulator"))
import pcm
from profile_dsp import scenario as dsp_scenario


def package(path):
    return path / next(
        p["file"] for p in json.loads((path / "manifest.json").read_text())["packages"]
        if p["model"] == "BlackBox"
    )


FW = (Path(sys.argv[2]) if sys.argv[1] == "--cold-cab-only" else package(Path(sys.argv[1])))
# The current CAB-IR requires the unified loader's split hardware FFT service.
CAB_FW = package(Path(sys.argv[2])) if len(sys.argv) > 2 and sys.argv[1] != "--cold-cab-only" else FW
WET = ROOT / "tools/compumulator/scenarios/wet.json"
DELAY = ROOT / "build/modules/DIGITAL-DELAY-TEMPO.llfx"


def command(*args, status=0):
    rc = subprocess.run([str(TOOL), *map(str, args)]).returncode
    assert rc == status, (rc, args)


def run(folder, *args, status=0, firmware=FW):
    command("run", "--firmware", firmware, "--out", folder, *args, status=status)
    return json.loads((folder / "report.json").read_text())


def auto_tap_test(dest):
    # A quiet dry signal exposes the fade. Two stronger attacks 600 ms
    # apart reach the detector even while the pre-FX gain is zero.
    tap_input = dest / "tap.wav"
    samples = [4096, -4096] * 106000
    for start in [63200, 92000]:
        samples[2*start:2*(start+240)] = [3000000, -3000000] * 240
    pcm.wav(tap_input, samples)
    for mute in (True, False):
        scenario = dest / "auto-tap.json"
        scenario.write_text(json.dumps({"dma": 16, "long_tap_mute": mute, "events": [
            {"frame": 1200, "button": "down", "action": "hold", "duration": 63000},
            {"frame": 22000, "expect": {"tap_mode": 1, "auto_tap.mode": 0}},
            {"frame": 54000, "expect": {"tap_mode": 1, "auto_tap.mode": 0}},
            {"frame": 61500, "expect": {"auto_tap.mode": 3 if mute else 1, "auto_tap.attenuation": 512 if mute else 0}},
            {"frame": 70000, "expect": {"tap_mode": 1, "auto_tap.mode": 3 if mute else 1}},
            {"frame": 95000, "expect": {"preset_bpm": 100}},
            {"frame": 98000, "button": "down", "action": "hold", "duration": 2000},
            {"frame": 99000, "expect": {"tap_mode": 1}},
            {"frame": 103000, "expect": {"tap_mode": 0, "auto_tap.attenuation": 0, "preset_bpm": 100}}
        ]}))
        out = dest / ("tap-muted" if mute else "tap-live")
        run(out, "--scenario", scenario, "--input", tap_input, "--mode", "strict")
        left = pcm.read(out / "output.wav")[::2]
        assert left[30000] == left[104000] > 0
        if mute:
            assert not any(left[61500:95000])
            for transition in [left[30000:61500], left[95000:104000]]:
                ramp = [x for x in transition if 0 < x < left[30000]]
                assert 480 <= len(ramp) <= 960
        else:
            assert max(left[61500:95000]) > left[30000]

    # A note already in the delay must echo during mute. The later note
    # reaches USB capture and the onset detector, but never enters delay RAM.
    delay_input = dest / "tap-delay.wav"
    samples = [0] * (106000*2)
    for start in [45000, 68000]:
        samples[2*start:2*(start+240)] = [2000000,2000000]*240
    pcm.wav(delay_input, samples)
    scenario.write_text(json.dumps({"dma": 16, "parameters": {"0": {"TIME": 363, "FDBK": 0}},
        "events": [{"frame": 1200, "button": "down", "action": "hold", "duration": 63000}]}))
    out = dest / "tap-delay"
    run(out, "--scenario", scenario, "--input", delay_input, "--module", DELAY,
        "--usb-capture", "--mode", "strict")
    left = pcm.read(out / "output.wav")[::2]
    assert max(map(abs,left[61500:64500])) > 1000
    assert max(map(abs,left[65000:94000])) < 256
    assert max(map(abs,pcm.read(out / "usb.wav")[2*67000:2*69500])) > 1000


def cold_cab(firmware, dest):
    spec = dsp_scenario("full-harm", 8)
    scenario = dest / "cold-cab.json"
    scenario.write_text(json.dumps(dict(spec, usb_playback_open_ms=1000)))
    options = ("--scenario", scenario, "--mode", "strict", "--usb-playback",
               "--usb-capture", "--mhz", 360)
    cold = run(dest / "cold-cab", *options, status=1, firmware=firmware)
    assert [d["reason"] for d in cold["diagnostics"]] == [
        "USB capture rate differs from requested rate", "USB capture did not deliver audio"]
    assert cold["usb"]["rate"] == cold["usb"]["packets"] == cold["usb"]["out_lost"] == 0
    assert cold["usb"]["out_packets"] == 250
    for phase in ("before", "after"):
        state = cold[phase]
        assert not state["usb_audio.capture.enabled"]
        assert state["usb_audio.playback.enabled"] and state["usb_audio.playback.rate"] == 48000
        # The warning describes the latest DMA decision. Successful OUT
        # admission supersedes the earlier refused IN request.
        assert state["adaptive_services"] == 8 and not state["adaptive_warning"]
    assert cold["after"]["fx_live.enabled"] == 63 and cold["after"]["spl.long_on"] == 1
    assert cold["last_dma_frames"] == cold["peak_dma_frames"] == 8
    assert cold["minimum_slack_us"] > 0 and cold["peak_pcm24"] > 1000

    # After the same graph has been admitted, negotiation succeeds in both
    # directions and the host receives a complete capture window.
    scenario.write_text(json.dumps(dict(spec, usb_attach_ms=1100)))
    recovered = run(dest / "cab-sram", *options, "--warmup-ms", 2200, firmware=firmware)
    state = recovered["after"]
    assert state["fx_live.enabled"] == 63 and state["spl.long_on"] == 1
    # The heavier duplex graph can be admitted with a headroom warning.
    # Successful negotiation and consistent playback are the recovery contract.
    assert state["adaptive_services"] == 12
    for stream in ("capture", "playback"):
        assert state[f"usb_audio.{stream}.enabled"] and state[f"usb_audio.{stream}.rate"] == 48000
    assert recovered["last_dma_frames"] == recovered["peak_dma_frames"] == 8
    assert recovered["minimum_slack_us"] > 0 and recovered["peak_pcm24"] > 1000
    assert recovered["usb"]["packets"] == recovered["usb"]["out_packets"] == 250
    assert recovered["usb"]["rate"] == 48000
    assert recovered["usb"]["underruns"] == recovered["usb"]["out_lost"] == 0
    print("PASS early USB IN refusal, independent OUT and delayed duplex recovery")
    return recovered


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        dest = Path(tmp)
        di = dest / "di.wav"
        pcm.wav(di, pcm.probe())
        args = ("--input", di, "--scenario", WET, "--module", DELAY)
        fast = run(dest / "fast", "--dma", 8, *args)
        assert fast["clock_mhz"] == fast["after"]["clock_actual_mhz"] == 360
        assert min(fast["instructions"]) > 0
        assert fast["last_dma_frames"] == 8 and fast["irqs"] == 1500
        assert fast["rx_address"] != fast["tx_address"] and fast["peak_pcm24"] > 1000
        assert fast["after"]["fm1_cpu1_mb.jobs"] > fast["before"]["fm1_cpu1_mb.jobs"]
        args = (*args, "--mode", "strict", "--dma", 16)
        ref = run(dest / "strict", *args)
        other = run(dest / "repeat", *args)
        assert ref == other
        assert (dest / "strict/blocks.jsonl").read_bytes() == (dest / "repeat/blocks.jsonl").read_bytes()
        assert ref["last_dma_frames"] == 16 and ref["irqs"] == 750 and ref["minimum_slack_us"] > 0
        assert ref["after"]["llp_edit.scene"] == 0
        command("compare", dest / "strict/report.json", dest / "repeat/report.json", "--exact-pcm")
        boost = run(dest / "boost", "--mhz", 396, *args)
        assert boost["after"]["clock_actual_mhz"] == 396 and boost["irqs"] == ref["irqs"]
        assert boost["output_sha256"] == ref["output_sha256"]
        assert boost["cpu0_irq_percent"] < ref["cpu0_irq_percent"]

        auto_tap_test(dest)

        def wet_time(report):
            return next(
                row["sampled_us"] for row in report["profile"][1] if row["function"] == "LLFX/" + DELAY.name
            )

        assert wet_time(boost) < wet_time(ref)
        switch = run(
            dest / "clock",
            "--scenario",
            ROOT / "tools/compumulator/scenarios/overclock.json",
            "--module",
            ROOT / "build/modules/pedal-effects/polyharm.llfx",
            "--mode",
            "strict",
        )
        assert switch["before"]["clock_actual_mhz"] == switch["capture_clock_mhz"] == 396
        assert switch["after"]["clock_actual_mhz"] == switch["clock_mhz"] == 360
        assert [mhz for _, mhz in switch["pll2_transitions"]] == [396, 360]
        assert (
            switch["pll2_transitions"][0][0]
            < switch["capture_start_tick"]
            < switch["pll2_transitions"][1][0]
        )
        usb = run(dest / "usb", "--input", di, "--reamp", "--usb-capture", "--dma", 16, "--mhz", 396)
        assert usb["after"]["clock_actual_mhz"] == 396 and usb["rate"] == 48000
        assert usb["usb"]["out_packets"] == usb["usb"]["packets"] == 250
        assert usb["peak_pcm24"] > 1000 and usb["usb"]["out_packets"] > 0
        assert usb["usb"]["packets"] > 0 and (dest / "usb/usb.wav").is_file()

        def cab_run(*args, **kwargs):
            return run(*args, firmware=CAB_FW, **kwargs)

        # Keep the guitar route active while EP4 IN and OUT both stream.
        library = ROOT / "web/modules/pedal-effects-v1"
        for reverb in (None, "hall", "schwarzloch"):
            modules = [library / "CAB-IR.llfx"]
            if reverb:
                modules.append(library / (reverb + ".llfx"))
            scenario = dest / "cab-duplex.json"
            scenario.write_text(json.dumps({
                "modules": [str(path) for path in modules],
                "parameters": {"0": {"Long": 1}},
                "ir": str(library / "ir/Atlanta.llir"),
                "require_execution": [path.name for path in modules],
            }))
            def duplex(pair):
                frames, mhz = pair
                r = cab_run(dest / f"cab-{reverb}-{frames}-{mhz}", "--scenario", scenario,
                        "--usb-capture", "--usb-playback", "--mode", "strict",
                        "--dma", frames, "--mhz", mhz)
                before, after = r["before"], r["after"]
                assert before["spl.long_on"] == after["spl.long_on"] == after["spl.bound"] == 1
                assert after["spl.sequence"] > before["spl.sequence"]
                assert (after["wet.submitted"] > before["wet.submitted"]) == (reverb == "hall")
                assert after["clock_actual_mhz"] == mhz and r["last_dma_frames"] == frames
                assert r["usb"]["packets"] == r["usb"]["out_packets"] == 250
                assert r["minimum_slack_us"] > 0
                for counter in ("spl.misses", "spl.drops", "spl.overruns", "wet.misses"):
                    assert after[counter] == before[counter], counter
                worker = {row["function"] for row in r["profile"][1]}
                assert "LLFX/CAB-IR.llfx" in worker
                if reverb == "schwarzloch":
                    assert "LLFX/schwarzloch.llfx" not in worker
                    assert any(row["function"] == "LLFX/schwarzloch.llfx" for row in r["profile"][0])
                assert worker.isdisjoint({"usb_render_batch", "usb_filter_block", "filter_stereo"})

            with ThreadPoolExecutor(4) as pool:
                list(pool.map(duplex, [(8,360),(8,396),(16,360),(16,396)]))

        heavy = dest / "six-duplex.json"
        # On the paired build a six-module preset is still loading at the
        # first SET_INTERFACE. Exercise immediate and post-load negotiation
        # independently. Neither refused endpoint may remain half-open.
        def immediate(spec, rate):
            heavy.write_text(json.dumps(spec))
            early = cab_run(dest / f"boot-{rate}", "--scenario", heavy, "--mode", "strict",
                            "--usb-playback", "--usb-capture", "--usb-rate", rate, status=1)
            assert [d["reason"] for d in early["diagnostics"]] == [
                "USB capture rate differs from requested rate", "USB capture did not deliver audio",
                "USB playback did not deliver all requested packets"]
            assert early["last_dma_frames"] == 8 and early["minimum_slack_us"] > 0
            assert early["after"]["fx_live.enabled"] == 63
            assert not early["after"]["adaptive_services"]
            assert not early["after"]["usb_audio.capture.enabled"]
            assert not early["after"]["usb_audio.playback.enabled"]
            assert early["usb"]["packets"] == early["usb"]["out_packets"] == 0

        pitch = dsp_scenario("full-pitch", "minimal")
        immediate(pitch, 44100)
        pitch["usb_attach_ms"] = 1100
        heavy.write_text(json.dumps(pitch))
        r = cab_run(dest / "minimal-duplex", "--scenario", heavy, "--mode", "strict",
                    "--usb-playback", "--usb-capture", "--usb-rate", 44100, "--warmup-ms", 2200)
        assert r["last_dma_frames"] == 8 and r["minimum_slack_us"] > 0
        assert r["after"]["adaptive_services"] == 12 and not r["after"]["adaptive_warning"]
        assert r["usb"]["packets"] == r["usb"]["out_packets"] == 250
        assert r["after"]["usb_audio.capture.rate"] == r["after"]["usb_audio.playback.rate"] == 44100
        # POLYHARM formerly pushed this preset past the executable arena.
        six = dsp_scenario("full-harm", 8)
        immediate(six, 48000)
        r = cold_cab(CAB_FW, dest)
        after = r["after"]
        images = {m["image_address"]: m for m in r["module_ranges"]}
        leases = [(after["spl.buffers"], 33112), (after["spl.work"], 11264),
                  (after["spl.state"], after["spl.state_size"])]
        for slot in range(6):
            image = images[after[f"slot{slot}.image"]]
            leases.append((after[f"slot{slot}.state"], image["state_bytes_per_instance"]))
        end = 0x01c20000  # DSPPOOL in firmware/app.ld
        for address, size in sorted(leases):
            assert end <= address and address % 16 == 0 and size > 0
            end = address + size
        assert end <= 0x01c20000 + 0x3e000
        # Actual PCM failure, with the neighboring IRQ/PC observations and WAV excerpt.
        bad = dest / "bad.json"
        bad.write_text(json.dumps({"pcm": [{"start": 64, "end": 512, "max_peak": 0}]}))
        fail = run(dest / "bad", "--input", di, "--scenario", bad, status=1)
        assert any(
            "peak" in d["reason"] and d["nearby_blocks"] and (dest / "bad" / d["wav"]).is_file()
            for d in fail["diagnostics"]
        )
    print(
        "PASS: pi32v2 DMA8/16, CPU1 wet, scene CC, strict repeatability, POLYHARM PLL2 396/360, EP4 reamp, long CAB/duplex with and without SCHWARZLOCH, PCM diagnostics"
    )


if __name__ == "__main__":
    if sys.argv[1] == "--cold-cab-only":
        out = Path(sys.argv[3])
        out.mkdir(parents=True, exist_ok=True)
        cold_cab(FW, out)
    else:
        main()
