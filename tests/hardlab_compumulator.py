# SPDX-License-Identifier: GPL-3.0-only
"""Cold boot the actual PI32 image, send SysEx, check frozen pages and codec PCM."""
import json
import struct
import subprocess
import sys
import wave
from pathlib import Path
from midi_compumulator import service_frame


def decode(msg):
    if msg[0] != 240 or msg[-1] != 247:
        return
    bits = sum(v << (7*i) for i, v in enumerate(msg[1:-1]))
    data = bits.to_bytes((7*(len(msg)-2))//8, "little")
    if data[:3] != bytes([0, 0x59, 0x49]) or data[6] != 58 or data[12] != 72:
        return
    assert len(data) == 7 + int.from_bytes(data[3:5], "little")
    assert sum(data[6:]) & 255 == 255 and data[13] == 0, data.hex()
    return data[11], data[14:-1]


def main():
    firmware, out = map(Path, sys.argv[1:3])
    out.mkdir(parents=True, exist_ok=True)
    events = []

    def send(frame, op, payload=b""):
        body = [58, len(events)+1, 0, 0, 0, op, 72, *payload]
        events.append({"frame": frame, "midi": service_frame(72, body).hex()})

    send(240, 0)
    send(720, 2)
    send(1200, 3, bytes([0])+struct.pack("<32h", *([512, -512]*16)))
    send(1920, 4, struct.pack("<BI", 32, 4800))
    send(7680, 5)
    for i in range(10):
        send(8200+i*288, 16+i)
    script = out / "scenario.json"
    script.write_text(json.dumps({"events": events, "dsp_limit": 80}))
    wav = out / "silence.wav"
    with wave.open(str(wav), "wb") as w:
        w.setparams((2, 2, 48000, 0, "NONE", ""))
        w.writeframes(bytes(4*12000))
    capture = out / "capture"
    args = [sys.executable, "tools/compumulator/cli.py", "run", "--firmware", str(firmware),
            "--scenario", str(script), "--input", str(wav), "--dma", "8", "--mhz", "360",
            "--mode", "strict", "--out", str(capture)]
    if len(sys.argv)>3:
        args += ["--module", sys.argv[3]]
    subprocess.run(args, check=True)
    r = json.loads((capture / "report.json").read_bytes())
    pages = dict(row for msg in r["usb"]["midi_received"] if (row := decode(msg)))
    magic, length, mhz, state, *_ = struct.unpack("<6I", pages[0])
    assert (magic, length, mhz, state) == (0x31424c48, 1172, 24, 0)
    data = b"".join(pages[16+i] for i in range(10))
    assert len(data) == length
    (out / "frozen.bin").write_bytes(data)
    h = struct.unpack_from("<32I", data)
    assert h[3:5] == (600, 4800) and sum(struct.unpack_from("<128I", data, 128)) == h[2], h
    assert h[7] >= h[6] > 0 and h[9] > 0 and not any(h[10:12]), h
    assert h[12] and h[13] and h[14] == (4800 if len(sys.argv)>3 else 0), h
    assert r["peak_pcm24"] and not (r["late_blocks"] or r["overwritten_blocks"])
    print("Verified synthetic input, 600 blocks, histogram, IRQ, output, USB pages", h)


if __name__ == "__main__":
    main()
