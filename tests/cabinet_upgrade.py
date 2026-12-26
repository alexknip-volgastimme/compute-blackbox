# SPDX-License-Identifier: GPL-3.0-only
"""Install CABINET v5 over a running v4 Vox Rear preset via USB."""
import argparse
import json
from math import sin, tau
from pathlib import Path
import struct
import subprocess
import wave

from dma_admission_compumulator import MODULES, ROOT, RATE, status
from midi_compumulator import service_frame


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    old = ROOT / "archive/llfx/cabinet/CABINET-OLD.llfx"
    new = MODULES / "CABINET.llfx"
    data = new.read_bytes()
    assert struct.unpack_from("<II", old.read_bytes(), 12) == (0x4341424e, 4)
    assert struct.unpack_from("<II", data, 12) == (0x4341424e, 5)
    events = []

    def send(op, offset, payload=b""):
        msg = [op, 1, 3, 7, 9, offset&255, offset>>8, *payload]
        frame = 3000 + 528*len(events)
        events.append(dict(frame=frame, midi=service_frame(0x48, msg).hex()))
        return frame

    send(1, len(data), bytes([0, 0]))
    for offset in range(0, len(data), 128):
        send(2, offset, data[offset:offset+128])
    frame = send(4, len(data))
    source = args.out / "input.wav"
    with wave.open(str(source), "wb") as stream:
        stream.setparams((1, 2, RATE, 0, "NONE", ""))
        pcm = [round(3600*sin(tau*110*i/RATE)) for i in range(frame+9600)]
        stream.writeframes(struct.pack(f"<{len(pcm)}h", *pcm))
    spec = args.out / "upgrade.json"
    spec.write_text(json.dumps(dict(dma=8, modules=[str(old)], overclock="off",
        parameters={"0":{"CAB":3, "MIC":6, "ROOM":35, "SHIFT":54}}, events=events,
        pcm=[dict(start=frame+5000, end=frame+9000, min_rms=10)],
        transitions=[dict(start=frame, end=frame+2400, allow=["masked"])],
        allow_dma_gap_frames=500)))
    dest = args.out / "upgrade"
    subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict",
                    "--firmware", args.firmware, "--input", source, "--scenario", spec,
                    "--out", dest], check=True)
    r = json.loads((dest/"report.json").read_bytes())
    assert [status(msg) for msg in r["usb"]["midi_received"]] == [0]*len(events)
    assert r["before"]["slot0.crc"] == int.from_bytes(old.read_bytes()[-4:], "little")
    assert r["after"]["slot0.crc"] == int.from_bytes(data[-4:], "little")
    assert r["before"]["slot0.param_byte1"] == r["after"]["slot0.param_byte1"] == 6
    assert r["after"]["fx_live.enabled"] == 1 and not r["after"]["llp_missing"]
    assert r["peak_dma_frames"] == 8 and not r["diagnostics"] and not r["late_blocks"]
    print("PASS CABINET v4 to v5 with live audio and original preset on DMA8")


if __name__ == "__main__":
    main()
