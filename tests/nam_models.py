# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the installed NAM model list and an atomic bank switch on PI32."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import wave

from dma_admission_compumulator import ROOT, MODULES, status
from dma_bypass_compumulator import editor


def reply(message):
    return sum(x << (7*i) for i,x in enumerate(message[1:-1])).to_bytes(256,"little")[14:]


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware",type=Path)
    args=parser.parse_args()
    work=Path(tempfile.mkdtemp(prefix="nam-models-",dir=ROOT/"build"))
    stock=MODULES/"NAM-DUAL.llfx"
    small=work/"test-bank.llfx"
    large=work/"seven.llfx"
    subprocess.run(["node",ROOT/"tests/nam.mjs",small,large],check=True)
    paths=[stock,small,large]
    ids=[struct.unpack_from("<I",p.read_bytes(),12)[0] for p in paths]
    crcs=[struct.unpack_from("<I",p.read_bytes(),p.stat().st_size-4)[0] for p in paths]
    assert len(set(ids))==3
    with wave.open(str(work/"di.wav"),"wb") as w:
        w.setparams((1,2,48000,0,"NONE",""))
        w.writeframes(struct.pack("<h",6000)*32768)

    def simulate(name,events):
        out=work/name
        config={"dma":8,"modules":[str(stock)],"library_modules":[str(small),str(large)],"overclock":"off",
                "scenes":[1,0,1,1],"presets":[{"index":1}],"parameters":{"0":{"Input Gain":57,"Output Lvl":63,"Bass":15}},
                "events":events,"require_cpu1_jobs":True,"allow_dma_gap_frames":320,
                "transitions":[{"start":a,"end":b,"allow":["amp","masked"]} for a,b in
                               [(3000,6000),(14500,18500),(19000,23000),(24000,30000)]]}
        spec=out.with_suffix(".json")
        spec.write_text(json.dumps(config))
        subprocess.run([ROOT/"tools/compumulator.sh","run","--mode","strict","--firmware",args.firmware.resolve(),
                        "--scenario",spec,"--input",work/"di.wav","--out",out,"--warmup-ms","700"],check=True)
        report=json.loads((out/"report.json").read_text())
        assert report["last_dma_frames"]==8 and report["after"]["nam_lane.misses"]==0
        return report

    def choose(frame,rev,bank,model):
        return editor(frame,38,28,rev+struct.pack("<BIB",0,ids[bank],model))

    start=editor(1000,35,0)
    state,=simulate("revision",[start])["usb"]["midi_received"]
    assert status(state)==0
    data=reply(state)
    rev,library=data[:4],data[8:12]
    edits=[start,editor(1500,66,0,library),editor(2000,66,7,library),choose(3000,rev,1,1),
           dict(frame=7000,expect={"slot0.crc":crcs[1],"fx_live.enabled":1}),editor(7200,35,0)]
    selected=simulate("select",edits)
    state,first,second,ack,after=selected["usb"]["midi_received"]
    assert list(map(status,(first,second,ack,after)))==[0]*4
    models=[(struct.unpack_from("<I",data,i)[0],data[i+4]) for data,num in
            ((reply(first),7),(reply(second),3)) for i in range(0,num*17,17)]
    assert models==[(id,i) for id,count in zip(ids,[1,2,7]) for i in range(count)]
    next_rev=reply(after)[:4]
    # The seven-model target cannot stage alongside this live bank. Its failure
    # must leave the previous NAM in the original slot, enabled and playable.
    edits.extend([choose(9000,next_rev,2,0),dict(frame=12400,expect={"slot0.crc":crcs[1],"fx_live.enabled":1}),
                  editor(12600,36,0,next_rev+bytes([0,3]))])
    edits.extend([editor(13000,36,0,rev+bytes([0,3])),
                  editor(13400,66,0,bytes(x^255 for x in library)),
                  choose(13800,rev,0,0)])
    edits.extend([editor(14500,38,10,next_rev+bytes([0])),
                  dict(frame=19000,preset=1),dict(frame=23300,expect={"llp_active":1,"slot0.crc":crcs[0]}),
                  dict(frame=24000,preset=0),dict(frame=31000,expect={"llp_active":0,"slot0.crc":crcs[1]})])
    report=simulate("rollback-and-recall",edits)
    result=report["usb"]["midi_received"]
    assert list(map(status,result[-6:]))==[11,0,5,5,5,0]
    # Before save/recall, the rejected large bank must introduce no masking.
    def masked_before(name):
        blocks=(work/name/"blocks.jsonl").read_text().splitlines()
        return max(b["masked"] for b in map(json.loads,blocks) if b["end"]<14500)
    assert masked_before("rollback-and-recall")==masked_before("select")
    values=[struct.unpack_from("<H",reply(result[-5]),9+5*i)[0] for i in range(6)]
    assert values==[1,57,63,15,12,12],values
    print("PASS installed model pagination, cross-bank selection, controls and admission rollback and preset recall",work)


if __name__=="__main__":
    main()
