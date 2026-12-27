# SPDX-License-Identifier: GPL-3.0-or-later
"""Run from the repo root. Pass both local 0.9.4 FWSCs for strict DMA8 checks."""
from array import array
from concurrent.futures import ThreadPoolExecutor
import ctypes
import json
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path("tools/compumulator").resolve()))
import pcm

FS = 1 << 23
STATE_BYTES = 80
SOURCE = Path("modules/pedal-effects/tremolo.c")
MODULE = Path("web/modules/pedal-effects-v1/tremolo.llfx").resolve()
NAMES = ("tremolo", "pan", "harmonic")
ROOT = Path("build/tremolo")


def host(out):
    so = out / "tremolo.so"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-shared", "-fPIC", "-ffp-contract=off", "-DLLFX_HEADROOM=1",
                    "-DLLFX_SAMPLE_RATE=48000", "-Isdk/llfx", SOURCE, "-o", so], check=True)
    process = ctypes.CDLL(str(so)).llfx_process
    process.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_uint]
    process.restype = None

    def render(samples, *, mode=0, wave=0, rate=40, depth=100, width=100,
               sync=0., edits=None, block=8):
        state = (ctypes.c_uint32 * (STATE_BYTES // 4))()
        buf = (ctypes.c_int32 * len(samples))(*samples)
        p = bytearray(44)
        p[:5] = bytes((rate, depth, wave, mode, width))
        struct.pack_into("<f", p, 28, sync)
        p[16] = 1
        for i in range(0, len(samples)//2, block):
            if edits and i in edits:
                p[:5], sync = edits[i]
                struct.pack_into("<f", p, 28, sync)
            process(state, bytes(p), ctypes.byref(buf, 8*i), min(block, len(samples)//2-i))
            p[16] = 0
        return array("i", buf)

    rng = random.Random(72)
    wide = array("i", (rng.randrange(-8*FS, 8*FS) for _ in range(8192)))
    dc = array("i", [FS//2] * 24000)
    rail = array("i", [FS-1, -FS] * 48000)
    hot = array("i", (s for i in range(9600) for s in
                     ((FS-128)*(1 if i % 811 < 390 else -1), rng.randrange(-FS+128, FS-128))))
    for mode in range(3):
        for wave in range(5):
            assert render(wide, mode=mode, wave=wave, depth=0) == wide
            assert max(map(abs, render(hot, mode=mode, wave=wave, rate=150))) < FS
            for depth in (1, 100):
                peak = render(rail, mode=mode, wave=wave, rate=150, depth=depth)
                assert max(peak) < FS and min(peak) >= -FS
            x = render(wide, mode=mode, wave=wave, rate=150)
            assert max(map(abs, x)) < 8*FS
            assert x == render(wide, mode=mode, wave=wave, rate=150, block=16)
            left_only = array("i", (s if i % 2 == 0 else 0 for i, s in enumerate(hot)))
            assert not any(render(left_only, mode=mode, wave=wave)[1::2])

    cycles = [render(dc, wave=wave)[::2] for wave in range(5)]
    for i, cycle in enumerate(cycles):
        assert min(cycle) < FS*.002 and max(cycle) == FS//2
        for other in cycles[:i]:
            delta = math.sqrt(sum((a-b)**2 for a, b in zip(cycle, other))/len(cycle))
            assert delta/(FS//2) > .05
    assert sum(x > .98*dc[0] for x in cycles[4]) > len(cycles[4])*.6
    assert sum(x < .1*dc[0] for x in cycles[4]) < len(cycles[4])*.12
    assert cycles[3][3000] < cycles[3][9000]

    for wave in range(5):
        for width in (0, 25, 50, 100):
            pan = render(dc, mode=1, wave=wave, width=width)
            assert pan[::2] == cycles[wave]
            offset = 60*width
            right = cycles[wave][offset:] + cycles[wave][:offset]
            phase_error = max(abs(a-b) for a,b in zip(pan[1::2], right))/FS
            assert phase_error < .004, (wave, width, phase_error)
        tone = array("i", (round((FS//4)*math.sin(2*math.pi*f*i/48000))
                           for i in range(48000) for f in (80, 6000)))
        # Compare gain of two isolated bands near the shared LFO crest and dip.
        bands = render(tone, mode=2, wave=wave, rate=10)
        dip = 24480 if wave == 4 else 21120 if wave == 3 else 24000
        def rms(ch, at):
            return math.sqrt(sum(v*v for v in bands[2*at+ch:2*(at+1200)+ch:2]))
        assert rms(0, 46080) > 2*rms(0, dip)
        assert rms(1, dip) > 2*rms(1, 46080)

    for rate, sync in ((1, 0.), (40, 0.), (150, 0.), (40, 2.), (40, 6.), (40, 50.)):
        period = round(48000/(sync or rate/10))
        y = render(array("i", [FS//2]*(6*period)), rate=rate, sync=sync)[::2]
        crossings = [i for i in range(1, len(y)) if y[i-1] >= FS//4 > y[i]]
        assert len(crossings) == 3
        assert abs(crossings[-1]-crossings[0]-2*period) <= max(2, period*.001)

    edits = {i*1016: (bytes((150, 100, i % 5, i % 3, 100-i*5)), 0.)
             for i in range(15)}
    for i in range(15, 20):
        edits[i*1016] = (bytes((1, 100, 2, i % 3, 100)), 50. if i % 2 else 0.)
    edits[20320] = (bytes((1, 0, 0, 2, 0)), 0.)
    transition = render(array("i", [FS//2] * 43000), edits=edits)
    peak_step = max(abs(a-b) for a,b in zip(transition, transition[2:]))/(FS//2)
    assert peak_step < .031, peak_step
    assert all(x == FS//2 for x in transition[2*(20320+640):])
    print(f"PASS host: 15 mode/wave pairs, stereo, phase offsets, 6 clocks, bit-exact depth 0, "
          f"guard bits, fades; peak adjacent step {peak_step:.4%} of DC input", flush=True)


def strict(firmware, name, out):
    run = out / f"{firmware.parent.name}-{name}"
    scenario = {"dma": 8, "pcm": [{"start": 1000, "end": 11000, "min_rms": 40}]}
    extra = []
    if name != "empty":
        mode = NAMES.index(name) if name in NAMES else 0
        scenario.update(modules=[str(MODULE)], require_execution=[MODULE.name],
                        parameters={"0": {"RATE": 150, "DEPTH": 100, "MODE": mode, "WAVE": 4}})
    if name == "edits":
        # USB MIDI changes every mode and wave, then edits WIDTH,
        # SYNC, division, free RATE and DEPTH on the running instance.
        scenario["mappings"] = [[cc, 0, bit, "stable"] for cc, bit in
                                ((20, 24), (21, 16), (22, 32), (23, 45),
                                 (24, 40), (25, 0), (26, 8))]
        events = [dict(frame=450+i*690+j*160, cc=cc, value=value)
                  for i in range(15) for j, (cc, value) in enumerate(
                      ((20, 63*(i//5)), (21, 31*(i%5)), (22, 127 if i%2 else 0)))]
        events += [dict(frame=frame, cc=cc, value=value) for frame, cc, value in
                   ((10800, 23, 127), (11120, 24, 127), (11500, 23, 0),
                    (11800, 25, 0), (12200, 26, 0))]
        events.append(dict(frame=13300, expect={"slot0.param_byte1": 0}))
        scenario["events"] = events
        scenario["pcm"] = [dict(start=64, end=13700, min_rms=1000, max_step=20000)]
        wav = run.with_suffix(".wav")
        pcm.wav(wav, array("i", [FS//2, FS//4]*13800))
        extra = ["--input", wav]
    config = run.with_suffix(".json")
    config.write_text(json.dumps(scenario))
    with run.with_suffix(".log").open("w") as log:
        subprocess.run(["tools/compumulator.sh", "run", "--mode", "strict", "--firmware", firmware,
                        "--scenario", config, "--out", run, *extra],
                       stdout=log, stderr=subprocess.STDOUT, check=True)
    report = json.loads((run/"report.json").read_text())
    assert not report["diagnostics"]
    assert not any(report[k] for k in ("late_blocks", "overwritten_blocks", "dma_gap_frames", "masked_blocks"))
    assert report["peak_dma_frames"] == report["last_dma_frames"] == 8
    assert report["minimum_slack_us"] > 0 and report["capture_clock_mhz"] == 360
    assert not any(report["after"][k] for k in ("runtime_deadline_misses", "spl.drops", "spl.misses",
                                              "wet.misses", "fm1_cpu1_fault.count"))
    if name != "empty":
        assert report["after"]["slot0.latency_frames"] == 0
    if name != "edits":
        assert report["impulse_latency_frames"] == 16
    return (firmware.parent.name, name, *(round(report[k], 4) for k in
            ("cpu0_irq_percent", "cpu0_firmware_percent", "cpu1_scheduled_percent",
             "irq_peak_us", "minimum_slack_us")), report["sampled_stack_peak_bytes"]["cpu0_irq"])


if __name__ == "__main__":
    ROOT.mkdir(parents=True, exist_ok=True)
    out = Path(tempfile.mkdtemp(dir=ROOT))
    print(f"Captures in {out}", flush=True)
    host(out)
    cases = [(Path(fw), name, out) for fw in sys.argv[1:] for name in ("empty", *NAMES, "edits")]
    if cases:
        print("profile,case,cpu0_irq_pct,cpu0_fw_pct,cpu1_scheduled_pct,irq_peak_us,min_slack_us,irq_stack_B")
        with ThreadPoolExecutor(max_workers=4) as executor:
            for row in executor.map(lambda case: strict(*case), cases):
                print(*row, sep=",", flush=True)
