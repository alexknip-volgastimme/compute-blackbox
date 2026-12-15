"""Exercise the actual wet entry. --acoustics also measures band-limited impulse responses."""
import argparse
import ctypes as ct
import json
import math
import os
from pathlib import Path
import random
import subprocess
import tempfile
import zlib

from latency_modules import call
from pi32_model import translate

src = Path("modules/pedal-effects/schwarzloch")
spec = json.loads((src / "module.json").read_text())
package = Path("build/modules/pedal-effects/schwarzloch.llfx")
State = ct.c_uint8 * spec["state_bytes"]
Params = ct.c_uint8 * 44
modes = spec["parameters"][0]["choices"]
# Nine byte-aligned controls, then one host tail bit followed by SYNC.
tails = spec["host_tails"]
assert tails["index"] == 9 and tails["bits"] == 1 and spec["parameters"][9]["unit"] == "sync"
defaults = [v["default"] for v in spec["parameters"]]
defaults[9] = (defaults[9] << 1) | int(tails["default"])
zero = [0] * 64
return_gain = 10 ** (8 / 20)
return_ceiling = math.ceil(7460000 * return_gain) + 2


def packaged_entry(work):
    b = package.read_bytes()
    assert b[6] == 4 and b[32] == len(spec["parameters"]) + 1 and b[35] == 1 and b[60:62] == bytes((32, 2))
    option = 68 + 24*tails["index"]
    assert b[option:option+6] == b"TAILS\0" and b[option+19:option+22] == bytes((4,72,1))
    assert b[option+16] == int(tails["default"])
    assert b[option+43:option+46] == bytes((6,73,5))
    assert int.from_bytes(b[-4:], "little") == zlib.crc32(b[:-4])
    assert int.from_bytes(b[26:28], "little") + (int.from_bytes(b[38:40], "little") << 16) == ct.sizeof(State)
    payload = (68 + 24*b[32] + int.from_bytes(b[64:68], "little") + 15) & ~15
    return translate(b[payload:-4], int.from_bytes(b[30:32], "little"), work,
                     ct.sizeof(State), 44, 32, count_instructions=True)


def compare(native, host):
    rng = random.Random(281)
    counter = ct.c_uint.in_dll(native, "instruction_count")
    for mode, name in enumerate(modes):
        package_state, host_state = State(), State()
        knobs = Params(*defaults)
        knobs[0] = mode
        peaks = [0, 0, 0]
        for job in range(3400):
            if job >= 1400 and job % 31 == 0:
                for i in range(1, 9):
                    knobs[i] = rng.randint(0, spec["parameters"][i]["max"])
            if job == 2800:
                knobs[0] = (mode + 1) % 3
            knobs[16] = int(job in (0, 2799))
            pcm = [rng.randint(-7000000, 7000000) for _ in zero]
            counter.value = 0
            wet = call(native.process, package_state, knobs, pcm)
            ref = call(host, host_state, knobs, pcm)
            assert all(abs(x-y) <= 1 for x, y in zip(wet, ref)), (mode, job)
            assert max(map(abs, wet)) <= return_ceiling
            index = 2 if knobs[16] else int(job >= 1400)
            peaks[index] = max(peaks[index], counter.value)
        assert max(peaks) < 16000
        print(name, "PI32 instructions per 32 frames (steady / edits / reset)", *peaks)
        # Dirty ring, changed geometry, then more than two whole rotations of silence.
        knobs[16] = 1
        for j in range(2200):
            assert not any(call(native.process, package_state, knobs, zero))
            knobs[16] = 0


def impulse(host, mode, left, right, pre=0, depth=65):
    knobs = Params(*defaults)
    knobs[0], knobs[3], knobs[4], knobs[6] = mode, 140, depth, pre
    state = State()
    out = []
    for j in range(750):
        out.extend(call(host, state, knobs, [left, right] + zero[2:] if j == 0 else zero))
    return out


