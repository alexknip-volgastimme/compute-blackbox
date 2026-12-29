"""Probe the USB dump session and audio resume in the packaged PI32 firmware."""
from pathlib import Path
import argparse
import re
import struct
import subprocess
import json

from midi_compumulator import service_frame

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("firmware", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()
out = args.output.resolve()
out.mkdir(parents=True)
pages = (65535, 0, 0, 2, 1, 65534)
events = [dict(frame=2000 + 400*i,
               midi=service_frame(0x48, struct.pack("<BIH",61,123,page)).hex())
          for i,page in enumerate(pages)]
spec = out/"probe.json"
spec.write_text(json.dumps(dict(dma=16,events=events)))
run = out/"capture"
subprocess.run(["tools/compumulator.sh","run","--firmware",args.firmware,
                "--mode","strict","--scenario",spec,"--out",run])
r=json.loads((run/"report.json").read_bytes())
assert not r["failure"] and r["last_dma_frames"]==16
replies=[]
for m in r["usb"]["midi_received"]:
    bits=sum(v<<(7*i) for i,v in enumerate(m[1:-1]))
    raw=bits.to_bytes(160,"little")
    replies.append(raw[6:6+raw[3]])
assert len(replies)==len(pages),len(replies)
for reply,page,status in zip(replies,pages,[0,0,0,5,0,0]):
    assert reply[:8]==struct.pack("<BIHB",61,123,page,status), reply[:8]
assert int.from_bytes(replies[0][12:16],"little")==0x100000
assert len(replies[1])==136 and replies[1]==replies[2]
pkg=args.firmware.read_bytes()
logical=b"".join(pkg[i:i+47] for i in range(0,960,48))+pkg[960:]
assert replies[1][8:]==logical[0x400:0x480] and replies[4][8:]==logical[0x480:0x500]
assert r["late_blocks"]==r["overwritten_blocks"]==r["masked_blocks"]==0
blocks=[json.loads(line) for line in (run/"blocks.jsonl").read_text().splitlines()]
last_block=blocks[-1]
assert last_block["amp"] and r["frames"]<=last_block["end"]<r["frames"]+16
# The dump owns one uninterrupted pause. Check the actual edges as well as
# the diagnostics, which record only the first occurrence of each reason.
assert blocks[0]["end"]==16 and blocks[0]["amp"] and all(b["frames"]==16 for b in blocks)
pauses=[(a["end"],b["end"]-16) for a,b in zip(blocks,blocks[1:]) if b["end"]-16!=a["end"]]
assert len(pauses)==1, pauses
stop,resume=pauses[0]
assert events[0]["frame"]<=stop<events[1]["frame"] and resume>=events[-1]["frame"]
assert resume-stop==r["dma_gap_frames"]
edges=[b["end"]-16 for a,b in zip(blocks,blocks[1:]) if a["amp"]!=b["amp"]]
assert len(edges)==2 and resume<edges[1]<=resume+16*32, edges
version=json.loads(args.firmware.with_name("manifest.json").read_bytes())["version"]
release=re.match(r"^(\d+)\.(\d+)\.(\d+)",str(version))
if release and tuple(map(int,release.groups())) >= (0,9,8):
    # Paired ALNK shutdown mutes first, then waits for the next TX bank.
    assert edges[0]==stop-16
    expected=[(edges[0],"unexpected hardware MUTE"),(stop,"DMA stopped during audio")]
else:
    assert edges[0]==resume
    expected=[(stop,"DMA stopped during audio"),(resume,"unexpected hardware MUTE")]
assert [(d["frame"],d["reason"]) for d in r["diagnostics"]]==expected
print("PASS physical header pages, retry, out-of-order rejection and DMA16 resume")
