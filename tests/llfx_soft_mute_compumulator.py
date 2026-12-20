#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Exercise LLFX storage and publication with continuous input on DMA8."""
import argparse
import json
from math import sin, tau
from pathlib import Path
import struct
import subprocess
import sys
import wave

from dma_admission_compumulator import MODULES, ROOT, RATE, status
from midi_compumulator import service_frame

sys.path.insert(0,str(ROOT/"tools/compumulator"))
from pcm import read


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    old = ROOT / "archive/llfx/bass-operator/BASS-OPERATOR-v1.llfx"
    new = old.with_name("BASS-OPERATOR-v2.llfx")
    boost = MODULES / "KENTAUR.llfx"
    bass_id = struct.unpack_from("<I", old.read_bytes(), 12)[0]
    boost_id = struct.unpack_from("<I", boost.read_bytes(), 12)[0]
    events, windows, replies = [], [], []
    frame, transaction = 3000, 0

    def send(op, offset, payload=b"", code=0):
        nonlocal frame
        data = [op, transaction, 3, 7, 9, offset&255, offset>>8, *payload]
        events.append(dict(frame=frame, midi=service_frame(0x48, data).hex()))
        replies.append(code)
        frame += 528  # finish one USB SysEx transaction before sending the next

    def commit(op, offset, payload, enabled, code=0):
        nonlocal frame
        windows.append(dict(start=frame, end=frame+2400, allow=["masked"]))
        send(op, offset, payload, code)
        frame += 3000
        events.append(dict(frame=frame-500, expect={"fx_live.enabled":enabled, "amp_state":2}))

    def upload(path, op):
        nonlocal transaction
        transaction += 1
        data = path.read_bytes()
        send(1, len(data), bytes([0,0]))
        for offset in range(0,len(data),128):
            send(2, offset, data[offset:offset+128])
        commit(op, len(data), b"", 1)

    upload(boost, 4)  # persistent library install while the original graph plays
    upload(new, 4)    # replace the running v1 instance
    events[-1]["expect"]["slot0.param_byte1"]=23
    transaction += 1
    commit(6, 0, struct.pack("<II",bass_id,99), 1, 5)  # stale removal, audio must return
    transaction += 1
    commit(6, 0, struct.pack("<II",bass_id,3), 0)
    transaction += 1
    commit(7, 0, struct.pack("<IIBB",boost_id,2,0,0), 1)
    upload(boost, 3)  # replace the live slot directly from RAM, with the same mask

    source=args.out / "input.wav"
    with wave.open(str(source),"wb") as stream:
        stream.setparams((1,2,RATE,0,"NONE",""))
        pcm=[round(3600*sin(tau*110*i/RATE)) for i in range(frame+4800)]
        stream.writeframes(struct.pack(f"<{len(pcm)}h",*pcm))
    spec=args.out / "operations.json"
    spec.write_text(json.dumps(dict(dma=8,modules=[str(old)],parameters={"0":{"FM RATIO":23}},events=events,
                                    transitions=windows,allow_dma_gap_frames=500)))
    dest=args.out / "operations"
    subprocess.run([ROOT/"tools/compumulator.sh","run","--mode","strict","--firmware",args.firmware,
                    "--input",source,"--scenario",spec,"--out",dest],check=True)
    report=json.loads((dest/"report.json").read_bytes())
    assert [status(msg) for msg in report["usb"]["midi_received"]] == replies
    assert report["last_dma_frames"] == report["peak_dma_frames"] == 8
    assert not report["late_blocks"] and not report["diagnostics"]
    for key in ("dma6.starts", *(f"dma{i}.faults" for i in range(8))):
        assert report["before"][key] == report["after"][key], key
    output=read(dest/"output.wav")
    max_step=max(abs(a-b) for a,b in zip(output[0::2],output[2::2]))/(1<<23)
    assert max_step<.025, max_step
    print(f"PASS LLFX storage, replacement, stale deletion and activation, {max_step:.5f} FS max step")


if __name__=="__main__":
    main()