def stereo_and_predelay(host):
    for mode in range(3):
        left = impulse(host, mode, 4000000, 0)
        right = impulse(host, mode, 0, 4000000)
        anti = impulse(host, mode, 4000000, -4000000)
        assert all(abs(l-r-a) <= 2 for l, r, a in zip(left, right, anti))
        for y in (left, right, anti):
            l, r = y[9600::2], y[9601::2]
            a, b = sum(v*v for v in l), sum(v*v for v in r)
            assert min(a,b) > .12*max(a,b) > 0
            assert abs(sum(x*y for x,y in zip(l,r))) < .4*math.sqrt(a*b)
        assert left != impulse(host, mode, 4000000, 0, depth=0)
        pred = impulse(host, mode, 4000000, 0, pre=125)
        # Two 32-frame jobs of transport, plus at most the 2x converter phase.
        onset = next(i//2 for i,x in enumerate(pred) if x) + 64
        assert 6000 <= onset <= 6002, onset
        dense = left[24000:28800]
        rms = math.sqrt(sum(x*x for x in dense)/len(dense))
        assert .24 < sum(abs(x)>rms for x in dense)/len(dense) < .40


def automation(host):
    knobs = Params(*defaults)
    rng = random.Random(93)
    state = State()
    for _ in range(600):
        call(host, state, knobs, [rng.randint(-3000000, 3000000) for _ in zero])
    plain = State.from_buffer_copy(state)
    signal = [rng.randint(-3000000, 3000000) for _ in zero]
    ref = call(host, plain, knobs, signal)
    for i, param in enumerate(spec["parameters"]):
        probe = State.from_buffer_copy(state)
        changed = Params.from_buffer_copy(knobs)
        changed[i] = param["max"] if i < 9 else (param["max"] << 1) | (knobs[9] & 1)
        y = call(host, probe, changed, signal)
        assert max(abs(a-b) for a,b in zip(y[:2], ref[:2])) < 4000, param["name"]
    # CPU0 owns the output faders. Automating them must leave the tank intact.
    assert any(ref)
    for dry, wet in ((0, 0), (67, 0), (0, 67), (67, 67)):
        probe = State.from_buffer_copy(state)
        changed = Params.from_buffer_copy(knobs)
        changed[8], changed[7] = dry, wet
        assert call(host, probe, changed, signal) == ref
        assert bytes(probe) == bytes(plain)


def acoustics(host):
    import numpy as np
    from scipy.signal import butter, sosfilt

    def render(x, knobs):
        state = State()
        ptr = ct.POINTER(ct.c_int32)
        for t in range(0, len(x), 32):
            host(state, knobs, ct.cast(x.ctypes.data+8*t, ptr), 32)

    band = butter(3, [100, 1000], btype="bandpass", fs=48000, output="sos")
    for mode, name in enumerate(modes):
        for decay in (62, 100):
            seconds = (25 if decay == 62 else 70) if mode == 2 else 15
            x = np.zeros((seconds*48000, 2), dtype=np.int32)
            x[0,0] = 8000000
            render(x, Params(mode, 65, decay, 140, 65, 32, 0, 61, 0))
            low = sosfilt(band, x, axis=0)
            energy = (low.reshape(-1,4800,2)**2).sum(axis=(1,2))
            integrated = energy[::-1].cumsum()[::-1]
            db = 10*np.log10(integrated/integrated[0]+1.e-30)
            mask = (db < -5) & (db > -25)
            rt60 = -60/np.polyfit(np.arange(len(db))[mask]*.1, db[mask], 1)[0]
            lo, hi = ((2,12), (6,25), (25,105))[mode]
            assert lo < rt60 < hi
            print(f"{name} Decay {decay}, 100–1000 Hz T20 extrapolated to 60 dB: {rt60:.1f} s")
    def tone(freq, damping=100):
        t = np.arange(48000*2)/48000
        x = np.zeros((len(t),2), dtype=np.int32)
        x[:,0] = (1000000*np.sin(2*np.pi*freq*t)).astype(np.int32)
        render(x, Params(1, 65, 62, damping, 0, 32, 0, 61, 0))
        return x[48000:].astype(float)

    # 16 kHz aliases to 8 kHz when decimated. Measure end-to-end rejection.
    passed = np.mean(tone(8000)**2)
    folded = np.mean(tone(16000)**2)
    rejection = 10*np.log10(passed/folded)
    assert rejection > 50
    print(f"16 kHz rejection relative to 8 kHz at the stereo return: {rejection:.1f} dB")
    # Fractionally moving tank voices spread a sustained pitch across nearby
    # frequencies. Test the useful middle of the knob as well as the extreme.
    t = np.arange(12*48000)/48000
    held = np.rint(500000*np.sin(2*np.pi*440*t)).astype(np.int32)
    for mode, name in enumerate(modes):
        fractions = []
        for depth in (0, 65, 100):
            x = np.column_stack((held, held))
            render(x, Params(mode, 65, 62, 140, depth, 32, 12, 100, 80))
            tail = x[-6*48000:]
            power = (np.abs(np.fft.rfft(tail*np.hanning(len(tail))[:,None], axis=0))**2).sum(axis=1)
            offset = np.abs(np.fft.rfftfreq(len(tail), 1/48000)-440)
            fractions.append(power[(offset >= 1) & (offset <= 12)].sum()/power[offset <= 12].sum())
        assert fractions[0] < .005 and .10 < fractions[1] < fractions[2]
        print(name, "440 Hz wet sideband power fraction at Depth 0 / 65 / 100:",
              *(round(f,3) for f in fractions))

    # A short 6 kHz excitation followed by silence: the feedback shelf
    # must actually extend the treble tail, not just EQ the output.
    n = 48000 * 3
    t = np.arange(48000//2)/48000
    excitation = (400000*np.sin(2*np.pi*6000*t)).astype(np.int32)
    for mode, name in enumerate(modes):
        energies = []
        for damping in (0, 100, 200):
            x = np.zeros((n,2), dtype=np.int32)
            x[:len(t),0] = excitation
            render(x, Params(mode, 65, 62, damping, 0, 32, 0, 61, 0))
            assert np.abs(x.astype(np.int64)).max() <= return_ceiling
            energies.append(np.mean(x[48000:2*48000].astype(float)**2))
        assert energies[0] > energies[1] > energies[2], (name, energies)
        print(name, "6 kHz tail energy bright / neutral / dark", *energies)

    # Maximum bright feedback and a near-full-scale sustained high note.
    t = np.arange(48000*12)/48000
    x = np.zeros((len(t),2), dtype=np.int32)
    x[:48000*6] = (8200000*np.sin(2*np.pi*6000*t[:48000*6]))[:,None]
    render(x, Params(2, 100, 100, 0, 100, 100, 0, 61, 0))
    assert np.abs(x.astype(np.int64)).max() <= return_ceiling
    assert np.mean(x[-48000:].astype(float)**2) < np.mean(x[6*48000:7*48000].astype(float)**2)

    # Held low E, both channels near full scale, maximum feedback and return.
    t = np.arange(48000*12)/48000
    x = np.zeros((len(t),2), dtype=np.int32)
    x[:] = (8200000*np.sin(2*np.pi*82.41*t))[:, None]
    render(x, Params(2, 100, 100, 100, 100, 100, 0, 61, 0))
    assert 7000000 * return_gain < np.abs(x).max() <= return_ceiling


def compare_baseline(host, old):
    # Keep every old damping value bit-identical with its new positive
    # equivalent, including the new factory default (old zero).
    rng = random.Random(712)
    assert defaults[3] == 100
    for mode in range(3):
        for damping in (0, 1, 40, 100):
            state, legacy_state = State(), State()
            knobs = Params(*defaults)
            knobs[0], knobs[3] = mode, damping + 100
            legacy = Params.from_buffer_copy(knobs)
            legacy[3] = damping
            for _ in range(800):
                pcm = [rng.randint(-4000000, 4000000) for _ in zero]
                assert call(host, state, knobs, pcm) == call(old, legacy_state, legacy, pcm), (mode, damping)
    print("PASS v6 Damping 0..100 matches v7 Damping 0..+100")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--acoustics", action="store_true", help="requires NumPy and SciPy")
    cli.add_argument("--baseline", help="git revision containing the v6 source")
    args = cli.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off",
                        "-fPIC", "-shared", "-Isdk/llfx", "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1",
                        "-DLLFX_WET_FRAMES=32", src/"schwarzloch.c", "-o", work/"host.so"], check=True)
        host = ct.CDLL(str(work/"host.so")).llfx_process
        if args.baseline:
            old_source = work/"v6.c"
            old_source.write_bytes(subprocess.check_output(["git", "show", args.baseline+":"+str(src/"schwarzloch.c")]))
            subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off",
                            "-fPIC", "-shared", "-Isdk/llfx", "-I"+str(src),
                            "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1", "-DLLFX_WET_FRAMES=32",
                            old_source, "-o", work/"v6.so"], check=True)
            compare_baseline(host, ct.CDLL(str(work/"v6.so")).llfx_process)
        compare(packaged_entry(work), host)
        stereo_and_predelay(host)
        automation(host)
        if args.acoustics:
            acoustics(host)
