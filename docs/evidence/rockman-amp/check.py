"""Check the ROCKMAN AMP in host C and, with a matching FWSC/ELF, on PI32."""
from argparse import ArgumentParser
from array import array
from concurrent.futures import ThreadPoolExecutor
import ctypes as ct
import json
from math import sin, tau
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/compumulator"))
import pcm

SOURCES = ROOT / "modules/pedal-effects"
AMP = ROOT / "web/modules/pedal-effects-v1/rockman-amp.llfx"
DIST = ROOT / "archive/llfx/rockman-dist/rockman-dist-v6.llfx"


def host_module(work, name):
    lib = work / (name + ".so")
    subprocess.run(["cc", "-std=c11", "-O2", "-ffp-contract=off", "-fPIC", "-shared",
                    "-DLLFX_HEADROOM=1", "-DLLFX_SAMPLE_RATE=48000", "-I" + str(ROOT / "sdk/llfx"),
                    SOURCES / (name + ".c"), "-o", lib], check=True)
    process = ct.CDLL(str(lib)).llfx_process
    process.argtypes = [ct.c_void_p, ct.c_char_p, ct.c_void_p, ct.c_uint]
    process.restype = None
    size = json.loads((SOURCES / (name + ".json")).read_bytes())["state_bytes"]

    def render(signal, values, state=None):
        buf = array("i", signal)
        ptr = (ct.c_int32 * len(buf)).from_buffer(buf)
        if state is None:
            state = ct.create_string_buffer(size)
        process(state, bytes(values).ljust(24, b"\0"), ptr, len(buf) // 2)
        return buf

    return render, lambda: ct.create_string_buffer(size)


def tone(freq, frames, amp=600000):
    return array("i", (round(amp*sin(tau*freq*i/48000)) for i in range(frames) for _ in range(2)))


def host_checks(work):
    amp, new_state = host_module(work, "rockman-amp")
    dist, old_state = host_module(work, "rockman-dist")
    stimulus = pcm.probe()[:6000]
    for mode in range(4):
        for gain in (0, 50, 100):
            for tone_knob in (0, 50, 100):
                for cab in (0, 1):
                    base = dist(stimulus, [3-mode, gain, tone_knob, cab, 30])
                    assert amp(stimulus, [mode, gain, tone_knob, cab, 0, 30]) == base
    a, d = new_state(), old_state()
    for i in range(0, len(stimulus), 16):
        mode, cab = (i//256)%4, (i//128)%2
        gain, tone_knob, volume = i%101, (2*i)%101, (3*i)%101
        chunk = stimulus[i:i+16]
        assert amp(chunk, [mode, gain, tone_knob, cab, 0, volume], a) == dist(
            chunk, [3-mode, gain, tone_knob, cab, volume], d)

    signal = tone(257, 8000)
    mono = amp(signal, [3, 50, 50, 0, 0, 30])
    stereo = amp(signal, [3, 50, 50, 1, 100, 30])
    assert stereo == amp(signal, [3, 50, 50, 0, 100, 30])  # CLN2 ignores CAB with chorus too.
    partial = amp(signal, [3, 50, 50, 0, 37, 30])
    assert max(abs(p - (m+.37*(s-m))) for m, p, s in zip(mono, partial, stereo)) <= 2
    assert max(abs(l-r) for l, r in zip(stereo[::2], stereo[1::2])) > 40000
    # The two sides have the same single wet signal, with 39:120 weights.
    # This identity also fixes the mono fold to half dry plus half filtered wet.
    for m, l, r in zip(mono[::2], stereo[::2], stereo[1::2]):
        assert abs(120*(l-m)-39*(r-m)) <= 318

    # Probe the extrema of the 1.754 s oscillator. The moving read head
    # advances by a few samples while an impulse is in the line.
    for frame, expected in ((0, 819), (42094, 1094), (84188, 819)):
        signal = array("i", [0]) * (2*(frame+1400))
        signal[2*frame:2*frame+2] = array("i", [16000, 16000])
        dry = amp(signal, [2, 50, 50, 0, 0, 30])
        full = amp(signal, [2, 50, 50, 0, 100, 30])
        wet = [r-39/159*m for r, m in zip(full[2*frame+1::2], dry[2*frame::2])]
        onset = next(i for i, x in enumerate(wet) if abs(x) > 20)
        assert abs(onset-expected) <= 2, (frame, onset)
        assert sum(wet[onset:onset+10]) > 0  # The wet impulse has the same polarity as the CLN1 dry onset.

    # Retarget before fades and history warmup finish, with odd block boundaries.
    mix_changes = ((137, 0), (913, 100), (303, 0), (2351, 100), (539, 37),
                   (1003, 5), (97, 0), (2101, 0), (1101, 100), (3601, 100), (1800, 0))
    signal = tone(213, sum(n for n, _ in mix_changes))
    reference = amp(signal, [2, 50, 50, 1, 0, 30])
    a, out, cursor = new_state(), array("i"), 0
    for n, mix in mix_changes:
        out.extend(amp(signal[2*cursor:2*(cursor+n)], [2, 50, 50, 1, mix, 30], a))
        cursor += n
    assert out[-1200:] == reference[-1200:]
    assert max(abs((out[i]-reference[i]) - (out[i-2]-reference[i-2]))
               for i in range(2, len(out))) < 48000
    assert amp(signal, [2, 50, 50, 1, 100, 0]) == array("i", [0])*len(signal)
    signal[1::2] = array("i", (-v for v in signal[::2]))
    assert not any(amp(signal, [2, 50, 50, 1, 100, 30]))
    print("PASS host: 72 mono settings, automation, CLN2 CAB, matrix, modulation and mix ramps", flush=True)
    return amp


def strict_checks(work, firmware, amp):
    def capture(dma, kind):
        folder = work / f"{dma}-{kind}"
        cfg = folder.with_suffix(".json")
        module = DIST if kind == "dist" else AMP
        controls = {"MODE": 3 if module == DIST else 0, "GAIN": 50, "TONE": 50, "CAB": 1, "VOLUME": 30}
        if module == AMP:
            controls["CHORUS"] = 100 if kind == "full" else 0
        scenario = dict(dma=dma, parameters={"0": controls}, require_execution=[module.name],
                        pcm=[dict(start=2000, end=11000, window=1000, min_rms=40)])
        if kind == "edits":
            scenario["mappings"] = [[20+i, 0, 8*i, "stable"] for i in range(6)]
            changes = [(800,24,127), (3000,24,47), (4000,24,0), (5200,20,127), (5600,23,0),
                       (6000,24,127), (7500,20,0), (7900,23,127), (8300,21,80), (9000,22,10),
                       (9700,25,90), (10400,24,0)]
            scenario["events"] = [dict(frame=f, cc=cc, value=v) for f, cc, v in changes]
        cfg.write_text(json.dumps(scenario))
        with folder.with_suffix(".log").open("w") as log:
            subprocess.run([ROOT / "tools/compumulator.sh", "run", "--mode", "strict", "--firmware", firmware,
                            "--scenario", cfg, "--module", module, "--out", folder],
                           stdout=log, stderr=subprocess.STDOUT, check=True, cwd=ROOT)
        r = json.loads((folder / "report.json").read_bytes())
        assert not r["diagnostics"] and not any(r[k] for k in (
            "late_blocks", "overwritten_blocks", "dma_gap_frames", "masked_blocks"))
        assert r["requested_dma"] == (0 if dma == "minimal" else dma)
        assert r["peak_dma_frames"] == r["last_dma_frames"] == 8 and r["minimum_slack_us"] > 0
        assert r["capture_clock_mhz"] == 360 and r["after"]["slot0.latency_frames"] == 1
        assert not any(r["after"][k] for k in ("runtime_deadline_misses", "spl.drops", "spl.misses",
                                              "wet.misses", "fm1_cpu1_fault.count"))
        print(f"{dma} {kind}: CPU0 IRQ {r['cpu0_irq_percent']:.3f}%, firmware {r['cpu0_firmware_percent']}%, "
              f"IRQ peak {r['irq_peak_us']:.2f} µs, slack {r['minimum_slack_us']:.2f} µs, "
              f"first response {r['impulse_latency_frames']} frames", flush=True)
        output = pcm.read(folder / "output.wav")
        if kind in ("full", "zero"):
            # One silent DMA block is queued when COMPUMULATOR snapshots `before`.
            preroll = r["before"]["slot0.budget_frames"] + r["last_dma_frames"]
            signal = array("i", [0])*(2*preroll) + pcm.read(folder / "input.wav")
            expected = amp(signal, [0, 50, 50, 1, controls["CHORUS"], 30])
            error = max(abs(out-int(ref/4)) for out, ref in zip(output[32:], expected[2*preroll:]))
            assert error == 0, (dma, kind, error)
        return output, r["impulse_latency_frames"]

    for dma in (8, "minimal"):
        args = ("dist", "zero", "full", "edits")
        with ThreadPoolExecutor(max_workers=2) as pool:
            dist, zero, full, edits = pool.map(lambda kind: capture(dma, kind), args)
        assert dist == zero and zero[1] == full[1]
        assert full[0][::2] != full[0][1::2]
        assert edits[0][4500:5500:2] != edits[0][4501:5500:2]
        assert edits[0][-640::2] == edits[0][-639::2]
    print("PASS strict PI32: FIXED8 and MINIMAL, published DIST null, host null and control edits", flush=True)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--firmware", type=Path)
    args = parser.parse_args()
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="rockman-amp-", dir=build))
    print(work, flush=True)
    amp = host_checks(work)
    if args.firmware:
        strict_checks(work, args.firmware.resolve(), amp)
