"""Exercise the packaged CPU0 entry, both call sizes and its native C reference."""
import ctypes as ct
import itertools
import json
import math
import os
from pathlib import Path
import random
import subprocess
import tempfile
import zlib

from latency_modules import call, module

Params = ct.c_uint8 * 16

PACKAGE = Path("build/modules/pedal-effects/ritmik-amp.llfx")
SOURCE = Path("modules/pedal-effects/ritmik-amp")
DEFAULT = [0, 45, 50, 50, 50, 50, 70, 35, 0]


def check_dma(proc, native, state_type, size):
    eight, sixteen, host = (state_type() for _ in range(3))
    rng = random.Random(5150)
    for i in range(8192):
        if i % 73 == 0:
            params = Params(rng.randrange(4), *(rng.randrange(101) for _ in range(6)),
                            rng.randrange(20, 251), rng.randrange(2))
        pcm = [rng.randrange(-8388608, 8388608) for _ in range(32)]
        expected = call(native, host, params, pcm)
        split = call(proc, eight, params, pcm[:16]) + call(proc, eight, params, pcm[16:])
        assert call(proc, sixteen, params, pcm) == split == expected, i
        assert max(split) <= 8388607 and min(split) >= -8388608
    assert bytes(eight) == bytes(sixteen) == bytes(host)
    assert not any(bytes(host)[size:])
    print("131072 stereo frames, random channel, Stomp and knob edits: DMA8/DMA16/C PCM and state identical")


def response(proc, state_type, controls, frequency, amplitude):
    state = state_type()
    period = 2048
    bin_number = round(frequency * period / 48000)
    omega = 2 * math.pi * bin_number / period
    samples = [int(amplitude * 8388607 * math.sin(i*omega)) for i in range(period)]
    signal = []
    for repeat in range(6):
        for i in range(0, period, 8):
            block = [word for x in samples[i:i+8] for word in (x, x)]
            out = call(proc, state, Params(*controls), block)
            assert out[::2] == out[1::2]
            if repeat == 5:
                signal.extend(out[::2])
    def harmonic(n):
        re = sum(x*math.cos(n*omega*i) for i, x in enumerate(signal))
        im = sum(x*math.sin(n*omega*i) for i, x in enumerate(signal))
        return 2*math.hypot(re, im)/(8388608*period)
    fundamental = harmonic(1)
    return fundamental/amplitude, math.sqrt(sum(harmonic(h)**2 for h in range(2, 10)))/fundamental


def check_sound(proc, state_type):
    for stomp in (0, 1):
        previous = -1
        for channel in range(4):
            controls = [channel, 50, 50, 50, 50, 50, 70, 35, stomp]
            quiet, light_thd = response(proc, state_type, controls, 234.375, .01)
            loud, hard_thd = response(proc, state_type, controls, 234.375, .25)
            assert hard_thd > light_thd and quiet > loud
            assert hard_thd > previous
            previous = hard_thd
            if channel == 0:
                assert hard_thd < .03
            if channel == 3:
                assert quiet/loud > 5
            print(f"channel {channel}, stomp {stomp}: 1%/25% FS, harmonics 2..9 = "
                  f"{light_thd*100:.2f}% / {hard_thd*100:.2f}%")
    for stomp in (0, 1):
        for control, frequency in ((1, 375), (2, 94), (3, 750), (4, 6000),
                                   (5, 9000), (6, 375), (7, 47)):
            controls = DEFAULT.copy()
            controls[8] = stomp
            controls[control] = 20 if control == 7 else 15
            low, _ = response(proc, state_type, controls, frequency, .002)
            controls[control] = 250 if control == 7 else 85
            high, _ = response(proc, state_type, controls, frequency, .002)
            assert (low/high if control == 7 else high/low) > 1.1, (stomp, control, low, high)

    for channel, stomp, knobs in itertools.product(range(4), (0, 1), itertools.product((0, 100), repeat=3)):
        p = Params(channel, 100, *knobs, 100, 100, 250, stomp)
        state = state_type()
        for _ in range(32):
            call(proc, state, p, [-8388608, -8388608]*8)
        for _ in range(3072):
            out = call(proc, state, p, [0]*16)
        # Input coupling and even-order DC have settled after 512 ms.
        assert max(map(abs, out)) < 8, (channel, stomp, knobs, out)
        assert all(math.isfinite(x) for x in (ct.c_float*26).from_buffer(state))
    for channel, stomp in itertools.product(range(4), (0, 1)):
        p = Params(channel, *DEFAULT[1:8], stomp)
        attack = call(proc, state_type(), p, [500000, 0]+[0]*14)
        assert attack[0] != 0
        p[6] = 0
        assert call(proc, state_type(), p, [1000000]*16) == [0]*16


