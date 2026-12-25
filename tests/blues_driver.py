"""Host regressions for the BD-2 voltage path and LLFX control/state contract."""
from ctypes import CDLL, POINTER, c_int32, c_uint, c_uint8, c_void_p, cast
import json
from math import cos, log10, pi, sin, sqrt
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
MODULE = ROOT / "modules/pedal-effects/blues-driver.c"
FS = 48_000
CODEC_FS = 1 << 23


def render(process, state_bytes, samples, schedule, block):
    guard = b"\x97" * 32
    state = bytearray(state_bytes) + guard
    state_array = (c_uint8 * len(state)).from_buffer(state)
    pcm = (c_int32 * (2*len(samples)))(*(v for x in samples for v in (x,x)))
    for start, stop, knobs in schedule:
        p = (c_uint8 * 3)(*knobs)
        for offset in range(start, stop, block):
            buf = cast(c_void_p(cast(pcm, c_void_p).value+offset*8), POINTER(c_int32))
            process(state_array, p, buf, min(block, stop-offset))
    assert state[state_bytes:] == guard
    assert pcm[::2] == pcm[1::2]
    return pcm[::2]


def gain_at(process, size, gain, tone, level, peak, hz):
    x = [round(peak * sin(2*pi*hz*n/FS) * CODEC_FS/1.62) for n in range(4800)]
    y = render(process, size, x, [(0, len(x), (gain,tone,level))], 8)
    return sqrt(sum(v*v for v in y[2400:]) / sum(v*v for v in x[2400:]))


