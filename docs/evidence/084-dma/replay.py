#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the supplied LLP2/LLP4 pair through the production LIB5 reader and PI32."""
import argparse
from binascii import crc_hqx
import hashlib
import json
from pathlib import Path
import struct
import sys
import wave

ROOT = Path.cwd()
sys.path[:0] = [str(ROOT / "tests"), str(ROOT / "tools/compumulator")]
import cli
import symbols
from fixture import PRESETS, LIBRARY, PROFILES, prepare
from midi_compumulator import service_frame

p = argparse.ArgumentParser(description=__doc__)
for name in ("firmware", "quad", "problematik", "out"):
    p.add_argument(name, type=Path)
p.add_argument("--order", default="pq", help="q=QUAD, p=PROBLEMATIK, e=empty, l=gate, r=reverse delay")
p.add_argument("--fixed", type=int, choices=PROFILES)
p.add_argument("--initial", type=int, choices=PROFILES)
p.add_argument("--mhz", type=int, choices=[360, 396], default=360)
p.add_argument("--spacing", type=int, default=24000)
p.add_argument("--first", type=int, default=6000)
p.add_argument("--tail", type=int, default=24000)
p.add_argument("--signal", choices=["silence", "di", "attack"], default="di")
p.add_argument("--usb", action="store_true")
p.add_argument("--align", type=int, default=0, help="Match silent slot 0 frames")
p.add_argument("--read", action="store_true")
p.add_argument("--history", action="store_true")
p.add_argument("--scenes", action="store_true")
a = p.parse_args()
out = a.out.resolve()
out.mkdir(parents=True, exist_ok=False)
library = ROOT / "web/modules"
catalog = {m["id"]: m for m in json.loads((library / "catalog.json").read_bytes())["modules"]}
graphs, bodies = {}, {}
for name, path in zip("qp", [a.quad, a.problematik]):
    raw = path.read_bytes()
    assert (raw[:4], len(raw)) in ((b"LLP2", 456), (b"LLP4", 712))
    assert struct.unpack_from("<I", raw, 4)[0] == len(raw)
    assert crc_hqx(raw[4:-4], 0) == int.from_bytes(raw[-4:], "little")
    bodies[name] = bytearray(raw[8:-4]).ljust(700, b"\0")
    graph = []
    for i in range(16):
        mid = struct.unpack_from("<I", raw, 40 + 24 * i)[0]
        if not mid:
            continue
        assert i == len(graph)
        entry = catalog[mid]
        image = library / entry["file"]
        assert hashlib.sha256(image.read_bytes()).hexdigest() == entry["sha256"]
        graph.append(image)
    graphs[name] = graph
for name, slots in (("l", 1), ("e", 0)):
    bodies[name] = bodies["q"].copy()
    bodies[name][32 + 24 * slots : 416] = bytes(384 - 24 * slots)
    bodies[name][416] = slots
    graphs[name] = graphs["q"][:slots]
if "r" in a.order:
    # Begin with a real spill-capable LLFX. Bypass it in scene B,
    # then switch twice before its tail can time out.
    assert a.order == "rpq" and a.first > 4800
    effect = 0x52455644
    reverse = catalog[effect]
    image = library / reverse["file"]
    assert hashlib.sha256(image.read_bytes()).hexdigest() == reverse["sha256"]
    bodies["r"] = bodies["l"].copy()
    struct.pack_into("<I8H4B", bodies["r"], 32, effect, 400, 60, 52, 61, 1, 0, 0, 0, 6, 0, 0, 0)
    graphs["r"] = [image]
    symbols.WATCH.append("sync_tails.ringing")
keys = [a.order[0], *"qple"]


def make_bank(*args, **kw):
    flash = bytearray(prepare(*args, **kw))
    bank = bytearray(20 + 8 * 700)
    struct.pack_into("<4I", bank, 0, 0x1345842, 2, (1 << len(keys)) - 1, 0)
    for i, k in enumerate(keys):
        data = bodies[k].copy()
        fixed = (a.initial if not i else None) or a.fixed
        if fixed:
            data[426] = (data[426] & 248) | (PROFILES.index(fixed) + 1)
        if a.mhz == 396:
            data[434] = (data[434] & 63) | 128
        bank[16 + i * 700 : 16 + (i + 1) * 700] = data
    struct.pack_into("<I", bank, len(bank) - 4, crc_hqx(bank[4:-4], 0))
    offset = PRESETS - LIBRARY
    flash[offset : offset + 4096] = bank[:3572] + bytes([255]) * 524
    flash[0x9B000 - LIBRARY : 0x9B000 - LIBRARY + 4096] = bank[3572:].ljust(4096, b"\xff")
    return flash


cli.prepare = make_bank
symbols.WATCH.extend(
    "preset_epoch recall_diagnostic.stage recall_diagnostic.status recall_diagnostic.recovery dma_event.serial dma_event.key dma_event.chosen dma_admission.compatible dma_recovery.peak".split()
)
events = []


