"""Run strict DSP comparisons on a shared 500 ms excerpt of a guitar DI."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import struct
import subprocess
import wave

ROOT = Path(__file__).resolve().parents[2]
LIB = ROOT / "web/modules/pedal-effects-v1"
RITMIK = ROOT / "archive/llfx/ritmik-amp/RITMIK-AMP-v6.llfx"
DRIVE = ["KENTAUR", "ritmik-amp", "CAB-IR"]
HEAVY = DRIVE + ["schwarzloch"]
FULL_PITCH = DRIVE + ["poly-pitch", "nebelmaschine", "schwarzloch"]
LIMIT = FULL_PITCH + ["KENTAUR"] * 8
CASES = ("raw", "drive", "pitch", "harm", "long", "usb", "edit", "full-pitch", "full-harm", "limit", "surge")


def scenario(name, dma):
    chain = {
        "raw": [], "drive": DRIVE, "pitch": ["poly-pitch", "nebelmaschine"],
        "harm": ["polyharm", "nebelmaschine"], "long": ["CAB-IR", "schwarzloch"],
        "usb": HEAVY, "edit": HEAVY,
        "full-pitch": FULL_PITCH,
        "limit": LIMIT, "surge": LIMIT,
        "full-harm": DRIVE + ["polyharm", "nebelmaschine", "schwarzloch"],
    }[name]
    mask = (1 << len(chain)) - 1
    packages = [RITMIK if m == "ritmik-amp" else LIB / (m + ".llfx") for m in chain]
    s = dict(dma=dma, modules=[str(p) for p in packages],
             parameters={}, latency_impulse_frame=64,
             events=[dict(frame=128, expect={"fx_live.enabled": mask, "llp_missing": 0})],
             require_execution=[p.name for p in dict.fromkeys(packages)])
    if "ritmik-amp" in chain:
        s["parameters"]["1"] = {"CHANNEL": 3}
    if "CAB-IR" in chain:
        s["ir"] = str(LIB / "ir/Atlanta.llir")
        long_ir = int(name != "drive")
        s["parameters"][str(chain.index("CAB-IR"))] = {"Long": long_ir}
        s["events"][0]["expect"].update({"spl.bound": 1, "spl.long_on": long_ir})
    if "poly-pitch" in chain:
        s["parameters"][str(chain.index("poly-pitch"))] = {"SHIFT": 37, "MIX": 100}
    if "polyharm" in chain:
        s["parameters"][str(chain.index("polyharm"))] = {"INTERVAL": 8, "VOICE 2": 10}
    if name == "edit":
        s.update(scenes=[15, 14, 15, 15], mappings=[[21, 1, 1]])
        s["events"] += [dict(frame=6000, scene=1),
                        dict(frame=7000, expect={"fx_live.enabled": 14, "llp_edit.scene": 1}),
                        dict(frame=12000, cc=21, value=115),
                        dict(frame=13000, expect={"slot1.param_byte1": 91}),
                        dict(frame=18000, scene=0),
                        dict(frame=20000, expect={"fx_live.enabled": 15, "llp_edit.scene": 0})]
    if name == "surge":
        # Load the whole LLP normally. Enable the eight extra drives live with USB idle.
        s["scenes"] = [63, mask, 63, 63]
        s["events"][0]["expect"]["fx_live.enabled"] = 63
        s["events"] += [dict(frame=6000, scene=1),
                        dict(frame=20000, expect={"fx_live.enabled": mask, "llp_edit.scene": 1})]
    return s


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="FWSC beside matching compute.elf")
    parser.add_argument("di", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--case", action="append", choices=CASES, help="repeat to select routes")
    parser.add_argument("--jobs", type=int, default=2)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    # A separate isolated marker measures threshold onset before the actual DI.
    clip = subprocess.check_output(["ffmpeg", "-v", "error", "-i", str(args.di), "-af",
                                   "aresample=48000,atrim=start_sample=24000:end_sample=48000",
                                   "-ac", "1", "-f", "s16le", "-"])
    if len(clip) != 48000:
        raise ValueError("need a DI at least one second long")
    prefix = bytearray(4096 * 2)
    struct.pack_into("<h", prefix, 64 * 2, 8192)
    with wave.open(str(out / "di.wav"), "wb") as w:
        w.setparams((1, 2, 48000, 0, "NONE", ""))
        w.writeframes(prefix + clip)

    def run(case):
        name, dma, mhz = case
        label = f"{name}-{dma}-{mhz}"
        path = out / (label + ".json")
        path.write_text(json.dumps(scenario(name, dma)))
        cmd = [ROOT / "tools/compumulator.sh", "run", "--mode", "strict", "--firmware",
               args.firmware.resolve(), "--mhz", str(mhz), "--scenario", path,
               "--input", out / "di.wav", "--out", out / label]
        if name in ("usb", "edit", "full-pitch", "full-harm", "limit"):
            cmd += ["--usb-capture", "--usb-playback"]
        with (out / (label + ".log")).open("w") as log:
            result = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT)
        print(label, result.returncode, flush=True)
        return result.returncode

    cases = [(name, dma, mhz) for dma in (8, 16, "minimal")
             for name in (args.case or CASES)
             for mhz in (360, 396) if name != "surge" or dma == "minimal"]
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        return int(any(list(pool.map(run, cases))))


if __name__ == "__main__":
    raise SystemExit(main())
