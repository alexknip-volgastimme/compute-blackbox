"""Tommy OD. Exercise the packaged PI32 entry with the published layout."""

import hashlib
import math
import random
import struct
import sys
import tempfile
from pathlib import Path
from latency_modules import module, call, Params

package = Path(
    sys.argv[1] if len(sys.argv) > 1 else "web/modules/pedal-effects-v1/tommy-od.llfx"
)
fs = 1 << 23


# PCM24 from the published 6c295aa4... Tommy OD v1 on moving controls.
def digest(process, State, clip):
    rng = random.Random(4200)
    state = State()
    h = hashlib.sha256()
    for i in range(4096):
        if i % 23 == 0:
            controls = Params(
                *(rng.randrange(101) for _ in range(5)), clip, (i // 23) % 2
            )
        scale = (1 << 23) >> (i // 113 % 9)
        block = [rng.randrange(-scale, scale) for _ in range(16)]
        out = call(process, state, controls, block)
        h.update(struct.pack("<16i", *out))
    return h.hexdigest()


with tempfile.TemporaryDirectory() as work:
    process, State = module(package, Path(work) / "model", True)

    header = package.read_bytes()
    version = struct.unpack_from("<I", header, 16)[0]
    if version >= 5:
        assert struct.unpack_from("<H", header, 68 + 3 * 24 + 16)[0] == 50
        from gain_staging import FS, db, rms, stimulus

        # On the nominal probe the factory references measure -20.87 dBFS
        # (Natural Overdrive) and -22.47 dBFS (Blues Driver), both RMS.
        signal = stimulus()
        state = State()
        controls = Params(50, 50, 70, 50, 0, 0, 0)
        output = []
        for i in range(0, len(signal), 32):
            output.extend(call(process, state, controls, signal[i:i + 32]))
        assert abs(db(rms(output) / FS) - (-21.7)) < 0.1
        expected = (
            "ff4873aced9604bd2f8ef395411ab8865ea86e0203767b92ecfe342f19fdfe4c",
            "812817360c0b66a32b74aa994b0d8cafdf93d8f03b13feefdfa1333e091abbbe",
            "74d49b89470b7f718659bd276fd29f99adfa8d0cebc86340010eec3aac6db523",
        )
    else:
        expected = (
            "31eb94c43994306ec9668778d4df69ce8efe5c044d6176601c3a553ba6a4c7d7",
            "99c7340dac325e822e08437f45252afa7d79435807ca984d72270210aaae7d71",
            "f81a59657e1f2b2bc13e17deb0a8281d56c868a9164a289536d543e75a46246f",
        )
    for clip, reference in enumerate(expected):
        assert digest(process, State, clip) == reference

    def render(
        size=8,
        hz=220,
        amp=1500000,
        gain=70,
        bass=50,
        treble=70,
        volume=100,
        dry=0,
        clip=0,
        feedback=0,
    ):
        p = Params(gain, bass, treble, volume, dry, clip, feedback)
        s = State()
        src = []
        out = []
        peak = 0
        for at in range(0, 96000, size):
            mono = [
                round(amp * math.sin(2 * math.pi * hz * i / 48000)) if i < 8192 else 0
                for i in range(at, at + size)
            ]
            block = [v for x in mono for v in (x, x // 2)]
            src += block
            process.instructions.value = 0
            out += call(process, s, p, block)
            peak = max(peak, process.instructions.value)
        return src, out, peak

    costs = []
    for gain in (0, 50, 100):
        for clip in range(3):
            for feedback in (0, 1):
                args = dict(
                    gain=gain,
                    clip=clip,
                    feedback=feedback,
                    bass=100,
                    treble=100,
                    amp=fs - 1,
                )
                _, out, cost = render(**args)
                assert render(size=16, **args)[1] == out
                assert max(map(abs, out)) < 2 * fs
                # Slow AC coupling with maximum Bass and Gain. Verify decay
                # at 341 ms after the burst, and full settling by 1.83 s.
                assert max(map(abs, out[49120:49152])) < fs // 250
                assert max(map(abs, out[-32:])) < 64
                costs.append(cost)
    for clip in range(3):
        assert not any(render(amp=0, clip=clip, feedback=1)[1])
    src, wet, _ = render(amp=fs - 1)
    mix = render(amp=fs - 1, dry=100)[1]
    assert max(map(abs, mix)) > fs - 1
    delayed = [0] * 14 + src[:-14]
    assert max(abs(m - w - x) for m, w, x in zip(mix, wet, delayed)) <= 2
    assert render(volume=0, dry=100, amp=fs - 1)[1] == delayed
    assert render(volume=0, dry=200, amp=fs - 1)[1] == [2 * x for x in delayed]
    assert not any(render(volume=0)[1])

    def rms(**args):
        samples = render(**args)[1][4096:12288:2]
        return math.sqrt(sum(x * x for x in samples) / len(samples))

    assert rms(hz=82, bass=100, amp=4000) > rms(hz=82, bass=0, amp=4000)
    assert rms(hz=4000, treble=100) > rms(hz=4000, treble=0)
    assert rms(gain=100, amp=4000) > rms(gain=0, amp=4000)
    assert rms(volume=75) > rms(volume=50) > rms(volume=25)
    for clip in range(3):
        args = dict(hz=4000, gain=100, treble=100, amp=4000, clip=clip)
        assert rms(**args) > 2 * rms(**args, feedback=1)
    # Level follows the original silicon mode (close to 2N7000).
    for amp in (130000, 1000000, 3000000):
        k = dict(hz=1000, gain=50, treble=50, amp=amp)
        assert abs(20 * math.log10(rms(clip=1, **k) / rms(clip=0, **k))) < 1.8
    outputs = [render(clip=i)[1] for i in range(3)]
    assert len({tuple(a) for a in outputs}) == 3
    x, y, _ = render(hz=500, amp=3000, treble=100)
    assert sum(a * b for a, b in zip(x, y[14:])) > 0
    rng = random.Random(716)
    s = State()
    for i in range(1024):
        p = Params(*(rng.randrange(101) for _ in range(5)), i % 3, i % 2)
        p[4] = rng.randrange(201)
        block = [rng.randrange(-8 * fs, 8 * fs) for _ in range(16)]
        y = call(process, s, p, block)
        assert all(-8 * fs <= v < 8 * fs for v in y)
    for _ in range(12000):
        y = call(process, s, Params(100, 50, 50, 100, 0, 2, 1), [0] * 16)
    assert max(map(abs, y)) < 64
    print("Tommy OD DMA8 peak instructions", max(costs))
