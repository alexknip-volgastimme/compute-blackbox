#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run from the compute-blackbox root. Supply the original LLP and a local FWSC with matching ELF."""
import argparse
from binascii import crc_hqx
import json
from pathlib import Path
import struct
import subprocess
import sys
import wave
import zipfile

ROOT = Path.cwd()
sys.path[:0] = [str(ROOT / "tests"), str(ROOT / "tools/compumulator")]
import cli
import symbols
from midi_compumulator import service_frame
from dma_admission_compumulator import RATE, command, status
from fixture import PRESETS, LIBRARY

p = argparse.ArgumentParser(description=__doc__)
for field in ("firmware", "llp", "out"):
    p.add_argument(field, type=Path)
p.add_argument("--case", choices=["fast", "reverse", "slow", "cold", "cab", "both", "bypass"], default="fast")
p.add_argument("--qm", type=int, choices=[1, 2], default=1)
p.add_argument("--fixed", type=int, choices=[8, 16, 32, 64, 128])
p.add_argument("--align", action="store_true", help="Match silent pre-roll for the original four slots at DMA8")
p.add_argument("--read", action="store_true", help="Request a USB report and watch independent counters on 0.8.2-dma")
a = p.parse_args()
if a.align and (a.case not in ("cold","fast","reverse","slow") or a.fixed):
    p.error("--align requires the initial four-slot MINIMAL graph")
out = a.out.resolve()
out.mkdir(parents=True, exist_ok=False)
raw = a.llp.read_bytes()
assert len(raw) == 456 and crc_hqx(raw[4:-4], 0) == int.from_bytes(raw[-4:], "little") == 0x9195
rev = ("8b3a58e5860dbe62035c1cb2f035edbfaabe0d7b" if a.qm == 1
       else "8bea53c1fe1a518bf106b027dbdcb6f4f23a59c8")
fx = []
params = {}
names = ("fet-comp", "harmonik-fuzz", "quadramaschine", "poly-pitch", "CABINET")
for slot, name in enumerate(names):
    path = out / (name + ".llfx")
    blob = subprocess.check_output(["git", "show", f"{rev}:web/modules/pedal-effects-v1/{path.name}"])
    path.write_bytes(blob)
    fx.append(path)
    if slot < 4:
        rec = raw[40+24*slot:64+24*slot]
        assert blob[12:16] == rec[:4]
        bits = int.from_bytes(rec[4:20], "little")
        params[str(slot)] = {}
        for j in range(blob[32]):
            pos, width = blob[88+24*j:90+24*j]
            params[str(slot)]["#" + str(j)] = (bits >> pos) & ((1 << width) - 1)
graph = fx[:4]
if a.case == "cab":
    graph[-1] = fx[4]
    del params["3"]
if a.case in ("both", "bypass"):
    graph.append(fx[4])
mask = (1 << len(graph)) - 1
events = []
def expect(frame, active):
    events.append(dict(frame=frame, expect={"fx_live.enabled": active, "llp_missing": 0}))
expect(128, mask)
spec = dict(modules=list(map(str, graph)), parameters=params,
            library_modules=[str(x) for x in fx if x not in graph],
            scenes=[mask, 0, 0, 0], dma=a.fixed or "minimal", dsp_limit=80,
            require_execution=[x.name for x in graph], events=events)
if a.align:
    spec["slot0_warmup_frames"] = 44544
duration = 1.4
if a.case in ("fast", "reverse", "slow"):
    duration, spacing = (6, 14500) if a.case != "slow" else (20, 108000)
    slots = list(graph)
    operations = "+c -c -p +p -p +c -c +p" if a.case == "reverse" else "-p +p -p +c -c +p +c -c"
    for i, op in enumerate(operations.split()):
        t = 5000 + i * spacing
        effect = fx[3 if op[1] == "p" else 4]
        if op[0] == "-":
            assert slots.pop() == effect
            events.append(command(t, 10, len(slots)))
        else:
            events.append(command(t, 7, len(slots), effect))
            slots.append(effect)
        expect(t+spacing-1500, (1 << len(slots))-1)
