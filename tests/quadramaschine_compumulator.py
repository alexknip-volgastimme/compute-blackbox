# SPDX-License-Identifier: GPL-3.0-only
"""Run the four-voice DMA8 regressions against the catalog and a matching firmware ELF."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import wave
import zipfile

from midi_compumulator import service_frame


ROOT = Path(__file__).resolve().parents[1]
MODULE = ROOT / "build/modules/pedal-effects/quadramaschine.llfx"
NEBEL = ROOT / "web/modules/pedal-effects-v1/nebelmaschine.llfx"
IDENT = 0x51554144


def request(token, frame):
    address = [(IDENT >> (7 * i)) & 127 for i in range(5)]
    return dict(frame=frame, midi=bytes([240, 125, 76, 68, 1, token, *address, 247]).hex())


def run(out, firmware, name, source, paths, params, events, replies=None, **settings):
    mask = (1 << len(paths)) - 1
    initial_mask=settings.get("scenes",[mask])[0]
    dma=settings.pop("dma",8)
    scenario = dict(modules=list(map(str, paths)), dma=dma, parameters={"0": params},
                    require_execution=[p.name for i,p in enumerate(paths) if initial_mask&(1<<i)],
                    events=[dict(frame=64, expect={"fx_live.enabled": initial_mask}), *events], **settings)
    script = out / (name + ".json")
    script.write_text(json.dumps(scenario, indent=2))
    dest = out / name
    subprocess.run([ROOT / "tools/compumulator.sh", "run", "--mode", "strict", "--mhz", "360",
                    "--firmware", firmware, "--input", source, "--scenario", script, "--out", dest], check=True)
    r = json.loads((dest / "report.json").read_text())
    assert r["last_dma_frames"] == (8 if dma=="minimal" else dma) and r["capture_clock_mhz"] == 360
    assert not (r["late_blocks"] or r["dma_gap_frames"] or r["diagnostics"])
    received = r["usb"]["midi_received"]
    if replies is not None:
        assert received == replies
        return
    rates = []
    for msg, event in zip(received, [e for e in events if "midi" in e and e["midi"].startswith("f07d")], strict=True):
        header = list(bytes.fromhex(event["midi"]))[:-1]
        header[4] = 2
        fields = [10, 18, 26, 34]
        assert msg[:11] == header and msg[-1] == 247
        assert msg[11:-1:2] == [n + params.get("SYNC", 0) for n in fields]
        rates.append(msg[12:-1:2])
    return rates


def live_chain(out, firmware, source):
    compressor = ROOT / "web/modules/pedal-effects-v1/computressor.llfx"
    params = {"ALGO": 1}
    for i, (vol, pitch, delay) in enumerate(zip([57, 56, 44, 49], [31, 24, 24, 24], [157, 81, 136, 0])):
        base = 6 + 8*i
        params.update({f"#{base}": vol, f"#{base+1}": pitch, f"#{base+4}": delay})
    events, replies, transitions = [], [], []
    for frame in (3000, 35000):
        for offset, op, slot, payload in [(0, 10, 1, b""), (10000, 7, 0, struct.pack("<IIBB", 0x43505253, 1, 1, 0))]:
            at = frame + offset
            header = [op, at % 251, 2, 3, 4, slot, 0]
            events.append(dict(frame=at, midi=service_frame(0x48, [*header, *payload]).hex()))
            replies.append(list(service_frame(0x49, [*header, 0])))
            events.append(dict(frame=at+3000, expect={"fx_live.enabled": 1 if op == 10 else 3}))
            if op == 7:
                # The driver repeats silent TX banks during the catalog read.
                transitions.append(dict(start=at, end=at+480, allow=["masked"]))
    run(out, firmware, "live-compressor", source, [MODULE, compressor], params, events,
        replies=replies, transitions=transitions)


def stress_sweep(out, firmware, source, module):
    """Compare native packages on the same DI and hardware clock."""
    drives=(0,100) if module.read_bytes()[32]>38 else (0,)
    for dma in (8,16,32,64,128):
        for algo in (0,1):
            params={"ALGO":algo,"MODE":1-algo}
            for i,delay in enumerate((0,100,150,225)):
                base=6+8*i
                params.update({f"#{base}":47, f"#{base+1}":30+4*i, f"#{base+2}":16+i,
                               f"#{base+3}":50+i, f"#{base+4}":delay, f"#{base+6}":95})
            for drive in drives:
                if len(drives)>1:
                    params["DRIVE"]=drive
                run(out, firmware, f"stress-{algo}-{dma}-{drive}", source, [module], params, [],
                    replies=[], dma=dma)


def library_replacements(out, firmware, source):
    library=ROOT / "web/modules/pedal-effects-v1"
    compressor, stretch, formant, octave=[library/name for name in
        ("computressor.llfx","STRECKWERK.llfx","sc-02maschine.llfx","poly-octave.llfx")]
    events, replies, transitions=[], [], []
    for frame, effect in [(2000,MODULE),(12000,octave),(22000,MODULE)]:
        header=[7,frame//100,2,3,4,0,0]
        ident=struct.unpack_from("<I",effect.read_bytes(),12)[0]
        events.append(dict(frame=frame,midi=service_frame(0x48,[*header,*struct.pack("<IIBB",ident,1,1,0)]).hex()))
        replies.append(list(service_frame(0x49,[*header,0])))
        transitions.append(dict(start=frame,end=frame+1800,allow=["masked"]))
    for dma in (8,"minimal"):
        run(out, firmware, f"replace-{dma}", source, [compressor,stretch,formant], {}, events,
            replies=replies, scenes=[5]*4, dma=dma, transitions=transitions,
            library_modules=[str(octave),str(MODULE)])


def impulse(out, firmware):
    # The left channel provides the direct reference for ADC/DAC transport.
    pcm = bytearray(60000 * 4)
    struct.pack_into("<hh", pcm, 8192 * 4, 16384, 16384)
    wav = out / "impulse.wav"
    with wave.open(str(wav), "wb") as w:
        w.setparams((2, 2, 48000, 0, "NONE", ""))
        w.writeframes(pcm)
    params = {"DRY": 0}
    for i, t in enumerate([0, 125, 175, 225]):
        base = 6 + 8 * i
        params.update({f"#{base}": 51, f"#{base+1}": 24, f"#{base+3}": 50,
                       f"#{base+4}": t, f"#{base+6}": 0, f"#{base+7}": 14 if i else 0})
    run(out, firmware, "impulse", wav, [MODULE], params, [])
    with wave.open(str(out / "impulse/output.wav"), "rb") as w:
        width = w.getsampwidth()
        data = w.readframes(w.getnframes())
    samples = [int.from_bytes(data[i:i+width], "little", signed=True) for i in range(0, len(data), width)]
    left, right = samples[::2], samples[1::2]
    first = max(range(len(left)), key=lambda n: abs(left[n]))
    for distance in (12000, 24000, 48000):
        expected = first + distance
        peak = max(range(expected-120, expected+121), key=lambda n: abs(right[n]))
        assert right[peak] and peak == expected, (distance, peak - first)
    print("PASS packaged PI32 impulse peaks at 12000, 24000 and 48000 frames")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--input", type=Path, help="48 kHz DI, at least 3 s")
    parser.add_argument("--sweep", type=Path, metavar="MODULE", help="run only the four-voice DMA and DRIVE sweep")
    args = parser.parse_args()
    out, firmware = args.out.resolve(), args.firmware.resolve()
    out.mkdir(parents=True, exist_ok=True)
    source = args.input
    if source is None:
        source = out / "01-DI.wav"
        with zipfile.ZipFile(ROOT / "docs/bench-assets/quadramaschine-v3.zip") as archive:
            source.write_bytes(archive.read(source.name))
    if args.sweep:
        stress_sweep(out, firmware, source, args.sweep.resolve())
        return
    p = {"ALGO": 1, "DRY": 0}
    for i, (pitch, delay) in enumerate(zip([31, 36, 43, 48], [100, 135, 200, 175])):
        base = 6 + 8*i
        p.update({f"#{base}":51, f"#{base+1}":pitch, f"#{base+3}":50+5*i,
                  f"#{base+4}":delay, f"#{base+6}":95})
    mixed = [48, 24, 12, 24]
    for name, paths in [("mixed", [MODULE]), ("chain", [MODULE, NEBEL])]:
        assert run(out, firmware, name, source, paths, p, [request(1,1024)]) == [mixed]
    low = {**p, **{f"#{10+8*i}":225 for i in range(4)}}
    assert run(out, firmware, "12k-chain", source, [MODULE,NEBEL], low, [request(1,1024)]) == [[12]*4]
    events = [request(1, 1024)]
    for i, value in enumerate([99, 127, 30, 71]):
        frame = (51000, 73000, 99000, 130000)[i]
        events.extend([dict(frame=frame, cc=21, value=value), request(i+2,frame+1024)])
    changes = run(out, firmware, "time", source, [MODULE], p, events, mappings=[[21,0,76,"stable"]])
    assert changes == [[r, *mixed[1:]] for r in [48,24,12,48,24]]
    p.update({"SYNC":1, "#11":8, "#19":11, "#27":14, "#35":9})
    frame, events = 1800, [request(1,1024)]
    for spacing in [1500, 750]:  # 24 MIDI clocks per beat, 80 then 160 BPM.
        for _ in range(27):
            events.append(dict(frame=frame, midi="f8"))
            frame += spacing
        events.append(request(spacing//100, frame-300))
    changes = run(out, firmware, "bpm", source, [MODULE], p, events, midi_bpm=True)
    assert changes == [[48,24,12,24], [24,12,76,12], [48,24,12,24]]
    impulse(out, firmware)
    live_chain(out, firmware, source)
    library_replacements(out, firmware, source)


if __name__ == "__main__":
    main()
