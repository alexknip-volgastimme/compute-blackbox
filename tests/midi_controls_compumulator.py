"""Strict DMA8 MIDI smoke test on a paired image with ELF and the published ROTOVIBE."""
from binascii import crc_hqx, crc32
from pathlib import Path
import struct
import json
import subprocess
import sys

firmware, dest = map(Path, sys.argv[1:])
effect = Path("web/modules/pedal-effects-v1/optical-vibe.llfx").resolve()
events = []


def cc(frame, key, value, **expected):
    events.extend([dict(frame=frame, cc=key, value=value), dict(frame=frame+1100, expect=expected)])


cc(300, 18, 127, **{"slot0.held": 1, "slot1.held": 0})
cc(1800, 19, 127, **{"slot0.held": 1, "slot1.held": 1})
cc(3300, 18, 0, **{"slot0.held": 0, "slot1.held": 1})
cc(4800, 19, 0, **{"slot0.press_up": 1, "slot1.press_up": 1, "slot1.held": 0})
cc(6300, 21, 127, **{"slot0.param_byte1": 90, "slot1.param_byte1": 20})
cc(7800, 21, 0, **{"slot0.param_byte1": 10, "slot1.param_byte1": 80})
cc(9300, 16, 3, **{"llp_edit.scene": 3})
spec = dict(modules=[str(effect)]*2, dma=8, overclock="off", events=events,
            require_execution=[effect.name],
            parameters={str(i): {"FOOT SOURCE": 1, "FOOT CC": 18+i} for i in range(2)},
            mappings=[[21, 0, 8, "stable", 10, 90], [21, 1, 8, "stable", 80, 20]])
dest.mkdir(parents=True, exist_ok=True)
scenario = dest / "controls.json"
scenario.write_text(json.dumps(spec))
subprocess.run(["tools/compumulator.sh", "run", "--mode", "strict", "--firmware", firmware,
                "--scenario", scenario, "--out", dest / "controls"], check=True)
result = json.loads((dest / "controls/report.json").read_text())
assert result["peak_dma_frames"] == result["last_dma_frames"] == 8
assert not result["diagnostics"] and not result["late_blocks"] and not result["dma_gap_frames"]
print("PASS two independent ROTOVIBE instances, foot switches, inverse expression ranges, Scene D")

# A pre-MIDI LLP2 preset on channel 3 with Scene Select CC48. The new
# preference must outlive the change of channel/CC in the underlying bank.
sys.path.insert(0, "tools/compumulator")
from fixture import prepare, unified_fixture, PRESETS, LIBRARY

raw = prepare([], 8, None, [], False, None, False, {}, [], False,
              "off", None, True, False, [], 90)
bank = PRESETS - LIBRARY
raw[bank+448:bank+450] = bytes([2,48])
struct.pack_into("<I",raw,bank+3568,crc_hqx(raw[bank+4:bank+3568],0))
legacy = dest / "legacy.nor"
legacy.write_bytes(unified_fixture(raw, expanded=True, packed=True))
prefs = 0x9a000 - 0x48000 + 0xf00
scenario.write_text(json.dumps(dict(events=[
    dict(frame=256,midi="b0 10 03"), dict(frame=1200,expect={"llp_edit.scene":0}),
    dict(frame=1500,midi="b2 30 02"), dict(frame=2600,expect={"llp_edit.scene":2})])))
for name in ("migration","reboot"):
    subprocess.run(["tools/compumulator.sh","run","--mode","strict","--firmware",firmware,
                    "--scenario",scenario,"--nor",legacy,"--save-nor","--out",dest/name],check=True)
    data = (dest / name / "settings.nor").read_bytes()
    record = data[prefs:prefs+24]
    assert record[:12] == b"MID1"+bytes([2,48]+[128]*6), record
    assert crc32(record[:20]) == int.from_bytes(record[20:], "little")
    if name == "migration":
        clean = bytearray(legacy.read_bytes())
        clean[prefs:prefs+24] = record
        bank = PRESETS - 0x48000
        clean[bank+448:bank+450] = bytes([0,16])
        struct.pack_into("<I",clean,bank+3568,crc_hqx(clean[bank+4:bank+3568],0))
        legacy = dest / "reboot.nor"
        legacy.write_bytes(clean)
print("PASS global channel and Scene Select migrated once and restored independently of LLP2")
