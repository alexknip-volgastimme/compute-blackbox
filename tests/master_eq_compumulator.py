# SPDX-License-Identifier: GPL-3.0-only
"""Strict Master EQ live edits, converter output and Global NOR reboot."""
import argparse
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import wave
import zlib

from dma_admission_compumulator import MODULES, ROOT
from nam import audio

sys.path.insert(0, str(ROOT / "tools/compumulator"))
from fixture import prepare, unified_fixture
from pcm import read as read_pcm

PREFS = 0x9A000 - 0x48000
EQ_RECORD = PREFS + 0xF00
FLAT = (6, 6, 6, 48, 7)
LOUD = (12, 12, 12, 0, 100)
SLOTS = (LOUD, (0, 0, 0, 90, 4), (12, 0, 12, 48, 100))
NAM_CAB = [MODULES / "NAM-DUAL.llfx", MODULES / "CAB-IR.llfx"]


class Panel:
    def __init__(self):
        self.events = []
        self.at = 1000

    def hold(self, button="push", duration=2210):
        self.events.append(dict(frame=self.at, button=button, action="hold", duration=duration))
        self.at += duration+1400

    def turn(self, clicks):
        self.events.append(dict(frame=self.at, encoder=clicks))
        self.at += abs(clicks)*768+1200

    def check(self, **state):
        self.events.append(dict(frame=self.at, expect=state))
        self.at += 8

    def open(self):
        self.hold("home", 38000)
        self.turn(1)
        self.hold()
        self.turn(-3)
        self.hold()
        self.check(page=18, master_eq_edit=1)

    def back(self):
        start = self.at
        self.hold("home")
        self.hold("home")
        self.at += 14000
        return dict(start=start, end=self.at, allow=["amp", "masked"])


def fixture(path, modules=(), slots=None, selected=0, *, overclock="auto"):
    params = {}
    if modules:
        params[str(len(modules)-1)] = {"Long":0}
    if len(modules)==3:
        params["0"] = {"LOW":7,"MID":5,"HIGH":7,"GAIN":11}
    raw = bytearray(unified_fixture(prepare(
        modules, "minimal", None, [], False, None, False, params, [], False,
        overclock, MODULES / "ir/Atlanta.llir" if modules else None, True, False, [], 90
    ), expanded=True, packed=True))
    struct.pack_into("<I",raw,PREFS,0x46464F4C) # legacy Logo Off word
    if slots:
        contents = b"MEQ1" + bytes([value for slot in slots for value in slot] + [selected])
        raw[EQ_RECORD:EQ_RECORD+24] = contents + struct.pack("<I",zlib.crc32(contents))
    path.write_bytes(raw)
    return path