def check_pickup_level(proc, state_type):
    # Release 2 small-signal gains at the default controls, in dB.
    for channel, old_db, increase in ((0, -7.15, 12), (1, 14.99, 5.5), (2, 22.87, 5.5)):
        controls = DEFAULT.copy()
        controls[0] = channel
        gain, _ = response(proc, state_type, controls, 234.375, .001)
        assert 20*math.log10(gain) > old_db + increase - 6.021
    for stomp in (0, 1):
        controls = DEFAULT.copy()
        controls[8] = stomp
        gain, distortion = response(proc, state_type, controls, 234.375, .25)
        assert gain > .9 and distortion < .02


def check_lead_drive(proc, state_type):
    # v2 LEAD at 234.375 Hz, gain 45, stock stack: 36.63 dB gain at
    # 0.1% FS and 4.45% harmonics at 0.5% FS. Compare at the same Volume.
    controls = [3, *DEFAULT[1:]]
    output_trim_db = -4
    for stomp in (0, 1):
        controls[8] = stomp
        controls[1] = 45
        small_gain, _ = response(proc, state_type, controls, 234.375, .001)
        _, distortion = response(proc, state_type, controls, 234.375, .005)
        loud_gain, _ = response(proc, state_type, controls, 234.375, .25)
        assert 20*math.log10(small_gain) - output_trim_db > 38.979 and distortion > .15
        # Compare hard-attack fundamentals after accounting for the Lead output trim.
        assert abs(20*math.log10(loud_gain) - output_trim_db - (1.73 if stomp else .75)) < 1
        controls[1] = 5
        _, low = response(proc, state_type, controls, 234.375, .005)
        controls[1] = 100
        _, high = response(proc, state_type, controls, 234.375, .005)
        assert low < .03 and high > distortion > low


def check_adaa(directory):
    # Inspect the first nonlinearity in isolation. At 9 kHz every odd harmonic
    # after the fundamental folds. Measure folded energy relative to the carrier.
    wrapper = directory/"curve.c"
    wrapper.write_text("""
#define INLINE static inline
#include "curve.h"
void compare(float *input, float *direct, float *filtered, unsigned size) {
    Segment curve[8]; Adaa state = {0};
    init_curve(curve);
    for (unsigned i=0; i<size; ++i) {
        direct[i] = shape(curve, input[i]);
        filtered[i] = adaa(curve, &state, input[i]);
    }
}
""")
    library = directory/"curve.so"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC",
                    "-I", SOURCE, wrapper, "-o", library], check=True)
    count = 2048
    omega = 2*math.pi*9000/48000
    Array = ct.c_float * count
    direct, filtered = Array(), Array()
    ct.CDLL(str(library)).compare(Array(*(3*math.sin(i*omega) for i in range(count))),
                                  direct, filtered, count)
    def residue(signal):
        signal = signal[16:]  # discard startup, keep complete periods
        n = len(signal)
        fundamental = 2*((sum(x*math.cos(omega*i) for i, x in enumerate(signal))/n)**2 +
                         (sum(x*math.sin(omega*i) for i, x in enumerate(signal))/n)**2)
        return sum(x*x for x in signal)/(n*fundamental)-1
    improvement = 10*math.log10(residue(direct)/residue(filtered))
    assert improvement > 5, improvement
    print(f"9 kHz first stage, 3x peak drive: folded energy reduced by {improvement:.1f} dB")


if __name__ == "__main__":
    spec = json.loads((SOURCE/"module.json").read_text())
    blob = PACKAGE.read_bytes()
    assert blob == Path("web/modules/pedal-effects-v1/ritmik-amp.llfx").read_bytes()
    size = spec["state_bytes"]
    assert list(blob[4:8]) == [129, 1, 4, 1] and int.from_bytes(blob[20:24], "little") == 48000
    assert int.from_bytes(blob[26:28], "little") == size
    assert list(blob[32:38]) == [9, 1, 129, 0, 0, 0]
    assert [int.from_bytes(blob[84+24*i:86+24*i],"little") for i in range(9)] == DEFAULT
    assert zlib.crc32(blob[:-4]) == int.from_bytes(blob[-4:], "little")
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        proc, state_type = module(PACKAGE, root/"pi32")
        lib = root/"amp.so"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off",
                        "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared", "-Isdk/llfx",
                        "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1", SOURCE/"amp.c", "-o", lib], check=True)
        check_dma(proc, ct.CDLL(str(lib)).llfx_process, state_type, size)
        check_sound(proc, state_type)
        check_pickup_level(proc, state_type)
        check_lead_drive(proc, state_type)
        check_adaa(root)