def main():
    spec = json.loads(MODULE.with_suffix(".json").read_text())
    if len(sys.argv) > 1:
        image = Path(sys.argv[1]).read_bytes()
        assert image[:4] == b"LLFX" and image[6] == 4 and image[32:36] == bytes((3,1,129,0))
        assert struct.unpack_from("<II",image,12) == (int(spec["id"],16),4)
        assert struct.unpack_from("<H",image,26)[0] == spec["state_bytes"]
        assert struct.unpack_from("<H",image,36)[0] == spec["latency_frames"]
    assert spec["state_bytes"] <= 512 and spec["latency_frames"] == 7
    assert spec["audio_headroom"] and "split" not in spec
    assert (spec["name"],spec["category"],spec["version"]) == ("BLUES DRIVER","DRV",4)
    assert [p["name"] for p in spec["parameters"]] == ["Gain","Tone","Level"]
    assert [p["default"] for p in spec["parameters"]] == [35, 50, 50]
    for p in spec["parameters"]:
        assert (p["bits"],p["min"],p["max"],p["step"]) == (8,0,100,1)
    ui = json.loads(MODULE.with_suffix(".ui.json").read_text())
    assert ui == {"version":2,"primary":["Gain","Tone","Level"]}

    with tempfile.TemporaryDirectory() as work:
        # The symmetric demand check and first diode segment in the hot
        # loops depend on these properties of the generated calibration.
        probe = Path(work)/"verify.c"
        probe.write_text("""
#include "blues-driver.c"
int valid_calibration(void)
{
    const Bd2Tables *t = bd2_get_tables();
    if (t->diode_in[0] != 0.f || t->diode_out[0] != 0.f)
        return 0;
    for (unsigned p = 0; p <= 100; ++p) {
        for (unsigned stage = 0; stage < 2; ++stage) {
            Feedback c;
            configure_feedback(&c, t, travel(t, p), stage);
            if (c.knee[2] != -c.knee[3] || !(c.knee[3] > 0.f))
                return 0;
        }
    }
    return 1;
}
""")
        path = Path(work)/"bd2.so"
        subprocess.run([os.environ.get("CC","cc"), "-O3", "-Wall", "-Wextra", "-Werror",
                        "-shared", "-fPIC", "-DLLFX_HEADROOM=1", "-I", ROOT/"sdk/llfx",
                        "-I", MODULE.parent, probe, "-o", path], check=True)
        lib = CDLL(str(path))
        assert lib.valid_calibration() == 1
        process = lib.llfx_process
        process.argtypes = [c_void_p, POINTER(c_uint8), POINTER(c_int32), c_uint]
        process.restype = None
        size = spec["state_bytes"]

        # A quiet signal stays monotonic through the entire low-Gain range.
        low = [gain_at(process,size,g,50,100,.0003,200) for g in range(41)]
        assert all(a <= b for a,b in zip(low,low[1:]))
        assert 1.8 < low[-1]/low[0] < 3.2
        # The linear Tone control changes treble and leaves the bass nearly fixed.
        bass = [gain_at(process,size,35,t,100,.0003,100) for t in (0,50,100)]
        treble = [gain_at(process,size,35,t,100,.0003,4000) for t in (0,50,100)]
        assert bass[-1]/bass[0] < 1.08
        assert treble[-1]/treble[0] > 4 and treble[0] < treble[1] < treble[2]

        # 96 kHz v2 baselines, 2 mV peak. Tone CCW is most sensitive
        # to moving the output network across the half-band decimator.
        for hz, expected in ((4000, (19.251, 26.899, 32.425)),
                             (8000, (13.181, 26.430, 32.480)),
                             (12000, (8.752, 25.672, 31.849)),
                             (16000, (4.877, 24.642, 30.867))):
            for tone, reference in zip((0, 50, 100), expected):
                value = 20*log10(gain_at(process, size, 35, tone, 100, .002, hz))
                assert abs(value - reference) < .1, (hz, tone, value, reference)

        # Pin v2 compression, asymmetry and odd harmonics through overload.
        # Level 50 maps to the previous electrical Level 38, below the IC1B rails.
        # Measure the last 100 ms.
        for gain, hz, peak, reference in (
                (35, 1000, .12, (.837, -31.248, -17.021, -38.295)),
                (35, 1000, .40, (-8.832, -29.349, -12.379, -18.043)),
                (100, 100, .40, (-5.159, -29.239, -10.963, -16.150))):
            w = 2*pi*hz/FS
            x = [round(peak*sin(w*n)*CODEC_FS/1.62) for n in range(9600)]
            y = render(process, size, x, [(0, len(x), (gain,50,50))], 8)[4800:]
            response = 10*log10(sum(v*v for v in y)/sum(v*v for v in x[4800:]))
            def amplitude(k):
                return abs(sum(v*complex(cos(k*w*n), sin(k*w*n)) for n,v in enumerate(y)))
            h1 = amplitude(1)
            measured = [response] + [20*log10(amplitude(k)/h1) for k in (2,3,5)]
            assert max(abs(a-b) for a,b in zip(measured, reference)) < .1, measured

        # Distinct instance memory, guard bits, endpoint changes, silence
        # recovery and host block partition. The module owns a mono signal.
        rng = random.Random(199502)
        noise = [rng.randrange(-8*CODEC_FS, 8*CODEC_FS) for _ in range(24_000)]
        schedule = []
        for i in range(0, len(noise), 32):
            controls = tuple(rng.randrange(101) for _ in range(3))
            if i % 160 == 0:
                controls = (100,100,0)
            schedule.append((i,i+32,controls))
        silence = 3*FS
        samples = noise + [0]*silence
        schedule.append((len(noise),len(samples),(100,100,100)))
        y = render(process,size,samples,schedule,8)
        assert y == render(process,size,samples,schedule,32)
        assert y == render(process,size,samples,schedule,1)
        assert all(v == 0 for lo,hi,p in schedule if p[2] == 0 for v in y[lo:hi])
        assert max(abs(v) for v in y[-FS:]) < 64
        assert 0 < max(abs(v) for v in y[:len(noise)]) <= 4*CODEC_FS
    print("PASS BLUES DRIVER controls, low-Gain sweep, headroom, block parity and recovery")


if __name__ == "__main__":
    main()