elif a.case == "bypass":
    duration = 3
    spec["mappings"] = [[21, 3, 8], [22, 4, 8]]
    for t, cc, v, enabled in [(12000,21,0,23),(44000,21,127,31),(62000,22,0,15),(95000,22,127,31)]:
        events.append(dict(frame=t, cc=cc, value=v))
        expect(t+5000, enabled)

if a.read:
    if a.case not in ("cold", "fast", "reverse"):
        p.error("--read supports cold, fast or reverse")
    start = 18000 if a.case == "cold" else 130000
    pages = [1, 35, 25, 30, 27, 28, 29, 31, 32, 33, 34, 2, 3, 4, 5, 6, 7, 8, 9, 22, 23, 24]
    for i, page in enumerate(pages):
        packet = service_frame(0x48, struct.pack("<BIH", 58, 0x21436587, page))
        events.append(dict(frame=start + i*1500, midi=packet.hex()))

    # Additional ELF watches are on the simulator side only. A .count alias
    # asks it to record changes in blocks.jsonl for verify.mjs.
    symbols.WATCH.append("dma_admission.compatible")
    load = symbols.load
    def with_counters(elf):
        image = load(elf)
        watches = image[2]
        for name in ("dma_recovery.pending", "dma_recovery.backoff", "runtime_deadline_misses"):
            watches[name + ".count"] = watches[name]
        return image
    symbols.load = with_counters

# Retain the original name, routing, packed parameters and scene bits for the unmodified graph.
if graph == fx[:4] and not a.fixed:
    prepare = cli.prepare
    def from_llp(*args, **kw):
        flash = bytearray(prepare(*args, **kw))
        bank = PRESETS - LIBRARY
        flash[bank+16:bank+460] = raw[8:-4]
        struct.pack_into("<I", flash, bank+3568, crc_hqx(flash[bank+4:bank+3568], 0))
        return flash
    cli.prepare = from_llp
with zipfile.ZipFile("docs/bench-assets/quadramaschine-v3.zip") as z:
    (out/"source.wav").write_bytes(z.read("01-DI.wav"))
subprocess.run(["ffmpeg","-v","error","-ss","0.4","-i",out/"source.wav","-t","1.4",
                "-ar","48000","-ac","1","-c:a","pcm_s16le",out/"di.wav"],check=True)
with wave.open(str(out/"di.wav")) as audio:
    data = audio.readframes(audio.getnframes())
    fmt = audio.getparams()
with wave.open(str(out/"play.wav"), "wb") as audio:
    audio.setparams(fmt)
    audio.writeframes(((data+bytes(9600))*(int(duration)+1))[:round(duration*RATE)*2])
(out/"scenario.json").write_text(json.dumps(spec, indent=2))
sys.argv = ["compumulator", "run", "--mode", "strict", "--mhz", "360",
            "--firmware", str(a.firmware.resolve()), "--scenario", str(out/"scenario.json"),
            "--input", str(out/"play.wav"), "--out", str(out/"run")]
if a.align:
    sys.argv.extend(["--warmup-ms","1450"])
rc = cli.main()
r = json.loads((out/"run/report.json").read_text())
print({key: r[key] for key in ("capture_clock_mhz", "last_dma_frames", "irq_peak_us",
      "minimum_slack_us", "late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames")})
for index, checkpoint in enumerate(e for e in r["events"] if "check" in e["event"]):
    state = checkpoint["state"]
    sequence = graph
    if a.case in ("fast", "reverse", "slow"):
        active = (["0123","01234","0123","012","0123","012","0124","012","0123"] if a.case == "reverse"
                  else ["0123","012","0123","012","0124","012","0123","01234","0123"])[index]
        sequence = [fx[int(i)] for i in active]
    for i, module in enumerate(sequence):
        assert state[f"slot{i}.crc"] == int.from_bytes(module.read_bytes()[-4:], "little")
        if state["fx_live.enabled"] & (1 << i):
            assert state[f"slot{i}.budget_frames"] and state[f"slot{i}.budget_peak"]
responses = list(map(status, r["usb"]["midi_received"]))
assert responses == [0] * sum("midi" in e for e in events), responses
print("Diagnostics", [d["reason"] for d in r["diagnostics"]])
# Preserve strict exit status including masked completions during live flash reads.
sys.exit(rc)
