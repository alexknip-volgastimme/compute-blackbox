"""PI32 regression for sustained playback, exact-graph reuse and emergency recovery."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import struct
import subprocess
import wave

from dma_admission_compumulator import MODULES, ROOT, RATE, command, fixture, status
from dma_bypass_compumulator import editor
from dma_recovery_matrix import PARAMS


def check_sustained_restart(firmware, folder, report):
    """Distinguish the overloaded DMA8 IRQs, silent restart and live DMA16."""
    meta = json.loads(firmware.with_name("manifest.json").read_bytes())
    profile, = (p["profile"] for p in meta["packages"] if p["file"] == firmware.name)
    assert profile in ("Legacy", "Modern")
    with (folder / "blocks.jsonl").open() as log:
        blocks = list(map(json.loads, log))
    split = next(i for i, block in enumerate(blocks) if block["frames"] == 16)
    old, new = blocks[:split], blocks[split:]
    stop, resume = old[-1]["end"], new[0]["end"] - 16
    assert 5000 < stop < resume < 30000
    assert report["last_dma_frames"] == 16
    assert resume - stop == report["dma_gap_frames"]
    assert all(b["frames"] == 8 and b["end"] == 8 * (i+1) for i, b in enumerate(old))
    assert all(b["amp"] for b in old[:-1]) and not old[-1]["amp"]
    assert not any(b["masked"] for b in old)
    assert all(not b["late"] and not b["overwritten"] and not b["counter_changes"].get("dma6.faults")
               for b in old if b["end"] <= 5000)
    assert report["late_blocks"] == old[-1]["late"] > 0
    assert report["overwritten_blocks"] == old[-1]["overwritten"] > 0

    # Legacy polls three completions and aligns a fourth edge before
    # attaching the handler. No live IRQ may be hidden by that accounting.
    detached = 4 if profile == "Legacy" else 0
    masked = max(0, detached - 1)
    assert report["masked_blocks"] == masked
    assert all(not b["irq_pc_sample"] for b in new[:detached+1])
    assert new[detached+1]["irq_pc_sample"]
    # The amp flag samples PA9, not the Master ramp. Legacy takes one
    # StartPair for foreground DSP, then clears silent_banks. Both profiles
    # must write two silent banks and drain one transfer before starting
    # the 10 ms PA9 timer. Foreground checks it as transfers progress.
    blocks_ms = RATE // 1000 // 16
    validated = detached + int(profile == "Legacy") + 2 + 1
    first_enable = validated + 10 * blocks_ms
    amp_on = next(i for i, b in enumerate(new) if b["amp"])
    # Modern reopens I2S. compute.c timestamps store_audio_restarted on
    # return to foreground, after wait_silent, then polls the PA9 timer.
    # Allow up to 2 ms total scheduling jitter. Keep the 44 ms PCM guard.
    poll_budget = blocks_ms if profile == "Legacy" else 2 * blocks_ms
    assert first_enable <= amp_on <= first_enable + poll_budget, (profile, amp_on)
    assert new[-1]["end"] >= report["frames"] >= 7 * RATE
    for i, block in enumerate(new):
        assert block["frames"] == 16 and block["end"] == resume + 16 * (i+1)
        assert block["amp"] == (i >= amp_on)
        assert block["masked"] == min(i, masked)
        assert block["late"] == old[-1]["late"]
        assert block["overwritten"] == old[-1]["overwritten"]
        assert not any(k.endswith(".faults") for k in block["counter_changes"])
    before, after = report["before"], report["after"]
    assert after["dma5.starts"] == before["dma5.starts"] + 1
    assert after["dma5.transfers"] - before["dma5.transfers"] == len(new) - detached - 1
    for key in ("start_failures", "bad_address", "active_reject", "expired", "reclaimed"):
        assert after["dma5." + key] == before["dma5." + key], key
    with wave.open(str(folder / "output.wav")) as audio:
        assert audio.getframerate() == RATE
        # The model places the first completed bank one *new* period
        # after resume. Its first edge can use the earlier ALNK stride.
        # Thus resume is not the generator start timestamp. Bound silence
        # from the stopped stream and from the observed PA9 edge.
        audio.setpos(stop)
        guarded = max(stop + 44 * RATE // 1000, resume + 16 * (amp_on + 20 * blocks_ms))
        assert not any(audio.readframes(guarded - stop))
        audio.setpos(resume + 16 * amp_on)
        assert any(audio.readframes(RATE))
        audio.setpos(audio.getnframes() - RATE)
        assert any(audio.readframes(RATE))

    faults = {"dma6.faults increased", "late DMA block", "overwritten pending DMA block"}
    edges = {"unexpected hardware MUTE": stop - 8, "DMA stopped during audio": stop}
    if masked:
        edges["masked DMA completions"] = resume + 16
    assert {d["reason"] for d in report["diagnostics"]} == faults | edges.keys()
    for d in report["diagnostics"]:
        if d["reason"] in faults:
            assert 5000 <= d["frame"] < stop, d["reason"]
        else:
            assert d["frame"] == edges[d["reason"]], d["reason"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("firmware", "di", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument(
        "--case",
        choices=(
            "live",
            "duplex",
            "topology",
            "transient",
            "sustained",
            "latency",
            "editor",
            "soak",
            "frozen",
        ),
    )
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with wave.open(str(args.di), "rb") as src:
        assert src.getframerate() == RATE
        params = src.getparams()
        di = src.readframes(src.getnframes())

    def wav(name, count, tail=0):
        width = params.sampwidth * params.nchannels
        data = (di * (1 + count * width // len(di)))[: count * width] + bytes(
            tail * width
        )
        with wave.open(str(out / (name + ".wav")), "wb") as w:
            w.setparams(params)
            w.writeframes(data)

    wav("playing", RATE * 5, RATE)
    wav("short", 24000)
    wav("stress", RATE * 7)

    def run(name, spec, signal="playing", duplex=False):
        file = out / (name + ".json")
        file.write_text(json.dumps(spec))
        cmd = [
            ROOT / "tools/compumulator.sh",
            "run",
            "--mode",
            "strict",
            "--firmware",
            args.firmware,
            "--input",
            out / (signal + ".wav"),
            "--scenario",
            file,
            "--out",
            out / name,
        ]
        if duplex:
            cmd += ["--usb-capture", "--usb-playback", "--warmup-ms", "3200"]
        assert not (out / name).exists(), f"Use a fresh output directory for {name}"
        with file.with_suffix(".log").open("w") as log:
            status = subprocess.run(
                cmd, stdout=log, stderr=subprocess.STDOUT
            ).returncode
        r = json.loads((out / name / "report.json").read_bytes())
        assert not r["failure"], (name, r["failure"])
        allowed = set()
        if name in (
            "minimal-revision",
            "apply-latency",
            "topology",
            "transient",
            "sustained",
            "frozen-switch",
        ):
            allowed.update(("DMA stopped during audio", "unexpected hardware MUTE"))
        if name in ("transient", "sustained", "topology"):
            allowed.update(
                (
                    "dma6.faults increased",
                    "late DMA block",
                    "overwritten pending DMA block",
                )
            )
        diagnostics = {d["reason"] for d in r["diagnostics"]}
        if name == "sustained":
            assert status == 1
            check_sustained_restart(args.firmware, out / name, r)
        else:
            assert diagnostics <= allowed and (not status or diagnostics), (
                name,
                status,
                diagnostics,
            )
        for event in r["events"]:
            for key, expected in event["event"].get("check", {}).items():
                assert event["state"][key] == expected, (
                    name,
                    event["frame"],
                    key,
                    event["state"][key],
                    expected,
                )
        return r

    def preset(chain, dma):
        return dict(
            dma=dma,
            dsp_limit=80,
            modules=[str(MODULES / (fx + ".llfx")) for fx in chain],
            parameters={str(i): PARAMS[fx] for i, fx in enumerate(chain)},
        )

    def live(usb):
        chain = list(PARAMS)
        s = preset(chain, 32 if usb else "minimal")
        if usb:
            s["usb_attach_ms"] = 2200
        s.update(
            scenes=[7, 5, 7, 5],
            mappings=[
                [21, 1, 8],
                [22, 2, 10, "stable"],
                [23, 2, 67, "stable"],
                [24, 2, 69, "stable"],
            ],
        )
        events = []
        for i in range(200):
            t = 4096 + i * 1024
            on = i % 2
            events += [
                dict(frame=t, cc=21, value=127 * on),
                dict(frame=t + 500, expect={"fx_live.enabled": 5 + 2 * on}),
                dict(frame=t + 700, cc=22, value=16 + i % 20),
            ]
        for t, cc, v in [
            (210000, 23, 127),
            (215000, 24, 127),
            (242000, 23, 0),
            (255000, 24, 0),
        ]:
            events.append(dict(frame=t, cc=cc, value=v))
        events += [
            dict(frame=226000, scene=1),
            dict(frame=227000, expect={"llp_edit.scene": 1, "fx_live.enabled": 5}),
            dict(frame=236000, scene=2),
            dict(frame=237000, expect={"llp_edit.scene": 2, "fx_live.enabled": 7}),
        ]
        s["events"] = events
        r = run("duplex" if usb else "live", s, duplex=usb)
        assert (
            not r["after"]["dma_admission.attempts"] and not r["after"]["llp_missing"]
        )
        for slot in range(3):
            for field in ("state", "image", "crc"):
                key = f"slot{slot}.{field}"
                assert r["before"][key] == r["after"][key], key
        with wave.open(
            str(out / ("duplex" if usb else "live") / "output.wav"), "rb"
        ) as audio:
            audio.setpos(RATE * 5)
            assert audio.getsampwidth() == 3 and any(
                audio.readframes(2048)
            ), "lost sounding tail"
        if usb:
            assert (
                r["usb"]["packets"]
                and r["usb"]["out_packets"]
                and r["last_dma_frames"] == 32
            )
        assert not r["diagnostics"], r["diagnostics"]

    def stress(permanent):
        s = dict(
            dma="minimal",
            dsp_limit=80,
            modules=[str(stressor)],
            mappings=[[21, 0, 0]],
            events=[
                dict(frame=5000, cc=21, value=127),
                dict(frame=30000, expect={"active_mode": 5, "dma_recovery.pending": 1}),
            ],
        )
        if not permanent:
            s["events"] += [
                dict(frame=32000, cc=21, value=0),
                dict(
                    frame=RATE * 6, expect={"active_mode": 6, "dma_recovery.pending": 0}
                ),
            ]
        else:
            s["events"].append(dict(frame=RATE * 6, expect={"active_mode": 5}))
        r = run("sustained" if permanent else "transient", s, "stress")
        assert r["after"]["dma5.faults"] == r["before"]["dma5.faults"]
        assert r["after"]["dma6.faults"] > r["before"]["dma6.faults"]
        assert not r["after"]["dma_admission.attempts"]

    def topology():
        # Force DMA16 with real PI32 work, release it, then edit before
        # recovery. The inherited floor used to leave only DMA128 qualified.
        peak = fixture(out, "PEAK", 4, "0x444d419a")
        spec = dict(
            dma="minimal", dsp_limit=80, modules=[str(stressor)],
            library_modules=[str(peak)], mappings=[[21, 0, 0]],
            events=[
                dict(frame=5000, cc=21, value=127),
                dict(frame=32000, cc=21, value=0),
                dict(frame=39000, expect={"active_mode": 5}),
                command(42000, 7, 1, peak),
                dict(frame=72000, expect={"fx_live.enabled": 3, "active_mode": 6}),
                dict(frame=300000, expect={"fx_live.enabled": 3, "active_mode": 6}),
            ],
        )
        r = run("topology", spec, "stress")
        assert list(map(status, r["usb"]["midi_received"])) == [0]
        assert r["after"]["dma_admission.attempts"] == 1
        assert r["after"]["dma_admission.selected"] == 8
        assert not r["after"]["dma_recovery.pending"]
        assert r["late_blocks"] and r["after"]["dma6.faults"] > r["before"]["dma6.faults"]
        previous = None
        with (out / "topology/blocks.jsonl").open() as blocks:
            for block in map(json.loads, blocks):
                if block["end"] > 39000:
                    assert block["late"] == previous["late"]
                    assert block["overwritten"] == previous["overwritten"]
                    assert not any(k.endswith(".faults") for k in block["counter_changes"])
                if block["end"] > 72000:
                    assert block["amp"] and block["frames"] == 8
                    assert block["end"] == previous["end"] + 8
                previous = block
        with wave.open(str(out / "topology/output.wav"), "rb") as audio:
            audio.setpos(72000)
            assert any(audio.readframes(RATE))

    def payload(msg):
        return sum(x << (7 * i) for i, x in enumerate(msg[1:-1])).to_bytes(
            256, "little"
        )

    def switches():
        s = preset(list(PARAMS), 32)

        def transact(frame, revision, mode):
            return editor(frame, 38, 12, struct.pack("<IBB", revision, mode, 80))

        ev = [editor(1000, 35, 0)]
        a = run("fixed-revision", dict(s, events=ev), "short")
        fixed = int.from_bytes(payload(a["usb"]["midi_received"][0])[14:18], "little")
        ev += [transact(2500, fixed, 0), editor(7000, 35, 0)]
        b = run("minimal-revision", dict(s, events=ev), "short")
        m = payload(b["usb"]["midi_received"][-1])
        minimal = int.from_bytes(m[14:18], "little")
        assert m[14 + 19] == 0 and m[14 + 25] in (8, 16, 32, 64, 128)
        ev = []
        for i in range(12):
            t = 3000 + i * 10000
            ev.extend(
                [
                    transact(t, minimal if i % 2 else fixed, 3 if i % 2 else 0),
                    editor(t + 6000, 35, 0),
                ]
            )
        r = run("apply-latency", dict(s, events=ev))
        replies = list(map(payload, r["usb"]["midi_received"]))
        assert len(replies) == 24 and all(m[13] == 0 for m in replies)
        for i, m in enumerate(replies[1::2]):
            assert m[14 + 19] == (3 if i % 2 else 0) and m[14 + 25] == (
                32 if i % 2 else b["last_dma_frames"]
            )

    def editor_writes():
        s = preset(list(PARAMS), "minimal")

        def write(t, rev, action, data):
            return editor(t, 38, action, struct.pack("<I", rev) + data)

        def density(t, rev, v):
            return write(t, rev, 1, struct.pack("<BBH", 2, 1, v))

        def state(t):
            return editor(t, 35, 0)

        def capture(name, ev):
            r = run(name, dict(s, events=ev), "short" if len(ev) < 4 else "playing")
            assert not r["diagnostics"] and not r["after"]["dma_admission.attempts"]
            replies = [payload(msg) for msg in r["usb"]["midi_received"]]
            assert len(replies) == len(ev), (len(replies), len(ev))
            return replies

        def revision(reply):
            assert reply[13] == 0 and reply[6] == 35
            return int.from_bytes(reply[14:18], "little")

        initial = revision(capture("editor-state", [state(1000)])[0])

        def changed(name, event):
            ack, current = capture(name, [event, state(4000)])
            assert ack[13] == 0
            return revision(current)

        modified = changed("editor-value", density(1000, initial, 9))
        bypassed = changed("editor-disable", write(1000, initial, 2, bytes([1, 0])))
        events = []
        for i in range(64):
            t = 1500 + i * 3500
            events.extend(
                [
                    density(t, modified if i % 2 else initial, 8 if i % 2 else 9),
                    state(t + 1500),
                ]
            )
        events += [
            density(226000, modified, 9),
            write(228000, initial, 2, bytes([1, 0])),
            state(230000),
            write(233000, bypassed, 2, bytes([1, 1])),
            state(235000),
        ]
        replies = capture("editor-live", events)
        for i, current in enumerate(replies[1:128:2]):
            assert replies[i * 2][13] == 0
            assert revision(current) == (initial if i % 2 else modified)
        assert replies[128][13] == 5  # Stale revision
        assert replies[129][13] == 0 and replies[131][13] == 0
        assert revision(replies[130]) == bypassed and replies[130][40] == 5
        assert revision(replies[132]) == initial and replies[132][40] == 7
        assert replies[132][39] == 8

    def frozen():
        # Remove dry entirely. After input stops the only possible output
        # on either side of the DMA change is NEBEL's retained granular history.
        wav("tail-input", RATE * 2, RATE * 2)
        s = preset(["nebelmaschine"], 16)
        s["parameters"]["0"] = {**PARAMS["nebelmaschine"], "DRY": 0, "WET": 61}
        s["mappings"] = [[21, 0, 67, "stable"]]
        freeze = dict(frame=RATE, cc=21, value=127)
        before = run(
            "frozen-revision",
            dict(s, events=[freeze, editor(60000, 35, 0)]),
            "tail-input",
        )
        revision = int.from_bytes(
            payload(before["usb"]["midi_received"][0])[14:18], "little"
        )
        change = editor(115200, 38, 12, struct.pack("<IBB", revision, 4, 80))
        result = run(
            "frozen-switch",
            dict(s, events=[freeze, change, editor(125000, 35, 0)]),
            "tail-input",
        )
        ack, state = map(payload, result["usb"]["midi_received"])
        assert ack[13] == state[13] == 0 and state[39] == 64
        assert not result["late_blocks"] and not result["overwritten_blocks"]
        assert result["before"]["slot0.state"] == result["after"]["slot0.state"]
        with wave.open(str(out / "frozen-switch/output.wav"), "rb") as audio:
            for frame in (RATE * 2 + 4096, RATE * 3):
                audio.setpos(frame)
                pcm = audio.readframes(4096)
                assert (
                    max(
                        abs(int.from_bytes(pcm[i : i + 3], "little", signed=True))
                        for i in range(0, len(pcm), 3)
                    )
                    > 1024
                )

    def soak():
        wav("long", RATE * 60)
        s = preset(list(PARAMS), "minimal")
        s.update(
            scenes=[7, 5, 7, 5],
            events=[
                dict(frame=RATE * 5, scene=1),
                dict(frame=RATE * 6, scene=0),
                dict(frame=RATE * 58, expect={"fx_live.enabled": 7, "llp_missing": 0}),
            ],
        )
        r = run("soak", s, "long")
        assert not r["diagnostics"] and not r["dma_gap_frames"]
        assert (
            not r["after"]["dma_admission.attempts"]
            and not r["after"]["dma_recovery.pending"]
        )
        assert r["before"]["active_mode"] == r["after"]["active_mode"]

    manifest = out / "stress.json"
    manifest.write_text(
        json.dumps(
            dict(
                id="0x444d4199",
                version=1,
                name="PRESSURE",
                state_bytes=4,
                latency_frames=0,
                parameters=[dict(name="Stress", min=0, max=1, default=0, step=1)],
            )
        )
    )
    stressor = manifest.with_suffix(".llfx")
    subprocess.run(
        [
            "python3",
            ROOT / "sdk/llfx/build.py",
            manifest,
            ROOT / "tests/fixtures/dma-admission/live-pressure.c",
            stressor,
        ],
        check=True,
    )
    jobs = {
        "topology": topology,
        "live": lambda: live(False),
        "duplex": lambda: live(True),
        "transient": lambda: stress(False),
        "sustained": lambda: stress(True),
        "latency": switches,
        "editor": editor_writes,
        "soak": soak,
        "frozen": frozen,
    }
    with ThreadPoolExecutor(4) as pool:
        running = {
            name: pool.submit(case)
            for name, case in jobs.items()
            if not args.case or args.case == name
        }
        for name, job in running.items():
            job.result()
            print("PASS", name, flush=True)


if __name__ == "__main__":
    main()