def render(folder, name, firmware, nor, events, frames, *, transitions=(), hot=False, save=False):
    spec = folder / (name+".json")
    spec.write_text(json.dumps(dict(events=events, transitions=transitions,
                                    allow_dma_gap_frames=32 if transitions else 0)))
    di = folder / (name+".wav")
    if hot:
        def frame(i):
            return tuple(round(.96*(1<<23)*math.sin(math.tau*f*i/48000)) for f in (20, 12000))
        signal = [frame(i) for i in range(2400)]
    else:
        signal = list(zip(audio, (v//2 for v in audio[97:]+audio[:97])))
    encoded = b"".join(v.to_bytes(3,"little",signed=True) for pair in signal for v in pair)
    with wave.open(str(di),"wb") as w:
        w.setparams((2,3,48000,0,"NONE",""))
        w.writeframes((encoded*(frames//len(signal)+1))[:6*frames])
    out = folder / name
    cmd = [ROOT / "tools/compumulator.sh","run","--mode","strict","--firmware",firmware,
           "--nor",nor,"--input",di,"--scenario",spec,"--out",out]
    subprocess.run(cmd+(["--save-nor"] if save else []),check=True,cwd=ROOT)
    return json.loads((out / "report.json").read_bytes()), out


def dma_check(report, count):
    assert report["peak_dma_frames"] == report["last_dma_frames"] == 8
    before, after = report["before"], report["after"]
    assert not report["diagnostics"] and not report["dma_gap_frames"]
    assert after["fx_live.enabled"] == (1<<count)-1 and after["spl.long_on"] == 0
    assert after["nam_lane.jobs"]-before["nam_lane.jobs"] == report["blocks"]
    for key in ["nam_lane.misses", "runtime_deadline_misses", "fm1_cpu1_fault.count",
                *(f"dma{i}.faults" for i in range(8))]:
        assert after[key] == before[key], key
    profiles = [entry["function"] for core in report["profile"] for entry in core]
    for name in ("NAM@", "CAB IR@", *(["3 BAND EQ@"] if count==3 else [])):
        assert any(p.startswith("LLFX/"+name) for p in profiles), name


def capture_chain(folder, firmware, llfx, baseline):
    panel = Panel()
    panel.open()
    for n in range(8):
        panel.turn(1)
        panel.check(**{"master_eq_prefs.selected":(n+1)%4,"master_eq.left":0})
    panel.turn(1)
    panel.hold()
    panel.turn(3)
    panel.hold()
    panel.check(master_eq_field=3,master_eq_edit=1)
    panel.turn(12)
    panel.hold()
    panel.turn(1)
    panel.hold()
    panel.check(master_eq_field=4,master_eq_edit=1)
    panel.turn(-8)
    panel.check(**{"master_eq_prefs.selected":1,"master_eq.left":0,"nam_lane.misses":0})
    frames = panel.at+512
    if baseline:
        nor = fixture(folder/"reference.nor", NAM_CAB)
        report, _ = render(folder,"reference",baseline,nor,[],frames)
        dma_check(report,2)
    for name, modules in [("master", NAM_CAB), ("module", [llfx,*NAM_CAB])]:
        nor = fixture(folder/(name+".nor"), modules, SLOTS)
        report, _ = render(folder,name,firmware,nor,panel.events,frames)
        dma_check(report,len(modules))


def persistence(folder, firmware):
    # This first boot is deliberately using the old preferences word and
    # erased EQ slots. Edit each slot with actual button and encoder input.
    old = fixture(folder/"legacy.nor")
    panel = Panel()
    panel.open()
    panel.check(**{"master_eq_prefs.selected":0,"master_eq_request":0})
    for gain in (1, -2, 3):
        panel.turn(1)
        panel.hold()
        panel.turn(1)
        panel.hold()
        panel.turn(gain)
        panel.hold()
        panel.turn(-1)
        panel.hold()
    transition = panel.back()
    panel.check(page=11, **{"master_eq_saved.selected":3})
    _, saved = render(folder,"save-three",firmware,old,panel.events,panel.at+256,
                      transitions=[transition],save=True)
    data = (saved/"settings.nor").read_bytes()
    assert data[EQ_RECORD:EQ_RECORD+4] == b"MID1"
    record = data[EQ_RECORD+24:EQ_RECORD+48]
    expected = b"MEQ1" + bytes([7,*FLAT[1:], 4,*FLAT[1:], 9,*FLAT[1:], 3])
    assert record == expected+struct.pack("<I",zlib.crc32(expected))
    assert data[PREFS:PREFS+4] == old.read_bytes()[PREFS:PREFS+4]

    panel = Panel()
    panel.check(**{"master_eq_prefs.selected":3, "master_eq_saved.selected":3})
    panel.open()
    panel.turn(1)
    transition = panel.back()
    panel.check(page=11, **{"master_eq_saved.selected":0})
    _, saved = render(folder,"save-off",firmware,saved/"settings.nor",panel.events,panel.at+256,
                      transitions=[transition],save=True)
    data = (saved/"settings.nor").read_bytes()
    record = data[EQ_RECORD+48:EQ_RECORD+72]
    expected = expected[:-1]+bytes([0])
    assert record == expected+struct.pack("<I",zlib.crc32(expected))
    report, _ = render(folder,"reboot-off",firmware,saved/"settings.nor",
                       [dict(frame=1000,expect={"master_eq_prefs.selected":0,"master_eq_request":0})],4096)
    assert report["after"]["master_eq_saved.selected"] == 0


def physical_path(folder, firmware):
    panel = Panel()
    panel.open()
    panel.turn(1)
    flat_at = panel.at+512
    panel.at = flat_at+4096
    panel.turn(1)
    boost_at = panel.at+4096
    panel.at = boost_at+4800
    clip_at = panel.at
    panel.events.append(dict(frame=clip_at,master_adc=1023))
    frames = clip_at+24000
    nor = fixture(folder/"hot.nor",slots=(FLAT,(12,*FLAT[1:]),FLAT))
    _, result = render(folder,"hot",firmware,nor,panel.events,frames,hot=True)
    _, reference = render(folder,"hot-dry",firmware,nor,[],frames,hot=True)
    a, b = [read_pcm(path/"output.wav") for path in (result, reference)]
    assert a[:2*flat_at] == b[:2*flat_at]
    assert a[2*flat_at:2*(flat_at+4096)] == b[2*flat_at:2*(flat_at+4096)]
    band = slice(2*boost_at,2*(boost_at+4800),2)
    boost = max(a[band])/max(b[band])
    assert 1.94 < boost < 2.01, boost
    assert max(a[-9600:]) == (1<<23)-1 and min(a[-9600:]) == -(1<<23)
    print(f"Physical output, hot stereo: bass gain {20*math.log10(boost):.2f} dB before final PCM24 limiting")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware",type=Path)
    parser.add_argument("llfx",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--baseline",type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True,exist_ok=True)
    capture_chain(args.output,args.firmware,args.llfx.resolve(),args.baseline)
    persistence(args.output,args.firmware)
    physical_path(args.output,args.firmware)