def expect(frame, slot):
    key = keys[slot]
    events.append(
        dict(
            frame=frame,
            expect={"llp_active": slot, "llp_missing": 0, "fx_live.enabled": bodies[key][416]},
        )
    )


expect(128, 0)
t = a.first
if a.order == "rpq":
    events.append(dict(frame=t - 3400, scene=1))
    events.append(dict(frame=t - 256, expect={"llp_edit.scene": 1, "fx_live.enabled": 0}))
for key in a.order[1:]:
    slot = 1 + "qple".index(key)
    events.append(dict(frame=t, preset=slot))
    expect(t + a.spacing - 256, slot)
    t += a.spacing
if a.scenes:
    for s in [1, 2, 3, 0]:
        events.append(dict(frame=t, scene=s))
        events.append(
            dict(
                frame=t + 3800,
                expect={"llp_edit.scene": s, "fx_live.enabled": bodies[a.order[-1]][416 + 2 * s]},
            )
        )
        t += 4800
if a.read or a.history:
    for page in (
        [1, 35]
        + (list(range(36, 44)) if a.history else [])
        + [25, 30, 27, 28, 29, 31, 32, 33, 34, 2, 3, 4, 5, 6, 7, 8, 9, 22, 23, 24]
    ):
        packet = service_frame(0x48, struct.pack("<BIH", 58, 0x21436587, page))
        events.append(dict(frame=t, midi=packet.hex()))
        t += 1500
frames = t + a.tail
with wave.open("docs/bench-assets/pulses-48k.wav") as src:
    fmt = src.getparams()
    data = src.readframes(src.getnframes())
if a.signal == "di":
    import subprocess
    import zipfile

    with zipfile.ZipFile("docs/bench-assets/quadramaschine-v3.zip") as z:
        data = subprocess.check_output(
            [
                "ffmpeg",
                "-v",
                "error",
                "-i",
                "pipe:0",
                "-ss",
                "0.4",
                "-t",
                "1.4",
                "-ar",
                "48000",
                "-ac",
                "1",
                "-f",
                "s16le",
                "pipe:1",
            ],
            input=z.read("01-DI.wav"),
        )
    fmt = fmt._replace(nchannels=1, sampwidth=2)
if a.signal == "silence":
    data = bytes(len(data))
with wave.open(str(out / "input.wav"), "wb") as w:
    w.setparams(fmt)
    n = frames * fmt.nchannels * fmt.sampwidth
    w.writeframes((data * (1 + n // len(data)))[:n])
graph = graphs[a.order[0]]
spec = dict(
    modules=list(map(str, graph)),
    library_modules=[str(x) for k in "qp" for x in graphs[k] if x not in graph],
    dma=a.initial or a.fixed or "minimal",
    dsp_limit=80,
    events=events,
)
if a.align:
    spec["slot0_warmup_frames"] = a.align
if a.usb:
    spec["usb_attach_ms"] = 2200
(out / "scenario.json").write_text(json.dumps(spec, indent=2))
sys.argv = [
    "compumulator",
    "run",
    "--mode",
    "strict",
    "--firmware",
    str(a.firmware.resolve()),
    "--mhz",
    str(a.mhz),
    "--scenario",
    str(out / "scenario.json"),
    "--input",
    str(out / "input.wav"),
    "--out",
    str(out / "run"),
    "--warmup-ms",
    "3200" if a.usb else "1800",
]
if a.usb:
    sys.argv += ["--usb-capture", "--usb-playback"]
rc = cli.main()
r = json.loads((out / "run/report.json").read_bytes())
for e in r["events"]:
    check = e["event"].get("check", {})
    for k, value in check.items():
        assert e["state"][k] == value, (e["frame"], k, value, e["state"][k])
    if "llp_active" not in check:
        continue
    state = e["state"]
    assert state["llp_active"] == e["event"]["check"]["llp_active"] and not state["llp_missing"]
    for i, image in enumerate(graphs[keys[state["llp_active"]]]):
        assert state[f"slot{i}.crc"] == int.from_bytes(image.read_bytes()[-4:], "little")
        assert state[f"slot{i}.budget_frames"] and state[f"slot{i}.budget_peak"]
if a.order == "rpq":
    masks = [e["state"]["sync_tails.ringing"] for e in r["events"] if "check" in e["event"]]
    print("Ringing before bypass, before P, before Q and after Q:", masks)
    assert not masks[0] and masks[1] and masks[2]
assert not r["failure"] and r["after"]["preset_epoch"] - r["before"]["preset_epoch"] == len(a.order) - 1
print(
    {
        k: r[k]
        for k in (
            "last_dma_frames",
            "irq_peak_us",
            "minimum_slack_us",
            "late_blocks",
            "overwritten_blocks",
            "masked_blocks",
            "dma_gap_frames",
        )
    }
)
sys.exit(rc)
