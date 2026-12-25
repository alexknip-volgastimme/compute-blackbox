"""Exercise the packaged FRAMERATE with native DMA8/16 callbacks."""
import ctypes as ct
from pathlib import Path
import struct
import sys
import tempfile

from latency_modules import call
from pedal_effects import interpreted

FRAME_CAPACITY = 200 * 48
CYCLE_LEFT = FRAME_CAPACITY * 4
ATTACK = 23


def parameters(fields, **overrides):
    packed = 0
    for name, (_, _, default, _, bit, _) in fields.items():
        packed |= overrides.get(name, default) << bit
    port = bytearray(128)
    port[:16] = packed.to_bytes(16, "little")
    port[ATTACK] = 255
    return (ct.c_uint8 * len(port)).from_buffer_copy(port)


def feed(process, state, p, source, block):
    output = []
    for i in range(0, len(source), 2 * block):
        output.extend(call(process, state, p, source[i:i + 2 * block]))
    return output


def timing(process, State, fields, block):
    frame = 80 * 48
    for rate_ms in (320, 250):
        period = rate_ms * 48
        p = parameters(fields, FRAME=80, RATE=rate_ms)
        n = period + frame + 64
        source = [v for i in range(n) for v in (i * 2048, -(i + 1) * 2048)]
        state = State()
        # A poisoned recorder would expose any premature or out-of-range read.
        ct.memset(state, 0xA5, CYCLE_LEFT)
        output = feed(process, state, p, source, block)
        assert output[:2 * frame] == source[:2 * frame]
        for i in range(frame, n):
            index = i % period % frame
            if index >= 32:
                start = i - i % period + index
                assert output[2 * i:2 * i + 2] == source[2 * start:2 * start + 2], (rate_ms, i)
    dirty = [67108863, -67108863, 23, -21] * 2200
    for rate_ms in (20, 200):
        p = parameters(fields, FRAME=200, RATE=rate_ms)
        assert feed(process, State(), p, dirty, block) == dirty
    p = parameters(fields, FRAME=10, RATE=60, MIX=0, **{"PAN RANDOM": 100})
    assert feed(process, State(), p, dirty, block) == dirty


def periods(process, State, fields, **options):
    p = parameters(fields, FRAME=10, RATE=20, **options)
    if options.get("SYNC"):
        for i, value in enumerate(struct.pack("<f", 963.375)):
            p[24 + i] = value
    state = State()
    silence = [0] * 32
    for _ in range(160 if options.get("RANDOM") else 257):
        call(process, state, p, [0, 0])
        left = struct.unpack_from("<I", state, CYCLE_LEFT)[0]
        yield left + 1
        for i in range(0, left, 16):
            call(process, state, p, silence[:2 * min(16, left - i)])


def variation(process, State, fields):
    straight = {240, 480, 1920, 3840}
    triplets = {320, 640, 1280, 2560}
    assert set(periods(process, State, fields, RANDOM=100)) == straight
    both = list(periods(process, State, fields, RANDOM=100, TRIPLETS=1))
    assert set(both) == straight | triplets
    assert both == list(periods(process, State, fields, RANDOM=100, TRIPLETS=1, **{"PAN RANDOM": 100}))
    assert set(periods(process, State, fields, RANDOM=50)) == straight | {960}
    assert set(periods(process, State, fields, TRIPLETS=1)) == {960}
    elapsed = 0
    for cycle, frames in enumerate(periods(process, State, fields, SYNC=7), 1):
        elapsed += frames
        assert abs(elapsed - cycle * 963.375) <= .5, (cycle, elapsed)


def gesture_and_pan(process, State, fields, block):
    capture = [2097152, -1048576]
    dry = [0, 0]
    p = parameters(fields, FRAME=10, RATE=20, MOMENTARY=1)
    state = State()
    assert feed(process, state, p, capture * 1024, block) == capture * 1024
    p[18], p[19] = 1, 1
    assert feed(process, state, p, capture * 480 + dry * 480, block)[-2:] == capture
    p[18] = 0
    release = feed(process, state, p, dry * 64, block)[::2]
    assert release[0] == capture[0] and release[32:] == [0] * 32
    assert max(abs(a - b) for a, b in zip(release, release[1:])) <= 65536
    p[18], p[19] = 1, 2
    assert feed(process, state, p, dry * 960, block) == dry * 960
    p[21] = 1
    assert feed(process, state, p, capture * 1024, block) == capture * 1024  # stale hold cancelled

    for on in (0, 1):
        p = parameters(fields, FRAME=10, RATE=100, RETRIG=on)
        state = State()
        feed(process, state, p, capture * 480 + dry * 256, block)
        p[ATTACK] = 4
        transient = [0, 2097152]
        onset = call(process, state, p, dry * 3 + transient + dry * (block - 4))
        p[ATTACK] = 255
        tail = feed(process, state, p, dry * 650, block)
        assert onset[7] - onset[5] == on * transient[1], (on, onset)  # live attack is not faded in
        if on:
            assert onset[6] == capture[0]  # return to live without dropping the old lane instantly
            assert tail[2 * 64:2 * 65] == dry
        else:
            assert tail[2 * 64:2 * 65] == capture

    for depth in (50, 100):
        p = parameters(fields, FRAME=10, RATE=100, **{"PAN RANDOM": depth})
        level = 4194304
        output = feed(process, State(), p, [level, 0] * 4800, block)
        pairs = [(output[2 * i], output[2 * i + 1]) for i in range(64, 4800, 480)]
        assert len(set(pairs)) >= 4  # re-roll within a single RATE cycle
        assert pairs[0] != (level, 0)  # includes the live pass
        assert 0 < max(r for _, r in pairs) <= level * depth / 200
        assert all(level * (1 - depth / 100) <= l <= level for l, _ in pairs)
        assert max(abs(b - a) for a, b in zip(output[:-2], output[2:])) < level / 16


def main():
    package = Path(sys.argv[1]).read_bytes()
    count = package[32]
    assert package[33] == 3 and struct.unpack_from("<H", package, 36)[0] == 0
    fields = {
        name.split(b"\0")[0].decode(): (low, high, default, unit, bit, width)
        for i in range(count)
        for name, low, high, default, _, unit, bit, width, _ in
        [struct.unpack_from("<12s3H4BH", package, 68 + 24 * i)]
    }
    assert list(fields) == [
        "FRAME", "RATE", "RANDOM", "MIX", "PAN RANDOM", "RETRIG", "TRIPLETS",
        "SYNC", "MOMENTARY", "FOOT SOURCE", "FOOT CC",
    ]
    assert [fields[key][3] for key in ("FRAME", "RATE", "RETRIG", "SYNC", "MOMENTARY")] == [1, 1, 7, 6, 8]
    choice_bytes = struct.unpack_from("<I", package, 64)[0]
    code_start = (68 + 24 * count + choice_bytes + 15) & ~15
    state_bytes, code_bytes, entry = struct.unpack_from("<3H", package, 26)
    with tempfile.TemporaryDirectory() as temp:
        process = interpreted(package[code_start:code_start + code_bytes], entry, Path(temp), state_bytes, None)
        State = ct.c_uint8 * state_bytes
        for block in (8, 16):
            timing(process, State, fields, block)
            gesture_and_pan(process, State, fields, block)
        variation(process, State, fields)
    print("PASS FRAMERATE native DMA8/16 timing, variation, no drift, stereo seams, RAW RETRIG and momentary")


if __name__ == "__main__":
    main()
